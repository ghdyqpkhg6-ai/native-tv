#pragma once
// Fork: one app at a time, and optional apps and services only while they are used.
//
// When an app comes to the front, the other apps still running behind it are closed, so they stop
// holding the TV's memory: a C4 has 1.7 GB, and YouTube left behind Lumen held 84 MB while the TV
// was swapping. LG's own apps (Live TV, the inputs, settings, LG's Home) and Native Tv's are never
// closed, and one of them coming to the front closes nothing, so Home and back to an app keeps it.
// Config key `oneAppAtATime` (default false). On an 86NANO81 (webOS 10.3.2), closing the apps
// behind one that had just come to the front made the app manager's last-input handler open LG's
// Home over it about 200 ms after it showed, so every app outside those prefixes (the Homebrew
// Channel, YouTube AdFree, Lumen) seemed to close at once. Closed 3 s after the app showed, they
// stayed in front, so the closer waits kSettle and closes only if that app is still in front.
//
// An idle sweep, 3 minutes after the server starts and whenever the screen turns off, closes
// AirPlay's app (70 MB, loaded at boot; AirPlay's listener stays and opens it again when a cast
// arrives). It runs only while the screen is off: with an app in front, the close made the app
// manager's last-input handler open LG's Home over that app, as with one app at a time. Config key `onDemandServices` (default true). `allowControl: false` turns both off.
// ThinQ's services are left alone: the LG ThinQ app reaches the TV through them, so stopped, the
// TV dropped out of the app instead of starting them again when called.
//
// Events come from the server's state feed (StateSubscriptions), on the event loop thread.
#include "daemon/logger.hpp"
#include "daemon/luna.hpp"
#include <string>

namespace nativetv {
namespace daemon {

class EventLoop;

// An app the user opened, which another app coming to the front may close.
bool closableApp(const std::string &appId);

class AppCloser {
  public:
    AppCloser(LunaClient &luna, Logger *logger);
    AppCloser(const AppCloser &) = delete;
    AppCloser &operator=(const AppCloser &) = delete;

    // Either part may be off; with both off, the feed's events are ignored.
    void start(bool oneAppAtATime, bool onDemandServices, EventLoop *loop, const std::string &procRoot);

    void onFront(const std::string &appId);
    void onScreen(bool on);

  private:
    void sweep();
    void closeBehind(const std::string &appId);

    LunaClient &luna_;
    Logger *logger_;
    EventLoop *loop_ = nullptr;
    bool oneApp_ = false;
    bool onDemand_ = false;
    std::string front_; // the last app in front
    bool screenOff_ = false; // from the feed; until it reports, the screen counts as on
    unsigned long long closeTimer_ = 0; // EventLoop::TimerId of the pending closeBehind
};

} // namespace daemon
} // namespace nativetv
