#include "daemon/screen_time_enforcer.hpp"
#include "daemon/luna.hpp"
#include "daemon/logger.hpp"
#include "domain/names.hpp"
#include "service/screen_time.hpp"
#include <algorithm>
#include <cerrno>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cstdint>
#include <fcntl.h>
#include <fstream>
#include <limits>
#include <sstream>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

namespace nativetv {
namespace daemon {
namespace {
const int64_t kScreenTimeClockFloorMs = 1767225600000LL;
const int kWarningSeconds = 300;
const unsigned kKeyBack = 158;
const unsigned kKeyLeftMeta = 125;

int64_t systemWallNowMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::system_clock::now().time_since_epoch())
        .count();
}

std::string localDay(const tm &time) {
    char value[16] = {};
    return std::strftime(value, sizeof(value), "%Y-%m-%d", &time) ? value : std::string();
}

std::string minutesText(double seconds) {
    const double rounded = std::max(1.0, std::floor(seconds / 60.0 + 0.5));
    const int minutes = rounded >= static_cast<double>(std::numeric_limits<int>::max())
                            ? std::numeric_limits<int>::max()
                            : static_cast<int>(rounded);
    return std::to_string(minutes) + (minutes == 1 ? " minute" : " minutes");
}

std::string compactState(const std::string &value) {
    std::string result;
    for (unsigned char character : value) {
        if (std::isalnum(character))
            result.push_back(static_cast<char>(std::tolower(character)));
    }
    return result;
}

bool isScreenSaver(const Json &snapshot) {
    return compactState(snapshot["power"]["state"].string()) == "screensaver";
}

std::string rootPath(const std::string &root, const std::string &path) {
    if (root.empty() || root == "/")
        return path;
    return root[root.size() - 1] == '/' ? root + path.substr(1) : root + path;
}

} // namespace

ScreenTimeEnforcer::ScreenTimeEnforcer(
    EventLoop &loop, state::Cache &state, service::HistoryRecorder &history,
    LunaClient &luna, const std::string &dataRoot, const std::string &procRoot,
    const std::string &systemRoot, Json settings, bool allowControl, bool allowPower,
    Logger *logger,
    ScreenTimeTimings timings, CommandPolicyExecutor *commandPolicy)
    : loop_(loop), state_(state), history_(history), luna_(luna),
      commandPolicy_(commandPolicy), logger_(logger),
      lifetime_(std::make_shared<int>(0)),
      procRoot_(procRoot), systemRoot_(systemRoot),
      switchedOffFile_(dataRoot + "/screentime.json", 64 * 1024), timings_(timings),
      allowControl_(allowControl), allowPower_(allowPower), hasHomeApp_(::access(
          rootPath(systemRoot_, "/usr/palm/applications/com.webos.app.home").c_str(), F_OK) == 0) {
    Json document = Json::object();
    document.set("screenTime", settings);
    settings_ = service::screenTimeSettings(document, allowPower_, hasHomeApp_);
    saverVideo_ = settings_["saverVideo"].string();
    saverSource_ = settings_["saverSource"].string();
    saverEnabled_ = saverMinutes() > 0;

    const JsonFileResult saved = switchedOffFile_.load();
    if (!saved.error.empty() && logger_)
        logger_->warning("screentime: could not read switched-off state: " + saved.error);
    // Each marker names its window: a TV kept off through the day and switched on in the next
    // bedtime gets that bedtime's toast and minute, not the blanking meant for the last one. Up to
    // 0.126 the marker was `true`, with no window; it is dropped, since honouring it could be that
    // case, and dropping it costs one toast and minute before the TV is switched off again.
    const Json switched = saved.value["switchedOff"];
    bool legacy = false;
    for (const char *id : {"daily", "bedtime"}) {
        if (switched[id].isString() && !switched[id].string().empty())
            switchedOff_[id] = switched[id].string();
        else if (switched[id].isBoolean())
            legacy = true;
    }
    if (legacy)
        saveSwitchedOff();

    const std::weak_ptr<int> lifetime = lifetime_;
    state_.onChange([this, lifetime](const state::Event &event) {
        if (lifetime.expired()) return;
        onStateChange(event);
    });
}

ScreenTimeEnforcer::~ScreenTimeEnforcer() {
    stop();
    lifetime_.reset();
}

bool ScreenTimeEnforcer::start() {
    if (running_)
        return true;
    const Json power = state_.snapshot()["power"];
    wasScreenOn_ = power["systemOn"].boolean() && power["screenOn"].boolean();
    return startChecks();
}

bool ScreenTimeEnforcer::apply(const Json &settings, std::string *error) {
    if (error)
        error->clear();
    Json validated;
    std::string validationError;
    if (!service::validateScreenTimePatch(settings, validated, validationError)) {
        if (error)
            *error = validationError;
        return false;
    }
    const std::weak_ptr<int> lifetime = lifetime_;
    if (!loop_.post([this, lifetime, validated]() {
            if (!lifetime.expired()) applyOnLoop(validated);
        })) {
        if (error)
            *error = "native screen-time loop is stopping or full";
        return false;
    }
    return true;
}

void ScreenTimeEnforcer::applyOnLoop(const Json &settings) {
    Json document = Json::object();
    document.set("screenTime", settings);
    settings_ = service::screenTimeSettings(document, allowPower_, hasHomeApp_);
    {
        std::lock_guard<std::mutex> lock(saverMutex_);
        saverVideo_ = settings_["saverVideo"].string();
        saverSource_ = settings_["saverSource"].string();
    }
    saverEnabled_ = saverMinutes() > 0;
    if (saverTimer_) loop_.cancelTimer(saverTimer_);
    saverTimer_ = 0;
    if (checkTimer_)
        loop_.cancelTimer(checkTimer_);
    checkTimer_ = 0;
    running_ = false;
    cancelActions();
    warned_.clear();
    warnedDay_.clear();
    clearSwitchedOff();
    if (idleTimer_) loop_.cancelTimer(idleTimer_);
    idleTimer_ = 0;
    if (!startChecks() && logger_)
        logger_->error("screentime: could not restart policy checks");
}

void ScreenTimeEnforcer::stop() {
    running_ = false;
    idleSaverMinutes_ = 0;
    cancelIdleScreensaver();
    if (idleTimer_) loop_.cancelTimer(idleTimer_);
    idleTimer_ = 0;
    if (saverTimer_) loop_.cancelTimer(saverTimer_);
    saverTimer_ = 0;
    if (checkTimer_) loop_.cancelTimer(checkTimer_);
    checkTimer_ = 0;
    cancelActions();
}

// Drops every action under way, so that none outlives the limits that started it: the timers are
// cancelled, and a Luna reply still to come is ignored by its generation.
void ScreenTimeEnforcer::cancelActions() {
    ++actionGeneration_;
    cancelPending();
    if (settleTimer_) loop_.cancelTimer(settleTimer_);
    if (verifyTimer_) loop_.cancelTimer(verifyTimer_);
    if (screenSaverTimer_) loop_.cancelTimer(screenSaverTimer_);
    if (powerTimer_) loop_.cancelTimer(powerTimer_);
    settleTimer_ = verifyTimer_ = 0;
    screenSaverTimer_ = powerTimer_ = 0;
    settling_ = false;
    cancelKeyPress();
    acting_ = false;
}

void ScreenTimeEnforcer::cancelKeyPress() {
    if (keyTimer_) loop_.cancelTimer(keyTimer_);
    keyTimer_ = 0;
    if (keyFd_ >= 0) {
        (void)writeKeyEvent(keyCode_, 0);
        close(keyFd_);
        keyFd_ = -1;
    }
    keyCallback_ = std::function<void(bool)>();
}

bool ScreenTimeEnforcer::startChecks() {
    if (!settings_["enabled"].boolean() && !idleMinutes() && !saverMinutes())
        return true;
    running_ = true;
    lastActivityMs_ = idleNow();
    if (!listening_) {
        listening_ = true;
        const Json power = state_.snapshot()["power"];
        wasScreenOn_ = power["systemOn"].boolean() && power["screenOn"].boolean();
    }
    checkTimer_ = loop_.scheduleEvery(timings_.check, [this]() { check(); });
    if (!checkTimer_) {
        running_ = false;
        if (logger_)
            logger_->error("screentime: could not schedule policy checks");
        return false;
    }
    scheduleSaver();
    check();
    if (logger_)
        logger_->info("screentime: limits on");
    return true;
}

void ScreenTimeEnforcer::onStateChange(const state::Event &event) {
    if (idleSaverMinutes_ && (event.group == "power" || event.group == "application" ||
                             event.group == "audio" || event.group == "media"))
        updateIdleScreensaver(!event.snapshot && (event.group == "application" || event.group == "audio"));
    // Leaving the screen saver is not by itself someone at the TV: a toast ends
    // it too, the idle warning's own among them (C6, webOS 11.2), which then
    // cancelled the power-off it announced, every hour all night. A key that
    // ends it arrives through noteActivity.
    bool wokeUp = false;
    if (event.group == "power" && event.key == "state") {
        const std::string powerState = compactState(event.value.string());
        wokeUp = powerState == "active" && lastPowerState_ != "screensaver";
        lastPowerState_ = powerState;
    }
    if (!running_)
        return;
    // What a person does shows in the state: another app or input, the volume, the TV waking up.
    // Fork: Native Tv Home coming to the front for the screen saver is the server's own doing.
    const bool saverHome = saverShowing_ && event.group == "application" &&
                           [this]() {
                               const std::string app = state_.snapshot()["application"]["app"].string();
                               return app == "home" || app.compare(0, 9, "com.tvweb") == 0;
                           }();
    if (!event.snapshot && !saverHome &&
        (event.group == "application" || event.group == "audio" || wokeUp))
        activityOnLoop();
    if (event.group == "power")
        powerChanged();
    else if (event.group == "application" && event.key == "app")
        check();
}

void ScreenTimeEnforcer::powerChanged() {
    const Json power = state_.snapshot()["power"];
    const bool screenOn = power["systemOn"].boolean() && power["screenOn"].boolean();
    const bool cameOn = screenOn && !wasScreenOn_;
    wasScreenOn_ = screenOn;
    if (!cameOn || acting_) {
        check();
        return;
    }
    if (settling_)
        return;
    settling_ = true;
    settleTimer_ = loop_.scheduleAfter(timings_.settle, [this]() {
        settleTimer_ = 0;
        settling_ = false;
        check();
    });
    if (!settleTimer_) {
        settling_ = false;
        if (logger_)
            logger_->error("screentime: could not schedule screen-on settling");
        check();
    }
}

ScreenTimeEnforcer::Assessment ScreenTimeEnforcer::assess() {
    Assessment result;
    if (!running_ || !settings_["enabled"].boolean())
        return result;
    const Json historyStatus = history_.status();
    if (!historyStatus["running"].boolean())
        return result;

    const int64_t nowMs = timings_.wallNowMs ? timings_.wallNowMs() : systemWallNowMs();
    if (nowMs < kScreenTimeClockFloorMs)
        return result;
    const time_t nowSeconds = static_cast<time_t>(nowMs / 1000);
    struct tm local;
    if (!localtime_r(&nowSeconds, &local))
        return result;
    result.day = localDay(local);
    if (result.day.empty())
        return result;
    const int64_t milliseconds = nowMs % 1000;
    result.localClockMs = ((static_cast<int64_t>(local.tm_hour) * 60 + local.tm_min) * 60 +
                           local.tm_sec) * 1000 + milliseconds;
    local.tm_hour = 0;
    local.tm_min = 0;
    local.tm_sec = 0;
    local.tm_isdst = -1;
    const time_t midnight = std::mktime(&local);
    if (midnight == static_cast<time_t>(-1))
        return result;
    const int64_t todayFromMs = static_cast<int64_t>(midnight) * 1000;

    const Json current = history_.overlay(nowMs - 1000, nowMs)["current"];
    result.key = current.string();
    if (result.key.empty())
        return result;
    result.today = history_.totals(todayFromMs, nowMs);
    result.screenOn = result.key != "screen_off";
    result.tv = service::screenTimeTvDue(settings_, result.localClockMs, result.today);
    result.tvWindow = result.day;
    if (result.tv.due && result.tv.id == "bedtime" &&
        service::screenTimeBedtime(settings_, result.localClockMs).startedYesterday) {
        struct tm yesterday = local;
        yesterday.tm_mday -= 1;
        yesterday.tm_hour = 12; // midday: a day without a midnight (a DST change at 00:00) still has one
        yesterday.tm_isdst = -1;
        const time_t noon = std::mktime(&yesterday);
        result.tvWindow = noon == static_cast<time_t>(-1) ? std::string() : localDay(yesterday);
        if (result.tvWindow.empty())
            return result;
    }
    if (result.screenOn)
        result.app = service::screenTimeAppDue(settings_, result.key,
                                               result.today[result.key].number());
    result.valid = true;

    if (result.day != warnedDay_) {
        warned_.clear();
        warnedDay_ = result.day;
    }
    return result;
}

void ScreenTimeEnforcer::warnSoon(const Assessment &assessment) {
    if (!assessment.screenOn)
        return;
    double tvLeft = std::numeric_limits<double>::infinity();
    std::string tvWhy;
    const Json daily = settings_["dailyMinutes"];
    if (daily.isNumber() && daily.number() > 0) {
        double watched = 0;
        for (const std::string &key : assessment.today.keys()) {
            if (key == "screen_off" || key == "screen_saver")
                continue;
            const Json seconds = assessment.today[key];
            if (seconds.isNumber() && std::isfinite(seconds.number()))
                watched += seconds.number();
        }
        tvLeft = daily.number() * 60.0 - watched;
        tvWhy = "daily";
    }
    const service::ScreenTimeBedtime bed =
        service::screenTimeBedtime(settings_, assessment.localClockMs);
    if (bed.configured && !bed.inside &&
        static_cast<double>(bed.untilStartSeconds) < tvLeft) {
        tvLeft = static_cast<double>(bed.untilStartSeconds);
        tvWhy = "bedtime";
    }
    if (!tvWhy.empty() && tvLeft > 0 && tvLeft <= kWarningSeconds) {
        const std::string message = tvWhy == "bedtime"
                                        ? "Bedtime in " + minutesText(tvLeft) + "."
                                        : minutesText(tvLeft) + " of screen time left today.";
        warnOnce("soon:" + tvWhy, message);
    }

    const Json limit = settings_["apps"][assessment.key];
    if (limit.isNumber() && limit.number() > 0) {
        const double left = limit.number() * 60.0 - assessment.today[assessment.key].number();
        if (left > 0 && left <= kWarningSeconds)
            warnOnce("soon:app:" + assessment.key,
                     minutesText(left) + " left for this today.");
    }
}

void ScreenTimeEnforcer::warnOnce(const std::string &id, const std::string &message) {
    if (warned_[id])
        return;
    warned_[id] = true;
    toast(message);
}

bool ScreenTimeEnforcer::command(const std::string &action, const std::string &uri,
                                 const Json &payload, const std::string &resource,
                                 bool requiresPower, LunaClient::Callback completion,
                                 const std::string &appId, bool urgent) {
    if (!commandPolicy_)
        return luna_.call(uri, payload, std::move(completion), appId, urgent);
    CommandPolicySpec spec;
    spec.action = action;
    spec.uri = uri;
    spec.payload = payload;
    spec.appId = appId;
    spec.resource = resource;
    spec.requiresPower = requiresPower;
    spec.urgent = urgent;
    CommandPolicyContext context;
    context.allowControl = allowControl_;
    context.allowPower = allowPower_;
    return commandPolicy_->submit(spec, context, false, std::move(completion)).kind ==
           CommandDecisionKind::Queued;
}

void ScreenTimeEnforcer::toast(const std::string &message) {
    if (!allowControl_) {
        logControl("toast", false);
        return;
    }
    Json request = Json::object();
    request.set("sourceId", Json::text("com.webos.app.home"));
    request.set("message", Json::text(message.substr(0, 120)));
    const std::weak_ptr<int> lifetime = lifetime_;
    if (!command("screentime.toast", "com.webos.notification/createToast", request,
                    "notifications", false,
                    [this, lifetime](const LunaReply &reply) {
                        if (lifetime.expired()) return;
                        if (!reply.error.empty() || !reply.response["returnValue"].boolean())
                            logControl("toast", false);
                    }, "com.webos.app.home"))
        logControl("toast", false);
}

void ScreenTimeEnforcer::check() {
    if (!running_ || settling_ || acting_)
        return;
    checkIdle();
    Assessment assessment = assess();
    if (!assessment.valid) {
        cancelPending();
        return;
    }

    bool cleared = false;
    for (auto item = switchedOff_.begin(); item != switchedOff_.end();) {
        if (!assessment.tv.due || assessment.tv.id != item->first ||
            assessment.tvWindow != item->second) {
            item = switchedOff_.erase(item);
            cleared = true;
        } else {
            ++item;
        }
    }
    if (cleared)
        saveSwitchedOff();

    if (assessment.tv.due && assessment.tv.action == "off" &&
        switchedOff_.find(assessment.tv.id) != switchedOff_.end()) {
        afterSwitchedOff(assessment.tv, assessment.screenOn);
        return;
    }

    warnSoon(assessment);
    if (!assessment.screenOn) {
        cancelPending();
        return;
    }
    const service::ScreenTimeDue &due =
        assessment.tv.due ? assessment.tv : assessment.app;
    if (!due.due) {
        cancelPending();
        return;
    }
    if (due.action == "warn") {
        cancelPending();
        warnOnce(due.id, due.text);
        return;
    }
    if (pendingId_ == due.id && !pendingAgain_)
        return;

    cancelPending();
    pendingId_ = due.id;
    const std::string suffix = due.action == "off" ? "The TV switches off in a minute."
        : due.action == "screenOff" ? "The screen goes off in a minute."
                                     : "Going to Home in a minute.";
    toast(due.text + " " + suffix);
    const std::string id = due.id;
    pendingTimer_ = loop_.scheduleAfter(timings_.grace, [this, id]() {
        pendingTimer_ = 0;
        pendingId_.clear();
        Assessment current = assess();
        const service::ScreenTimeDue &still =
            current.tv.due ? current.tv : current.app;
        if (current.valid && current.screenOn && still.due && still.id == id &&
            still.action != "warn")
            run(still.action, id, current.tvWindow);
    });
    if (!pendingTimer_) {
        if (logger_)
            logger_->error("screentime: could not schedule the grace period");
        cancelPending();
    }
}

void ScreenTimeEnforcer::run(const std::string &action, const std::string &id,
                             const std::string &window) {
    if (logger_)
        logger_->info("screentime: " + (id.empty() ? std::string("limit") : id) +
                      ", " + action);
    if (action == "off") {
        if ((id == "daily" || id == "bedtime") && !window.empty() &&
            switchedOff_[id] != window) {
            switchedOff_[id] = window;
            saveSwitchedOff();
        }
        powerOff();
    } else if (action == "screenOff") {
        turnScreenOff();
    } else if (action == "home") {
        launchHome();
    }
}

double ScreenTimeEnforcer::idleNow() const {
    if (timings_.steadyNowMs)
        return timings_.steadyNowMs();
    return std::chrono::duration<double, std::milli>(
               std::chrono::steady_clock::now().time_since_epoch()).count();
}

int ScreenTimeEnforcer::idleMinutes() const {
    const Json minutes = settings_["idleMinutes"];
    return minutes.isNumber() ? static_cast<int>(minutes.number()) : 0;
}

void ScreenTimeEnforcer::noteActivity() {
    const std::weak_ptr<int> lifetime = lifetime_;
    (void)loop_.post([this, lifetime]() {
        if (!lifetime.expired()) {
            activityOnLoop();
            updateIdleScreensaver(true);
        }
    });
}

bool ScreenTimeEnforcer::idleScreensaverAvailable() const {
    return allowControl_ && timings_.idleSaverInputAvailable && timings_.idleSaverInputAvailable();
}

bool ScreenTimeEnforcer::setIdleScreensaverMinutes(int minutes) {
    if (minutes < 0 || minutes > 2) return false;
    const std::weak_ptr<int> lifetime = lifetime_;
    return loop_.post([this, lifetime, minutes]() {
        if (lifetime.expired()) return;
        idleSaverMinutes_ = minutes;
        updateIdleScreensaver(true);
    });
}

void ScreenTimeEnforcer::cancelIdleScreensaver() {
    if (idleSaverTimer_) loop_.cancelTimer(idleSaverTimer_);
    idleSaverTimer_ = 0;
}

bool ScreenTimeEnforcer::canStartIdleScreensaver() const {
    const Json snapshot = state_.snapshot();
    const Json power = snapshot["power"];
    const std::string powerState = compactState(power["state"].string());
    const std::string app = snapshot["application"]["app"].string();
    const Json media = Json::parse(snapshot["media"]["snapshot"].string());
    // webOS 10 leaves the last player at "unloaded" once its video is closed, rather than "idle".
    const std::string playback = compactState(media["state"].string());
    return !acting_ && power["systemOn"].boolean() && power["screenOn"].boolean() &&
           (powerState == "active" || powerState == "on") && !app.empty() &&
           !names::isHdmiKey(app) && app != "livetv" &&
           (playback == "idle" || playback == "paused" || playback == "stopped" ||
            playback == "unloaded");
}

void ScreenTimeEnforcer::updateIdleScreensaver(bool activity) {
    const bool eligible = idleSaverMinutes_ && canStartIdleScreensaver();
    const bool becameEligible = eligible && !idleSaverEligible_;
    idleSaverEligible_ = eligible;
    if (!eligible) {
        cancelIdleScreensaver();
        return;
    }
    if (!activity && !becameEligible) return;
    cancelIdleScreensaver();
    idleSaverTimer_ = loop_.scheduleAfter(timings_.idleSaverMinute * idleSaverMinutes_, [this]() {
        idleSaverTimer_ = 0;
        if (!idleScreensaverAvailable() || !canStartIdleScreensaver() ||
            !timings_.idleSaverStateLive || !timings_.idleSaverStateLive())
            return;
        const std::weak_ptr<int> lifetime = lifetime_;
        (void)command("screensaver.idle-start", "com.webos.service.tvpower/power/turnOnScreenSaver",
                      Json::object(), "tv-power", false, [this, lifetime](const LunaReply &reply) {
            if (!lifetime.expired() && logger_ && !reply.response["returnValue"].boolean())
                logger_->info("screensaver: the TV refused the idle start request");
        });
    });
}

void ScreenTimeEnforcer::activityOnLoop() {
    lastActivityMs_ = idleNow();
    if (idleTimer_ && logger_)
        logger_->info("screentime: the TV was used during the idle warning; it stays on");
    cancelIdle();
    // Fork: anything a person does ends the screen saver; the heartbeat stops asking for it.
    saverShowing_ = false;
    scheduleSaver();
}

void ScreenTimeEnforcer::cancelIdle() {
    if (idleTimer_) loop_.cancelTimer(idleTimer_);
    idleTimer_ = 0;
}

// ---- Fork: Native Tv's own screen saver ----------------------------------------------------------

int ScreenTimeEnforcer::saverMinutes() const {
    const Json minutes = settings_["saverMinutes"];
    // Photographs need no live wallpapers; the video does.
    const bool allowed = timings_.saverAllowed || settings_["saverSource"].string() != "video";
    return allowed && minutes.isNumber() ? static_cast<int>(minutes.number()) : 0;
}

bool ScreenTimeEnforcer::saverShowing() const {
    return saverShowing_.load();
}

bool ScreenTimeEnforcer::saverEnabled() const {
    return saverEnabled_.load();
}

std::string ScreenTimeEnforcer::saverVideo() const {
    std::lock_guard<std::mutex> lock(saverMutex_);
    return saverVideo_;
}

std::string ScreenTimeEnforcer::saverSource() const {
    std::lock_guard<std::mutex> lock(saverMutex_);
    return saverSource_;
}

// The saver is due `saverMinutes` after the last activity: one timer to that moment, moved by every
// activity, rather than the half-minute checks, so it comes on time. `delayMs` < 0 aims at it.
void ScreenTimeEnforcer::scheduleSaver(double delayMs) {
    if (saverTimer_) loop_.cancelTimer(saverTimer_);
    saverTimer_ = 0;
    const int minutes = saverMinutes();
    if (!running_ || !minutes || saverShowing_)
        return;
    if (delayMs < 0)
        delayMs = lastActivityMs_ + minutes * 60000.0 - idleNow();
    const auto delay = EventLoop::Milliseconds(static_cast<EventLoop::Milliseconds::rep>(std::max(250.0, delayMs)));
    saverTimer_ = loop_.scheduleAfter(delay, [this]() {
        saverTimer_ = 0;
        saverDue();
    });
    if (!saverTimer_ && logger_)
        logger_->error("screentime: could not schedule the screen saver");
}

// Idle long enough: the saver starts unless someone is watching. Something playing, an HDMI input
// (the TV cannot see a console or box) and Live TV count as watching; so does LG's own screen saver,
// a screen that is off, or another screen-time action under way. Then it looks again in half a
// minute, so a film paused for good still gets the saver.
void ScreenTimeEnforcer::saverDue() {
    const int minutes = saverMinutes();
    if (!running_ || !minutes || saverShowing_)
        return;
    const double now = idleNow(), dueAt = lastActivityMs_ + minutes * 60000.0;
    if (now + 250 < dueAt) {
        scheduleSaver(dueAt - now);
        return;
    }
    const Json snapshot = state_.snapshot();
    const std::string app = snapshot["application"]["app"].string();
    const std::string mediaText = snapshot["media"]["snapshot"].string();
    const bool playing = !mediaText.empty() && Json::parse(mediaText)["state"].string() == "playing";
    const bool screenOn = snapshot["power"]["systemOn"].boolean() && snapshot["power"]["screenOn"].boolean();
    // What plays while Native Tv's own Home is in front is its live wallpaper, not someone watching.
    const bool ownHome = app == "home" || app.compare(0, 9, "com.tvweb") == 0;
    const bool watching = (playing && !ownHome) || app == "livetv" || app.compare(0, 4, "hdmi") == 0;
    if (!allowControl_ || !screenOn || watching || isScreenSaver(snapshot) || acting_) {
        scheduleSaver(30000);
        return;
    }
    startSaver(app);
}

void ScreenTimeEnforcer::startSaver(const std::string &previousApp) {
    {
        std::lock_guard<std::mutex> lock(saverMutex_);
        saverPreviousApp_ = previousApp;
    }
    saverStartedMs_ = idleNow();
    saverShowing_ = true;
    if (logger_)
        logger_->info("screentime: idle for " + minutesText(saverMinutes() * 60.0) +
                      ", showing the screen saver over " + (previousApp.empty() ? "nothing" : previousApp));
    // Native Tv Home to the front (where it is already, nothing changes); its heartbeat shows the saver.
    launchApp("com.webos.app.home", "screentime.saver");
}

void ScreenTimeEnforcer::closeSaver() {
    const std::weak_ptr<int> lifetime = lifetime_;
    (void)loop_.post([this, lifetime]() {
        if (lifetime.expired())
            return;
        std::string previous;
        {
            std::lock_guard<std::mutex> lock(saverMutex_);
            previous.swap(saverPreviousApp_);
        }
        activityOnLoop();
        // Back where the person was: an app other than Home comes to the front again. The state names
        // LG's own apps without "com.webos.app." (domain/names.cpp), so that is put back.
        if (previous.empty() || previous == "home" || previous.compare(0, 9, "com.tvweb") == 0)
            return;
        launchApp(previous.find('.') == std::string::npos ? "com.webos.app." + previous : previous,
                  "screentime.saver-return");
    });
}

void ScreenTimeEnforcer::launchApp(const std::string &appId, const std::string &action) {
    if (!allowControl_) {
        logControl(action, false);
        return;
    }
    Json request = Json::object();
    request.set("id", Json::text(appId));
    const std::weak_ptr<int> lifetime = lifetime_;
    if (!command(action, "com.webos.applicationManager/launch", request, "application-manager", false,
                 [this, lifetime, action](const LunaReply &reply) {
                     if (!lifetime.expired())
                         logControl(action, reply.response["returnValue"].boolean());
                 }))
        logControl(action, false);
}

// The idle power-off: the TV is on, nobody has pressed a key or changed an app, input or the volume, and
// nothing is playing. An HDMI input is never counted idle (the TV cannot see what a console or box is
// doing there). When the time is up a toast says so, and a minute later, if nothing has happened, the TV
// is switched off.
void ScreenTimeEnforcer::checkIdle() {
    const int minutes = idleMinutes();
    const Json snapshot = state_.snapshot();
    const double now = idleNow();
    const bool on = snapshot["power"]["systemOn"].boolean();
    const std::string app = snapshot["application"]["app"].string();
    // The media state is kept as one scalar of JSON text (see state/mediaValue).
    const std::string mediaText = snapshot["media"]["snapshot"].string();
    const bool playing = !mediaText.empty() && Json::parse(mediaText)["state"].string() == "playing";
    // Fork: the screen saver's own video is not someone watching: the TV still switches off.
    const bool busy = !saverShowing_ && (app.compare(0, 4, "hdmi") == 0 || playing);
    if (!minutes || !on || !allowControl_ || !allowPower_ || busy) {
        lastActivityMs_ = now;
        cancelIdle();
        return;
    }
    if (idleTimer_ || now - lastActivityMs_ < minutes * 60000.0)
        return;
    const double since = lastActivityMs_;
    if (logger_)
        logger_->info("screentime: idle for " + minutesText(minutes * 60.0) + ", warning before switching off");
    toast("The TV has been idle for " + minutesText(minutes * 60.0) +
          ". It switches off in a minute; press any key to keep it on.");
    idleTimer_ = loop_.scheduleAfter(timings_.grace, [this, since, minutes]() {
        idleTimer_ = 0;
        if (!running_ || lastActivityMs_ != since || idleMinutes() != minutes)
            return;
        if (logger_)
            logger_->info("screentime: idle for " + minutesText(minutes * 60.0) + ", switching off");
        powerOff();
        lastActivityMs_ = idleNow();
    });
    if (!idleTimer_ && logger_)
        logger_->error("screentime: could not schedule the idle grace period");
}

void ScreenTimeEnforcer::powerOff() {
    if (!allowControl_ || !allowPower_) {
        logControl("power off", false);
        return;
    }
    Json request = Json::object();
    request.set("reason", Json::text("remoteKey"));
    const std::weak_ptr<int> lifetime = lifetime_;
    const uint64_t generation = actionGeneration_;
    if (!command("screentime.power-off", "com.webos.service.tvpower/power/powerOff",
                    request, "tv-power", true,
                    [this, lifetime, generation](const LunaReply &reply) {
                        if (lifetime.expired() || generation != actionGeneration_) return;
                        if (reply.response["returnValue"].boolean()) {
                            logControl("power off", true);
                            return;
                        }
                        const LunaReply firstReply = reply;
                        powerTimer_ = loop_.scheduleAfter(timings_.powerSettle,
                            [this, lifetime, generation, firstReply]() {
                                if (lifetime.expired() || generation != actionGeneration_) return;
                                powerTimer_ = 0;
                                (void)luna_.call(
                                    "com.webos.service.tvpower/power/getPowerState", Json::object(),
                                    [this, lifetime, generation, firstReply](const LunaReply &stateReply) {
                                        if (lifetime.expired() || generation != actionGeneration_)
                                            return;
                                        const std::string raw =
                                            stateReply.response["state"].string();
                                        const Json mapped = names::powerState(Json::text(raw));
                                        if (mapped["display"].string() != "Unknown" &&
                                            !mapped["systemOn"].boolean()) {
                                            logControl("power off", true);
                                            return;
                                        }
                                        Json retry = Json::object();
                                        retry.set("reason", Json::text("localKey"));
                                        (void)command(
                                            "screentime.power-off-retry",
                                            "com.webos.service.tvpower/power/powerOff", retry,
                                            "tv-power", true,
                                            [this, lifetime, firstReply](const LunaReply &retryReply) {
                                                if (lifetime.expired()) return;
                                                const std::string error =
                                                    retryReply.response["errorText"].string();
                                                std::string lower = error;
                                                std::transform(lower.begin(), lower.end(),
                                                               lower.begin(), [](unsigned char c) {
                                                                   return static_cast<char>(std::tolower(c));
                                                               });
                                                logControl("power off",
                                                    retryReply.response["returnValue"].boolean() ||
                                                    lower.find("power is busy") != std::string::npos);
                                                (void)firstReply;
                                            }, "", true);
                                    });
                            });
                        if (!powerTimer_)
                            logControl("power off", false);
                    }, "", true))
        logControl("power off", false);
}

void ScreenTimeEnforcer::turnScreenOff() {
    if (!allowControl_) {
        logControl("screen off", false);
        return;
    }
    if (acting_)
        return; // one under way already
    acting_ = true;
    screenOffAttempt(actionGeneration_, true);
}

// Checks wait while acting_ is set, so an action ends here on every path: the screen is turned off
// at most twice, as on LCD panels turnOffScreen is refused or does nothing and the screen stays on.
void ScreenTimeEnforcer::screenOffAttempt(uint64_t generation, bool retryIfOn) {
    if (!isScreenSaver(state_.snapshot())) {
        sendScreenOff(generation, retryIfOn);
        return;
    }
    const std::weak_ptr<int> lifetime = lifetime_;
    injectKey(kKeyBack, timings_.keyPress, [this, lifetime, generation, retryIfOn](bool) {
        if (lifetime.expired() || generation != actionGeneration_) return;
        screenSaverTimer_ = loop_.scheduleAfter(timings_.screenSaver,
            [this, lifetime, generation, retryIfOn]() {
                if (lifetime.expired() || generation != actionGeneration_) return;
                screenSaverTimer_ = 0;
                sendScreenOff(generation, retryIfOn);
            });
        if (!screenSaverTimer_) {
            acting_ = false;
            logControl("screen saver dismissal", false);
        }
    });
}

void ScreenTimeEnforcer::sendScreenOff(uint64_t generation, bool retryIfOn) {
    const std::weak_ptr<int> lifetime = lifetime_;
    if (!command("screentime.screen-off",
                    "com.webos.service.tvpower/power/turnOffScreen", Json::object(),
                    "tv-screen", false,
                    [this, lifetime, generation, retryIfOn](const LunaReply &reply) {
                        if (lifetime.expired() || generation != actionGeneration_) return;
                        const bool accepted = reply.response["returnValue"].boolean();
                        logControl("screen off", accepted);
                        if (!accepted) {
                            acting_ = false;
                            return;
                        }
                        if (verifyTimer_)
                            loop_.cancelTimer(verifyTimer_);
                        verifyTimer_ = loop_.scheduleAfter(timings_.verify,
                            [this, lifetime, generation, retryIfOn]() {
                                if (lifetime.expired() || generation != actionGeneration_) return;
                                verifyTimer_ = 0;
                                if (!screenIsOn()) {
                                    acting_ = false;
                                } else if (retryIfOn) {
                                    if (logger_)
                                        logger_->info("screentime: the screen is on, turning it off once more");
                                    screenOffAttempt(generation, false);
                                } else {
                                    acting_ = false;
                                    logControl("screen off", false);
                                }
                            });
                        if (!verifyTimer_) {
                            acting_ = false;
                            logControl("screen off verification", false);
                        }
                    })) {
        acting_ = false;
        logControl("screen off", false);
    }
}

void ScreenTimeEnforcer::launchHome() {
    if (!allowControl_) {
        logControl("Home", false);
        return;
    }
    Json request = Json::object();
    request.set("id", Json::text("com.webos.app.home"));
    const std::weak_ptr<int> lifetime = lifetime_;
    if (!command("screentime.home", "com.webos.applicationManager/launch", request,
                    "application-manager", false,
                    [this, lifetime](const LunaReply &reply) {
                        if (lifetime.expired()) return;
                        if (reply.response["returnValue"].boolean()) {
                            logControl("Home", true);
                            return;
                        }
                        injectKey(kKeyLeftMeta, EventLoop::Milliseconds(100),
                                  [this, lifetime](bool ok) {
                                      if (!lifetime.expired()) logControl("Home", ok);
                                  });
                    }, "", true))
        injectKey(kKeyLeftMeta, EventLoop::Milliseconds(100),
                  [this, lifetime](bool ok) {
                      if (!lifetime.expired()) logControl("Home", ok);
                  });
}

void ScreenTimeEnforcer::injectKey(unsigned code, EventLoop::Milliseconds press,
                                   std::function<void(bool)> callback) {
    if (keyFd_ >= 0) {
        if (callback) callback(false);
        return;
    }
    const std::string path = inputDevicePath();
    keyFd_ = open(path.c_str(), O_WRONLY | O_CLOEXEC);
    const std::string fallback = rootPath(systemRoot_, "/dev/input/event1");
    if (keyFd_ < 0 && path != fallback)
        keyFd_ = open(fallback.c_str(), O_WRONLY | O_CLOEXEC);
    if (keyFd_ < 0) {
        if (callback) callback(false);
        return;
    }
    keyCode_ = code;
    keyCallback_ = std::move(callback);
    if (!writeKeyEvent(code, 1)) {
        close(keyFd_);
        keyFd_ = -1;
        std::function<void(bool)> failed = std::move(keyCallback_);
        if (failed) failed(false);
        return;
    }
    const std::weak_ptr<int> lifetime = lifetime_;
    keyTimer_ = loop_.scheduleAfter(press, [this, lifetime]() {
        if (lifetime.expired()) return;
        keyTimer_ = 0;
        const bool released = writeKeyEvent(keyCode_, 0);
        if (keyFd_ >= 0) close(keyFd_);
        keyFd_ = -1;
        std::function<void(bool)> callback = std::move(keyCallback_);
        keyCallback_ = std::function<void(bool)>();
        if (callback) callback(released);
    });
    if (!keyTimer_) {
        (void)writeKeyEvent(keyCode_, 0);
        close(keyFd_);
        keyFd_ = -1;
        std::function<void(bool)> failed = std::move(keyCallback_);
        keyCallback_ = std::function<void(bool)>();
        if (failed) failed(false);
    }
}

bool ScreenTimeEnforcer::writeKeyEvent(unsigned code, int value) {
    if (keyFd_ < 0)
        return false;
    unsigned char event[16] = {};
    const uint16_t type = value == -1 ? 0 : 1;
    const uint16_t eventCode = value == -1 ? 0 : static_cast<uint16_t>(code);
    const int32_t eventValue = value == -1 ? 0 : value;
    std::memcpy(event + 8, &type, sizeof(type));
    std::memcpy(event + 10, &eventCode, sizeof(eventCode));
    std::memcpy(event + 12, &eventValue, sizeof(eventValue));
    size_t offset = 0;
    while (offset < sizeof(event)) {
        const ssize_t written = write(keyFd_, event + offset, sizeof(event) - offset);
        if (written < 0 && errno == EINTR)
            continue;
        if (written <= 0)
            return false;
        offset += static_cast<size_t>(written);
    }
    if (value != -1) {
        const uint16_t syncType = 0;
        const uint16_t syncCode = 0;
        const int32_t syncValue = 0;
        std::memcpy(event + 8, &syncType, sizeof(syncType));
        std::memcpy(event + 10, &syncCode, sizeof(syncCode));
        std::memcpy(event + 12, &syncValue, sizeof(syncValue));
        offset = 0;
        while (offset < sizeof(event)) {
            const ssize_t written = write(keyFd_, event + offset, sizeof(event) - offset);
            if (written < 0 && errno == EINTR)
                continue;
            if (written <= 0)
                return false;
            offset += static_cast<size_t>(written);
        }
    }
    return true;
}

std::string ScreenTimeEnforcer::inputDevicePath() const {
    std::ifstream input(rootPath(procRoot_, "/bus/input/devices").c_str());
    bool rcu = false;
    std::string line;
    while (std::getline(input, line)) {
        if (line.find("Name=\"LGE RCU\"") != std::string::npos ||
            line.find("Name=\"Smart Remote RCU Input\"") != std::string::npos) {
            rcu = true;
            continue;
        }
        if (!rcu || line.find("Handlers=") == std::string::npos)
            continue;
        const size_t marker = line.find("event");
        if (marker == std::string::npos) {
            rcu = false;
            continue;
        }
        size_t end = marker + 5;
        while (end < line.size() && line[end] >= '0' && line[end] <= '9')
            ++end;
        if (end > marker + 5)
            return rootPath(systemRoot_, "/dev/input/") +
                   line.substr(marker, end - marker);
        rcu = false;
    }
    return rootPath(systemRoot_, "/dev/input/event1");
}

bool ScreenTimeEnforcer::screenIsOn() const {
    const Json power = state_.snapshot()["power"];
    return power["systemOn"].boolean() && power["screenOn"].boolean();
}

void ScreenTimeEnforcer::afterSwitchedOff(const service::ScreenTimeDue &due,
                                          bool screenOn) {
    if (!pendingAgain_ || pendingId_ != "again:" + due.id) {
        cancelPending();
        pendingAgain_ = true;
        pendingId_ = "again:" + due.id;
        const std::string id = due.id;
        pendingTimer_ = loop_.scheduleAfter(timings_.again, [this, id]() {
            pendingTimer_ = 0;
            pendingAgain_ = false;
            pendingId_.clear();
            const Assessment current = assess();
            const auto marker = switchedOff_.find(id);
            if (current.valid && current.tv.due && current.tv.id == id &&
                marker != switchedOff_.end() && marker->second == current.tvWindow)
                run("off", id, current.tvWindow);
        });
        if (!pendingTimer_) {
            if (logger_)
                logger_->error("screentime: could not schedule switched-on retry");
            cancelPending();
            return;
        }
    }
    if (!screenOn || pendingBlanking_)
        return;
    if (pendingTold_) {
        blankSoon(EventLoop::Milliseconds(0));
        return;
    }
    pendingTold_ = true;
    toast(due.text + " The screen goes off now, and the TV switches off in 5 minutes unless the limit is changed in Native Tv.");
    blankSoon(timings_.blank);
}

void ScreenTimeEnforcer::blankSoon(EventLoop::Milliseconds delay) {
    if (pendingId_.empty())
        return;
    pendingBlanking_ = true;
    if (blankTimer_)
        loop_.cancelTimer(blankTimer_);
    blankTimer_ = loop_.scheduleAfter(delay, [this]() {
        blankTimer_ = 0;
        pendingBlanking_ = false;
        if (pendingAgain_)
            run("screenOff", "");
    });
    if (!blankTimer_) {
        pendingBlanking_ = false;
        if (logger_)
            logger_->error("screentime: could not schedule screen blanking");
    }
}

void ScreenTimeEnforcer::cancelPending() {
    if (pendingTimer_)
        loop_.cancelTimer(pendingTimer_);
    if (blankTimer_)
        loop_.cancelTimer(blankTimer_);
    pendingTimer_ = blankTimer_ = 0;
    pendingId_.clear();
    pendingAgain_ = false;
    pendingTold_ = false;
    pendingBlanking_ = false;
}

void ScreenTimeEnforcer::saveSwitchedOff() {
    if (switchedOff_.empty()) {
        clearSwitchedOff();
        return;
    }
    Json state = Json::object();
    Json switched = Json::object();
    for (const auto &item : switchedOff_)
        if (!item.second.empty()) switched.set(item.first, Json::text(item.second));
    state.set("switchedOff", switched);
    std::string error;
    if (!switchedOffFile_.save(state, &error) && logger_)
        logger_->error("screentime: could not write switched-off state: " + error);
}

void ScreenTimeEnforcer::clearSwitchedOff() {
    switchedOff_.clear();
    for (const std::string &path : {switchedOffFile_.path(),
                                    switchedOffFile_.path() + ".last-good"}) {
        if (unlink(path.c_str()) != 0 && errno != ENOENT && logger_)
            logger_->error("screentime: could not remove switched-off state: " + path +
                           ": " + std::strerror(errno));
    }
}

void ScreenTimeEnforcer::logControl(const std::string &message, bool ok) {
    if (!logger_)
        return;
    logger_->write(ok ? LogLevel::Info : LogLevel::Warning,
                   "screentime: " + message + (ok ? " applied" : " failed"));
}

} // namespace daemon
} // namespace nativetv
