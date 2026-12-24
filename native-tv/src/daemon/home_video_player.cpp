#include "daemon/home_video_player.hpp"
#include "service/home_videos.hpp"
#include <algorithm>
#include <dirent.h>
#include <random>
#include <utility>
#include <vector>

namespace nativetv {
namespace daemon {
namespace {
// The pipeline belongs to the TV app, whose window the video plays under.
const char *const kAppId = "com.tvweb.dashboard";
// Home asks every 5 s while the TV app is in front. Quiet longer than this, the player asks the TV
// what is in front instead: one of LG's own system screens over the app (Settings, the input list,
// volume, voice, notifications) keeps the video; another app (YouTube, Netflix, Live TV, an input)
// unloads it, so that app has the decoders. Without an answer for a minute, it unloads anyway.
const auto kQuiet = std::chrono::seconds(8);
const auto kUnanswered = std::chrono::seconds(60);

bool systemScreen(const std::string &appId) {
    if (appId.empty() || appId == kAppId || appId == "com.webos.app.home")
        return true;
    for (const char *part : {"settings", "inputcommon", "voice", "notification", "volume", "surfacemanager",
                             "quickset", "menu", "accessibility", "dialog", "popup"})
        if (appId.find(part) != std::string::npos)
            return true;
    return false;
}
const auto kCallTimeout = std::chrono::milliseconds(8000);

Json withMedia(const std::string &mediaId) {
    Json payload = Json::object();
    payload.set("mediaId", Json::text(mediaId));
    return payload;
}
void ignore(const LunaReply &) {}
// Fork: the playing speed, set after each play (a seek may take it back to 1). Its own speed needs no call.
void applyRate(LunaClient *client, const std::string &mediaId, double rate) {
    if (rate == 1)
        return;
    Json payload = withMedia(mediaId);
    payload.set("playRate", Json::numeric(rate));
    payload.set("audioOutput", Json::flag(false));
    client->call("com.webos.media/setPlayRate", payload, ignore, kAppId);
}

// Fork: a long video (a drive's 4K film) starts somewhere new each time it loads or loops, so Home
// does not open on the same minute every time; a short one (the TV's own 12 s clip) plays whole.
// The media server names the length once, in its sourceInfo event after load.
const double kShuffleFromMs = 120000, kShuffleTailMs = 60000;
double shuffledStart(double durationMs) {
    if (durationMs < kShuffleFromMs)
        return 0;
    thread_local std::mt19937 generator{std::random_device{}()}; // luna replies arrive on more than one thread
    std::uniform_real_distribution<double> pick(0, durationMs - kShuffleTailMs);
    return static_cast<double>(static_cast<long long>(pick(generator)) / 1000 * 1000);
}
// Fork: how long before its end a looping file is sought back to its start. currentTime arrives
// about every 200 ms, so this always catches one; the last fraction of a second is not missed.
const double kLoopLeadMs = 300;
double durationOf(const Json &sourceInfo) {
    if (!sourceInfo["seekable"].boolean(true))
        return 0;
    double longest = 0;
    for (const Json &program : sourceInfo["programInfo"].items())
        longest = std::max(longest, program["duration"].number(0));
    return longest;
}

// Fork: the video after `path` in its folder, in name order and round again, or empty when it is
// the folder's only one. A drive's folder holding several films plays them one after another.
// home-videos holds the live wallpapers to choose from, so one picked there loops on its own.
std::string nextInFolder(const std::string &path) {
    const size_t slash = path.rfind('/');
    if (slash == std::string::npos)
        return "";
    const std::string folder = path.substr(0, slash), current = path.substr(slash + 1);
    static const std::string kWallpaperFolder = "/home-videos";
    if (folder.size() >= kWallpaperFolder.size() &&
        folder.compare(folder.size() - kWallpaperFolder.size(), std::string::npos, kWallpaperFolder) == 0)
        return "";
    std::vector<std::string> names;
    if (DIR *directory = opendir(folder.c_str())) {
        while (const dirent *entry = readdir(directory))
            if (service::homeVideoName(entry->d_name))
                names.push_back(entry->d_name);
        closedir(directory);
    }
    std::sort(names.begin(), names.end());
    if (names.size() < 2)
        return "";
    const auto at = std::upper_bound(names.begin(), names.end(), current);
    return folder + "/" + (at == names.end() ? names.front() : *at);
}
} // namespace

HomeVideoPlayer::HomeVideoPlayer(LunaClient &luna, Logger *logger) : luna_(luna), logger_(logger) {
    watcher_ = std::thread(&HomeVideoPlayer::watch, this);
}

HomeVideoPlayer::~HomeVideoPlayer() {
    {
        std::lock_guard<std::mutex> lock(watchMutex_);
        stopping_ = true;
    }
    watchWake_.notify_all();
    if (watcher_.joinable())
        watcher_.join();
    std::unique_lock<std::mutex> lock(state_->mutex);
    stop(luna_, state_, lock);
}

Json HomeVideoPlayer::want(const std::string &path, const std::string &windowId, bool sound, bool folder,
                           double rate, int volume) {
    std::unique_lock<std::mutex> lock(state_->mutex);
    state_->lastWant = std::chrono::steady_clock::now();
    state_->folder = folder; // read at the next end
    if (rate != state_->rate) {
        state_->rate = rate;
        // The playing pipeline follows at once; a new one starts at this speed.
        if (!state_->mediaId.empty()) {
            Json payload = withMedia(state_->mediaId);
            payload.set("playRate", Json::numeric(rate));
            payload.set("audioOutput", Json::flag(false));
            luna_.call("com.webos.media/setPlayRate", payload, ignore, kAppId);
        }
    }
    volume = std::max(0, std::min(100, volume));
    if (sound != state_->sound || volume != state_->volume) {
        state_->sound = sound;
        state_->volume = volume;
        // The playing pipeline follows at once; a new one starts at this volume.
        if (!state_->mediaId.empty()) {
            Json volume = withMedia(state_->mediaId);
            volume.set("volume", Json::numeric(sound ? state_->volume : 0));
            luna_.call("com.webos.media/setVolume", volume, ignore, kAppId);
        }
    }
    // A new window (the TV app started again) needs a pipeline loaded for it.
    if (path != state_->path || (!path.empty() && windowId != state_->windowId)) {
        stop(luna_, state_, lock);
        state_->path = path;
        state_->playing = path;
        state_->windowId = windowId;
        state_->error.clear();
        if (!path.empty())
            start(luna_, logger_, state_, lock);
    }
    Json result = Json::object();
    result.set("ok", Json::flag(true));
    result.set("playing", Json::flag(!state_->mediaId.empty()));
    result.set("loading", Json::flag(state_->loading));
    result.set("error", Json::text(state_->error));
    return result;
}

void HomeVideoPlayer::start(LunaClient &luna, Logger *logger, const std::shared_ptr<State> &state,
                            std::unique_lock<std::mutex> &) {
    const unsigned generation = ++state->generation;
    state->loading = true;
    Json option = Json::object();
    option.set("appId", Json::text(kAppId));
    if (!state->windowId.empty())
        option.set("windowId", Json::text(state->windowId));
    Json inner = Json::object();
    inner.set("option", option);
    Json payload = Json::object();
    std::string uri = "file://";
    for (char c : state->playing) // a USB drive's folder or file may have spaces in its name
        uri += c == ' ' ? std::string("%20") : std::string(1, c);
    payload.set("uri", Json::text(uri));
    payload.set("type", Json::text("media"));
    payload.set("payload", inner);
    const std::weak_ptr<State> weak = state;
    LunaClient *client = &luna;
    const bool queued = luna.call(
        "com.webos.media/load", payload,
        [weak, generation, client, logger](const LunaReply &reply) {
            const std::shared_ptr<State> state = weak.lock();
            if (!state)
                return;
            const std::string mediaId = reply.response["mediaId"].string();
            std::lock_guard<std::mutex> lock(state->mutex);
            if (generation != state->generation) {
                // Stopped or changed while loading: this pipeline is nobody's.
                if (!mediaId.empty())
                    client->call("com.webos.media/unload", withMedia(mediaId), ignore, kAppId);
                return;
            }
            state->loading = false;
            if (mediaId.empty() || !reply.response["returnValue"].boolean()) {
                state->error = reply.error.empty() ? reply.response["errorText"].string("The TV did not load the video")
                                                   : reply.error;
                if (logger)
                    logger->warning("home video: load failed: " + state->error);
                return;
            }
            state->mediaId = mediaId;
            // A file loops by default, sought back to its start just before its end (kLoopLeadMs);
            // with `folder` the next video of its folder follows at the end (the watcher loads it).
            // A long file starts again at a new place (shuffledStart).
            LunaSubscriptionHandlers handlers;
            handlers.message = [weak, generation, client, mediaId, logger](const Json &event) {
                const bool loaded = event.has("sourceInfo"), ended = event.has("endOfStream");
                const bool tick = event.has("currentTime");
                if (!loaded && !ended && !tick)
                    return;
                const std::shared_ptr<State> state = weak.lock();
                if (!state)
                    return;
                double position = 0, rate = 1;
                {
                    std::lock_guard<std::mutex> lock(state->mutex);
                    if (generation != state->generation || state->mediaId != mediaId)
                        return;
                    if (loaded)
                        state->durationMs = durationOf(event["sourceInfo"]);
                    const std::string next = state->folder ? nextInFolder(state->playing) : std::string();
                    if (tick) {
                        // A looping file is sought back while it still plays, so its picture runs on
                        // with no stop and reload; with a next video to follow, the end is awaited.
                        // The media server nests it ({"currentTime": {"currentTime": ms, "mediaId": ..}});
                        // a bare number is taken too.
                        const Json at = event["currentTime"];
                        const double now = at.isObject() ? at["currentTime"].number(-1) : at.number(-1);
                        if (now < 0 || state->durationMs <= kLoopLeadMs * 2 || !next.empty())
                            return;
                        if (now < state->durationMs / 2) {
                            state->loopSought = false;
                            return;
                        }
                        if (state->loopSought || now < state->durationMs - kLoopLeadMs)
                            return;
                        state->loopSought = true;
                    } else if (ended) {
                        if (!next.empty()) {
                            state->next = next;
                            return;
                        }
                        state->loopSought = false;
                    }
                    position = loaded && state->fromStart ? 0 : shuffledStart(state->durationMs);
                    rate = state->rate;
                }
                if (loaded && position <= 0)
                    return; // short: it plays from its start
                if (loaded && logger)
                    logger->info("home video: starting at " + std::to_string(static_cast<long long>(position / 1000)) + " s");
                if (tick && logger)
                    logger->info("home video: looping before the end");
                if (ended && logger)
                    logger->info("home video: looping at the end");
                Json seek = withMedia(mediaId);
                seek.set("position", Json::numeric(position));
                client->call("com.webos.media/seek", seek, [client, mediaId, rate](const LunaReply &) {
                    client->call("com.webos.media/play", withMedia(mediaId), ignore, kAppId);
                    applyRate(client, mediaId, rate);
                }, kAppId);
            };
            state->events = client->subscribe("com.webos.media/subscribe", withMedia(mediaId), kAppId,
                                              std::move(handlers));
            if (state->events)
                (void)state->events->start();
            // Played once subscribed, so the sourceInfo that names the length is not missed.
            client->call("com.webos.media/play", withMedia(mediaId), ignore, kAppId);
            applyRate(client, mediaId, state->rate);
            // Silent unless Home settings switch the wallpaper's sound on.
            Json volume = withMedia(mediaId);
            volume.set("volume", Json::numeric(state->sound ? state->volume : 0));
            client->call("com.webos.media/setVolume", volume, ignore, kAppId);
            if (logger)
                logger->info("home video: playing " + state->playing);
        },
        kAppId, false, kCallTimeout);
    if (!queued) {
        state->loading = false;
        state->error = "Too many calls to the TV are waiting";
    }
}

void HomeVideoPlayer::stop(LunaClient &luna, const std::shared_ptr<State> &state, std::unique_lock<std::mutex> &) {
    ++state->generation;
    if (state->events) {
        state->events->stop();
        state->events.reset();
    }
    if (!state->mediaId.empty())
        luna.call("com.webos.media/unload", withMedia(state->mediaId), ignore, kAppId);
    state->mediaId.clear();
    state->loading = false;
    state->path.clear();
    state->playing.clear();
    state->next.clear();
    state->fromStart = false;
    state->windowId.clear();
}

// Fork: loads `file` in place of the one playing, for the same request and window.
void HomeVideoPlayer::replace(LunaClient &luna, Logger *logger, const std::shared_ptr<State> &state,
                              std::unique_lock<std::mutex> &lock, const std::string &file, bool fromStart) {
    // Copied first: `file` may be state->playing itself, which stop clears.
    const std::string path = state->path, windowId = state->windowId, playing = file;
    stop(luna, state, lock);
    state->path = path;
    state->windowId = windowId;
    state->playing = playing;
    state->fromStart = fromStart;
    start(luna, logger, state, lock);
}

void HomeVideoPlayer::watch() {
    std::unique_lock<std::mutex> wait(watchMutex_);
    while (!stopping_) {
        watchWake_.wait_for(wait, std::chrono::seconds(2));
        if (stopping_)
            break;
        std::unique_lock<std::mutex> lock(state_->mutex);
        if (!state_->next.empty() && !state_->path.empty()) {
            const std::string next = state_->next;
            if (logger_)
                logger_->info("home video: the video ended; next in its folder");
            replace(luna_, logger_, state_, lock, next, true);
            continue;
        }
        const auto quiet = std::chrono::steady_clock::now() - state_->lastWant;
        if (!state_->path.empty() && quiet > kUnanswered) {
            if (logger_)
                logger_->info("home video: Home stopped asking; unloading");
            stop(luna_, state_, lock);
            continue;
        }
        if (!state_->path.empty() && quiet > kQuiet) {
            const std::weak_ptr<State> weak = state_;
            const std::string path = state_->path;
            LunaClient *client = &luna_;
            Logger *logger = logger_;
            luna_.call("com.webos.applicationManager/getForegroundAppInfo", Json::object(),
                       [weak, path, client, logger](const LunaReply &reply) {
                           const std::shared_ptr<State> state = weak.lock();
                           if (!state || reply.timedOut || !reply.error.empty() ||
                               !reply.response["returnValue"].boolean(false))
                               return; // no answer: kept until kUnanswered
                           const std::string front = reply.response["appId"].string();
                           std::unique_lock<std::mutex> lock(state->mutex);
                           if (state->path != path)
                               return;
                           if (systemScreen(front)) {
                               state->lastWant = std::chrono::steady_clock::now();
                               return;
                           }
                           if (logger)
                               logger->info("home video: " + front + " is in front; unloading");
                           stop(*client, state, lock);
                       });
            continue;
        }
        // Every 10 s: a pipeline the TV dropped (its resource policy can take the decoders back)
        // is loaded again, so Home never sits over a video that is gone.
        if (++checks_ % 5 != 0 || state_->mediaId.empty())
            continue;
        const std::weak_ptr<State> weak = state_;
        const std::string mediaId = state_->mediaId;
        LunaClient *client = &luna_;
        Logger *logger = logger_;
        luna_.call("com.webos.media/getPipelineState", withMedia(mediaId),
                   [weak, mediaId, client, logger](const LunaReply &reply) {
                       const std::shared_ptr<State> state = weak.lock();
                       if (!state || reply.timedOut || !reply.error.empty() ||
                           reply.response["returnValue"].boolean(true))
                           return;
                       std::unique_lock<std::mutex> lock(state->mutex);
                       if (state->mediaId != mediaId || state->path.empty())
                           return;
                       if (logger)
                           logger->info("home video: the pipeline is gone; loading it again");
                       replace(*client, logger, state, lock, state->playing, state->fromStart);
                   },
                   kAppId);
    }
}

} // namespace daemon
} // namespace nativetv
