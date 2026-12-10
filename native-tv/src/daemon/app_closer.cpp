#include "daemon/app_closer.hpp"

namespace nativetv {
namespace daemon {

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

AppCloser::~AppCloser() {
    if (subscription_)
        subscription_->stop();
}

void AppCloser::start() {
    if (subscription_)
        return;
    Json payload = Json::object();
    payload.set("subscribe", Json::flag(true));
    LunaSubscriptionHandlers handlers;
    // Messages arrive on the event loop thread.
    handlers.message = [this](const Json &response) {
        if (response.has("appId"))
            onFront(response["appId"].string());
    };
    handlers.error = [this](const std::string &error) {
        if (logger_)
            logger_->warning("apps: one app at a time: " + error);
    };
    subscription_ = luna_.subscribe("com.webos.applicationManager/getForegroundAppInfo", payload, "",
                                    std::move(handlers));
    if (subscription_)
        (void)subscription_->start();
}

void AppCloser::onFront(const std::string &appId) {
    if (appId == front_)
        return;
    front_ = appId;
    if (!closableApp(appId))
        return;
    LunaClient *luna = &luna_;
    Logger *logger = logger_;
    luna_.call("com.webos.applicationManager/running", Json::object(), [luna, logger, appId](const LunaReply &reply) {
        if (reply.timedOut || !reply.error.empty())
            return;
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

} // namespace daemon
} // namespace nativetv
