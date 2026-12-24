#pragma once
// Fork: plays Home's live wallpaper (service/home_videos.hpp) through LG's media server
// (com.webos.media), for the TV app's id, so the TV's hardware decoder shows it on the video plane
// under the app's window; Home leaves its background see-through where it should show.
//
// Home asks for the video every few seconds while it is on screen. The player loads and plays the
// file, a long one from a random place. By default the file loops: just before its end (the
// subscription's currentTime, about every 200 ms) it is sought back to its start while it still
// plays, so the picture never stops and reloads; endOfStream does the same if that moment is missed.
// With `folder` (Home settings > Live wallpaper > Play the folder's videos in turn) the next video of
// the same folder follows at the end instead, from its start, in name order and round again. It unloads it when Home asks for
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
    // `folder`: at its end the next video of the file's folder follows; else the file loops.
    // `rate`: the playing speed (1 its own; .75 and .5 slower), kept through every loop. With no
    // `windowId` an audio file (a song over the wallpaper) plays the same way, with nothing shown.
    // `volume`: how loud the sound is when heard, 0 to 100 (a song over the wallpaper stays low).
    Json want(const std::string &path, const std::string &windowId, bool sound = false, bool folder = false,
              double rate = 1, int volume = 100);

  private:
    struct State {
        std::mutex mutex;
        // path: what Home asks for; playing: the file loaded, the next of path's folder once
        // path has ended.
        std::string path, playing, windowId, mediaId, error;
        unsigned generation = 0;
        double durationMs = 0; // the playing file's length, once the media server names it
        bool loading = false, sound = false;
        bool folder = false;      // the folder's videos play in turn; false: the file loops
        double rate = 1;          // the playing speed asked for (com.webos.media/setPlayRate)
        int volume = 100;         // the volume when the sound is heard
        bool loopSought = false;  // sought back to the start ahead of the end; cleared once past it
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
