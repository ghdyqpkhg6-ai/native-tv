#pragma once

#include "core/json.hpp"
#include "daemon/command_policy.hpp"
#include "daemon/event_loop.hpp"
#include "daemon/json_file.hpp"
#include "domain/live_state.hpp"
#include "service/history_recorder.hpp"
#include "service/screen_time.hpp"
#include <atomic>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>

namespace nativetv {
namespace daemon {
class Logger;
class LunaClient;

struct ScreenTimeTimings {
    EventLoop::Milliseconds check{30000};
    EventLoop::Milliseconds grace{60000};
    EventLoop::Milliseconds blank{10000};
    EventLoop::Milliseconds again{300000};
    EventLoop::Milliseconds settle{5000};
    EventLoop::Milliseconds screenSaver{1500};
    EventLoop::Milliseconds verify{3000};
    EventLoop::Milliseconds keyPress{50};
    EventLoop::Milliseconds powerSettle{1500};
    EventLoop::Milliseconds idleSaverMinute{60000};
    std::function<int64_t()> wallNowMs;
    std::function<double()> steadyNowMs; // for the idle power-off; the steady clock when unset
    std::function<bool()> idleSaverInputAvailable;
    std::function<bool()> idleSaverStateLive;
    bool saverAllowed = true; // fork: false keeps the screen saver from starting with a live wallpaper
};

// Runs the screen-time policy on the daemon loop using the native state and
// history recorder. Settings persistence remains owned by the config bridge.
class ScreenTimeEnforcer {
  public:
    ScreenTimeEnforcer(EventLoop &loop, state::Cache &state,
                       service::HistoryRecorder &history, LunaClient &luna,
                       const std::string &dataRoot, const std::string &procRoot,
                       const std::string &systemRoot, Json settings, bool allowControl,
                       bool allowPower,
                       Logger *logger = nullptr,
                       ScreenTimeTimings timings = ScreenTimeTimings(),
                       CommandPolicyExecutor *commandPolicy = nullptr);
    ~ScreenTimeEnforcer();
    ScreenTimeEnforcer(const ScreenTimeEnforcer &) = delete;
    ScreenTimeEnforcer &operator=(const ScreenTimeEnforcer &) = delete;

    bool start();
    bool apply(const Json &settings, std::string *error = nullptr);
    void stop();
    // A key press or click was seen (called from any thread): the idle power-off starts counting again.
    void noteActivity();
    // Fork: the live wallpaper screen saver ("saverMinutes", "saverVideo"). After that long idle with
    // nothing playing, on neither an HDMI input nor Live TV, the server opens Native Tv Home and its
    // heartbeat tells the TV app to show the saver, which plays the chosen video. Any thread may ask.
    bool saverShowing() const;
    bool saverEnabled() const; // a saver time is set
    std::string saverVideo() const;
    std::string saverSource() const; // "video", "gallery" or "aurelle" (service/screen_time.hpp)
    // The TV app closed the saver (a key was pressed): the app that was open before it comes back.
    void closeSaver();
    bool idleScreensaverAvailable() const;
    bool setIdleScreensaverMinutes(int minutes);

  private:
    struct Assessment {
        bool valid = false;
        bool screenOn = false;
        int64_t localClockMs = 0;
        std::string day;
        // Which daily limit or bedtime tv is: the local day it counts, or the one its bedtime began.
        std::string tvWindow;
        std::string key;
        Json today;
        service::ScreenTimeDue tv;
        service::ScreenTimeDue app;
    };

    void applyOnLoop(const Json &settings);
    bool startChecks();
    void onStateChange(const state::Event &event);
    void powerChanged();
    void check();
    Assessment assess();
    void warnSoon(const Assessment &assessment);
    void warnOnce(const std::string &id, const std::string &message);
    void toast(const std::string &message);
    void run(const std::string &action, const std::string &id,
             const std::string &window = std::string());
    void powerOff();
    void checkIdle();
    void cancelIdle();
    int saverMinutes() const;
    void scheduleSaver(double delayMs = -1);
    void saverDue();
    void startSaver(const std::string &previousApp);
    void launchApp(const std::string &appId, const std::string &action);
    void activityOnLoop();
    void updateIdleScreensaver(bool activity);
    void cancelIdleScreensaver();
    bool canStartIdleScreensaver() const;
    double idleNow() const;
    int idleMinutes() const;
    void turnScreenOff();
    void screenOffAttempt(uint64_t generation, bool retryIfOn);
    void sendScreenOff(uint64_t generation, bool retryIfOn);
    void launchHome();
    bool command(const std::string &action, const std::string &uri,
                 const Json &payload, const std::string &resource,
                 bool requiresPower, LunaClient::Callback completion,
                 const std::string &appId = std::string(), bool urgent = false);
    void injectKey(unsigned code, EventLoop::Milliseconds press,
                   std::function<void(bool)> callback);
    bool writeKeyEvent(unsigned code, int value);
    void cancelKeyPress();
    void cancelActions();
    std::string inputDevicePath() const;
    bool screenIsOn() const;
    void afterSwitchedOff(const service::ScreenTimeDue &due, bool screenOn);
    void blankSoon(EventLoop::Milliseconds delay);
    void cancelPending();
    void saveSwitchedOff();
    void clearSwitchedOff();
    void logControl(const std::string &message, bool ok);

    EventLoop &loop_;
    state::Cache &state_;
    service::HistoryRecorder &history_;
    LunaClient &luna_;
    CommandPolicyExecutor *commandPolicy_;
    Logger *logger_;
    std::shared_ptr<int> lifetime_;
    std::string procRoot_;
    std::string systemRoot_;
    JsonFile switchedOffFile_;
    ScreenTimeTimings timings_;
    Json settings_;
    bool allowControl_;
    bool allowPower_;
    bool hasHomeApp_;
    bool running_ = false;
    bool listening_ = false;
    bool settling_ = false;
    bool wasScreenOn_ = false;
    bool acting_ = false;
    bool pendingAgain_ = false;
    bool pendingTold_ = false;
    bool pendingBlanking_ = false;
    std::string pendingId_;
    std::string warnedDay_;
    // The limit that switched the TV off, by id, with its window (Assessment::tvWindow).
    std::map<std::string, std::string> switchedOff_;
    // Bumped by stop() and apply(): a reply or timer of an action started before is dropped.
    uint64_t actionGeneration_ = 0;
    std::map<std::string, bool> warned_;
    EventLoop::TimerId checkTimer_ = 0;
    EventLoop::TimerId pendingTimer_ = 0;
    EventLoop::TimerId blankTimer_ = 0;
    EventLoop::TimerId settleTimer_ = 0;
    EventLoop::TimerId verifyTimer_ = 0;
    EventLoop::TimerId screenSaverTimer_ = 0;
    EventLoop::TimerId powerTimer_ = 0;
    EventLoop::TimerId keyTimer_ = 0;
    EventLoop::TimerId idleTimer_ = 0;
    EventLoop::TimerId idleSaverTimer_ = 0;
    int idleSaverMinutes_ = 0;
    bool idleSaverEligible_ = false;
    double lastActivityMs_ = 0;
    // Fork: the screen saver. `saverShowing_` and `saverVideo_` are read from the HTTP threads.
    EventLoop::TimerId saverTimer_ = 0;
    std::atomic<bool> saverShowing_{false};
    std::atomic<bool> saverEnabled_{false};
    double saverStartedMs_ = 0;
    std::string saverPreviousApp_;
    mutable std::mutex saverMutex_;
    std::string saverVideo_, saverSource_;
    // The power state before the latest change, compacted ("screensaver").
    std::string lastPowerState_;
    int keyFd_ = -1;
    unsigned keyCode_ = 0;
    std::function<void(bool)> keyCallback_;
};
} // namespace daemon
} // namespace nativetv
