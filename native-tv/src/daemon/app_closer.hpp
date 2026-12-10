#pragma once
// Fork: one app at a time. When an app comes to the front, the other apps still running behind it
// are closed, so they stop holding the TV's memory: a C4 has 1.7 GB, and YouTube left behind
// Lumen held 84 MB while the TV was swapping.
//
// LG's own apps (Live TV, the inputs, settings, LG's Home) and Native Tv's are never closed, and
// one of them coming to the front closes nothing, so Home and back to an app keeps it. Config key
// `oneAppAtATime` (default true); `allowControl: false` also turns it off.
#include "daemon/logger.hpp"
#include "daemon/luna.hpp"
#include <memory>
#include <string>

namespace nativetv {
namespace daemon {

// An app the user opened, which another app coming to the front may close.
bool closableApp(const std::string &appId);

class AppCloser {
  public:
    AppCloser(LunaClient &luna, Logger *logger);
    ~AppCloser();
    AppCloser(const AppCloser &) = delete;
    AppCloser &operator=(const AppCloser &) = delete;

    void start();

  private:
    void onFront(const std::string &appId);

    LunaClient &luna_;
    Logger *logger_;
    std::shared_ptr<LunaSubscription> subscription_;
    std::string front_; // the last app in front; on the event loop thread only
};

} // namespace daemon
} // namespace nativetv
