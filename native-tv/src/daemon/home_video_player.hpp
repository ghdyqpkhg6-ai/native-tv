#pragma once
// Fork: plays Home's live wallpaper (service/home_videos.hpp) through LG's media server
// (com.webos.media), for the TV app's id, so the TV's hardware decoder shows it on the video plane
// under the app's window; Home leaves its background see-through where it should show.
//
// Home asks for the video every few seconds while it is on screen. The player loads and plays the
// file, a long one from a random place; at its end (the subscription's endOfStream) a USB drive's
// folder plays its next video from its start, in name order and round again, and a live
// wallpaper (home-videos) or a folder's only file starts again. It unloads it when Home asks for
// nothing, asks for another file, or stops asking for 20 s (the TV app closed or crashed), so the
// decoder is never held for a screen that is gone.
#include "core/json.hpp"
#include "daemon/logger.hpp"
#include "daemon/luna.hpp"
#include <chrono>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

namespace nativetv {
namespace daemon {

class HomeVideoPlayer {
  public:
    HomeVideoPlayer(LunaClient &luna, Logger *logger);
    ~HomeVideoPlayer();
    HomeVideoPlayer(const HomeVideoPlayer &) = delete;
    HomeVideoPlayer &operator=(const HomeVideoPlayer &) = delete;

    // `path`: the file to keep playing, or empty to stop; `windowId`: the TV app's exported video
    // window, where the picture shows; `sound`: the file's own sound heard, else muted (the
    // default). Answers {playing, loading, error}.
    Json want(const std::string &path, const std::string &windowId, bool sound = false);

  private:
    struct State {
        std::mutex mutex;
        // path: what Home asks for; playing: the file loaded, the next of path's folder once
        // path has ended.
        std::string path, playing, windowId, mediaId, error;
        unsigned generation = 0;
        double durationMs = 0; // the playing file's length, once the media server names it
        bool loading = false, sound = false;
        bool fromStart = false; // a file that follows another plays from its beginning
        std::string next;       // set at an end with another video to go to; the watcher loads it
        std::chrono::steady_clock::time_point lastWant;
        std::shared_ptr<LunaSubscription> events;
    };
    static void start(LunaClient &luna, Logger *logger, const std::shared_ptr<State> &state,
                      std::unique_lock<std::mutex> &lock);
    static void stop(LunaClient &luna, const std::shared_ptr<State> &state, std::unique_lock<std::mutex> &lock);
    static void replace(LunaClient &luna, Logger *logger, const std::shared_ptr<State> &state,
                        std::unique_lock<std::mutex> &lock, const std::string &file, bool fromStart);
    void watch();

    LunaClient &luna_;
    Logger *logger_;
    std::shared_ptr<State> state_ = std::make_shared<State>();
    std::mutex watchMutex_;
    std::condition_variable watchWake_;
    bool stopping_ = false;
    unsigned checks_ = 0;
    std::thread watcher_;
};

} // namespace daemon
} // namespace nativetv
