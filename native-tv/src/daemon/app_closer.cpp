#include "daemon/app_closer.hpp"

#include "daemon/event_loop.hpp"
#include "service/background_services.hpp"
#include <chrono>
#include <csignal>
#include <sys/types.h>

namespace nativetv {
namespace daemon {

namespace {
// Apps LG loads at boot that only one feature uses, opened again by that feature when needed.
const char *const kIdleApps[] = {"airplay"};
// Background services (service::background_services ids) that are dynamic on the bus, so they
// start again when called. The Google Home runtime is dynamic too, but is called again within a
// minute of being stopped, so stopping it saves nothing.
const char *const kIdleServices[] = {"iotclient", "buddyconnector", "thinqai"};
// How long an app stays in front before the apps behind it are closed (see app_closer.hpp).
const std::chrono::seconds kSettle(5);
} // namespace

bool closableApp(const std::string &appId) {
    if (appId.empty())
        return false;
    // LG's system apps, and Native Tv's (com.tvweb.dashboard, .home, .splash).
    for (const char *prefix : {"com.webos.", "com.palm.", "com.lge.", "com.lg.", "webos.", "com.tvweb."})
        if (appId.compare(0, std::char_traits<char>::length(prefix), prefix) == 0)
            return false;
    return true;
}

AppCloser::AppCloser(LunaClient &luna, Logger *logger) : luna_(luna), logger_(logger) {}

void AppCloser::start(bool oneAppAtATime, bool onDemandServices, EventLoop *loop,
                      const std::string &procRoot) {
    oneApp_ = oneAppAtATime;
    onDemand_ = onDemandServices;
    loop_ = loop;
    procRoot_ = procRoot.empty() ? "/proc" : procRoot;
    // Boot is when LG loads them; by 3 minutes it has settled.
    if (onDemand_ && loop)
        (void)loop->scheduleAfter(std::chrono::minutes(3), [this]() { sweep(); });
}

void AppCloser::onFront(const std::string &appId) {
    if (appId == front_)
        return;
    front_ = appId;
    if (closeTimer_ && loop_)
        loop_->cancelTimer(closeTimer_);
    closeTimer_ = 0;
    if (!oneApp_ || !loop_ || !closableApp(appId))
        return;
    closeTimer_ = loop_->scheduleAfter(kSettle, [this, appId]() {
        closeTimer_ = 0;
        if (front_ == appId)
            closeBehind(appId);
    });
}

void AppCloser::closeBehind(const std::string &appId) {
    LunaClient *luna = &luna_;
    Logger *logger = logger_;
    luna_.call("com.webos.applicationManager/running", Json::object(), [luna, logger, appId](const LunaReply &reply) {
        if (reply.timedOut || !reply.error.empty()) {
            if (logger)
                logger->warning("apps: could not list running apps: " +
                                (reply.timedOut ? std::string("timed out") : reply.error));
            return;
        }
        for (const Json &app : reply.response["running"].items()) {
            const std::string id = app["id"].string();
            if (id == appId || !closableApp(id))
                continue;
            Json close = Json::object();
            close.set("id", Json::text(id));
            luna->call("com.webos.applicationManager/closeByAppId", close, [logger, id, appId](const LunaReply &closed) {
                if (!logger)
                    return;
                if (closed.response["returnValue"].boolean(false))
                    logger->info("apps: closed " + id + " behind " + appId);
                else
                    logger->warning("apps: could not close " + id + ": " +
                                    closed.response["errorText"].string(closed.error));
            });
        }
    });
}

void AppCloser::onScreen(bool on) {
    if (!on)
        sweep();
}

void AppCloser::sweep() {
    if (!onDemand_)
        return;
    for (const char *id : kIdleServices) {
        for (int pid : service::backgroundServiceProcessIds(id, procRoot_)) {
            if (::kill(static_cast<pid_t>(pid), SIGTERM) == 0 && logger_)
                logger_->info(std::string("apps: stopped idle ") + id + " (starts again when called)");
        }
    }
    LunaClient *luna = &luna_;
    Logger *logger = logger_;
    const std::string front = front_;
    luna_.call("com.webos.applicationManager/running", Json::object(), [luna, logger, front](const LunaReply &reply) {
        if (reply.timedOut || !reply.error.empty())
            return;
        for (const Json &app : reply.response["running"].items()) {
            const std::string id = app["id"].string();
            bool idle = false;
            for (const char *candidate : kIdleApps)
                idle = idle || id == candidate;
            if (!idle || id == front)
                continue;
            Json close = Json::object();
            close.set("id", Json::text(id));
            luna->call("com.webos.applicationManager/closeByAppId", close, [logger, id](const LunaReply &closed) {
                if (logger && closed.response["returnValue"].boolean(false))
                    logger->info("apps: closed idle " + id);
            });
        }
    });
}

} // namespace daemon
} // namespace nativetv
