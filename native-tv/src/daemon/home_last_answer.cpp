#include "daemon/home_last_answer.hpp"
#include <utility>

namespace nativetv {
namespace daemon {

HomeLastAnswer::HomeLastAnswer(std::string path) : file_(std::move(path), 1024 * 1024) {}

Json HomeLastAnswer::apps() {
    std::lock_guard<std::mutex> lock(mutex_);
    load();
    return Json::parse(apps_);
}

Json HomeLastAnswer::devices() {
    std::lock_guard<std::mutex> lock(mutex_);
    load();
    return Json::parse(devices_);
}

std::string HomeLastAnswer::model() {
    std::lock_guard<std::mutex> lock(mutex_);
    load();
    return model_;
}

void HomeLastAnswer::keepApps(const Json &apps) {
    // A TV that lists no app at all is still starting.
    if (apps.isArray() && apps.size() > 0) keep(apps_, apps.dump(false));
}

void HomeLastAnswer::keepDevices(const Json &devices) {
    if (devices.isArray()) keep(devices_, devices.dump(false));
}

void HomeLastAnswer::keepModel(const std::string &model) {
    if (!model.empty()) keep(model_, model);
}

void HomeLastAnswer::load() {
    if (loaded_) return;
    loaded_ = true;
    const Json saved = file_.load().value;
    if (saved["apps"].isArray()) apps_ = saved["apps"].dump(false);
    if (saved["devices"].isArray()) devices_ = saved["devices"].dump(false);
    model_ = saved["model"].string();
}

void HomeLastAnswer::keep(std::string &held, const std::string &value) {
    std::lock_guard<std::mutex> lock(mutex_);
    load();
    if (held == value) return;
    held = value;
    Json document = Json::object();
    if (!apps_.empty()) document.set("apps", Json::parse(apps_));
    if (!devices_.empty()) document.set("devices", Json::parse(devices_));
    if (!model_.empty()) document.set("model", Json::text(model_));
    // One that cannot be written costs the next start its head start, nothing more.
    (void)file_.save(document);
}
} // namespace daemon
} // namespace nativetv
