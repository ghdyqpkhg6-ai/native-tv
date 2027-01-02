// Fork: the photo screen saver. The pictures of the gallery (service/home_wallpapers.cpp), either the ones
// sent from Aurelle or all of them, full screen and one after the other: each moves very slowly while it
// shows and gives way to the next in a soft change. The time and date stand small at the foot, with the
// photo's own name across from them where it has one; they step a few pixels a minute and change sides every
// ten, so nothing holds its place on the panel. Late in the evening the photos are shown darker.
//
// Without pictures only the time shows, on black.
//
// "saver:photos" is the server's word that the saver is due (the heartbeat, home_motion.cpp): any key or click
// closes it and the server brings back the app that was open. "saver:try" is the same page opened from
// Settings, and closing it goes back there.
#include "core/operations.hpp"
#include "ui/application.hpp"
#include "ui/home_layout.hpp"
#include "ui/kit/ambience.hpp"
#include "ui/kit/tuning.hpp"
#include "ui/kit/widgets.hpp"
#include "ui/overlay_routes.hpp"
#include <algorithm>

namespace nativetv {
namespace {
constexpr kit::TypeStyle kTime = {104, 112, 300, -0.02f};
constexpr double kChangeMs = 1800, kAppearMs = 1200;
constexpr double kMissingMs = 8000; // a picture that has not arrived by then is passed over
constexpr int kSeconds = 20;
constexpr float kNight = .4f; // how much darker from ten in the evening to six

struct Photo {
    std::string asset, name;
};

// A name somebody gave, or the day Aurelle wrote: both have a space. A file's name says nothing.
std::string caption(const std::string &name) {
    return name.find(' ') == std::string::npos ? std::string() : name;
}

std::vector<Photo> photosOf(const Json &catalogue) {
    const Json wallpapers = catalogue["wallpapers"];
    const std::string revision = wallpapers["galleryRevision"].string();
    // The ones from Aurelle, unless all are asked for or none was sent.
    bool all = catalogue["saver"]["source"].string() == "gallery", sent = false;
    for (const Json &item : wallpapers["gallery"].items())
        sent = sent || sentPicture(item["id"].string());
    all = all || !sent;
    std::vector<Photo> photos;
    for (const Json &item : wallpapers["gallery"].items()) {
        if (!all && !sentPicture(item["id"].string()))
            continue;
        Photo photo;
        // A landscape fills the screen. The others stand whole on the canvas that was made for them, which
        // continues them to the screen's edges.
        photo.asset = "wallpaper:" + item["id"].string() +
                      (item["orientation"].string() == "landscape" ? "" : "-fit") +
                      (revision.empty() ? "" : "@" + revision);
        photo.name = caption(item["name"].string());
        photos.push_back(photo);
    }
    return photos;
}

// The way a photo moves while it shows: a little closer or a little further away, leaning to one side. The
// lean stays inside the margin the smaller scale leaves, so no edge ever shows.
Transform movement(size_t turn, double progress) {
    if (kit::motionLevel() == kit::MotionLevel::Off)
        return Transform();
    constexpr float near = 1.10f, far = 1.04f;
    static const float lean[][2] = {{1, .5f}, {-1, .6f}, {.8f, -.6f}, {-.7f, -.5f}};
    const float p = static_cast<float>(progress), along = 2 * p - 1;
    const float scale = turn % 2 ? near + (far - near) * p : far + (near - far) * p;
    const float roomX = kit::canvas::width * (far - 1) / 2 * .9f, roomY = kit::canvas::height * (far - 1) / 2 * .9f;
    const float *side = lean[turn % 4];
    return Transform::scaleAbout(kit::canvas::width / 2, kit::canvas::height / 2, scale, scale, side[0] * roomX * along,
                                 side[1] * roomY * along);
}

class PhotoSaverScreen final : public ScreenView {
  public:
    explicit PhotoSaverScreen(bool trial) : trial_(trial) {}

    std::string name() const override {
        return "saver:photos";
    }
    bool hasBar() const override {
        return false;
    }
    bool paintsWall() const override {
        return true;
    }
    bool takesAdminPin() const override {
        return false;
    }
    void enter(ScreenHost &host) override {
        load(host);
        host.motion().set("saver:in", 0);
        host.motion().set("saver:change", 0);
        dueAt_ = host.nowMs();
    }
    void leave(ScreenHost &host) override {
        host.motion().erasePrefix("saver:");
    }
    bool key(ScreenHost &host, Key) override {
        close(host);
        return true;
    }
    bool back(ScreenHost &host) override {
        close(host);
        return true;
    }
    void click(ScreenHost &host, const std::string &) override {
        close(host);
    }
    bool update(ScreenHost &host) override {
        const double now = host.nowMs();
        Motion &motion = host.motion();
        if (revision(host) != revision_) {
            // Pictures came or went while the saver shows: the one on screen stays until its change.
            const Photo shown = photos_.empty() ? Photo() : photos_[at_];
            load(host);
            if (shownAny_ && !photos_.empty()) {
                photos_.insert(photos_.begin(), shown);
                changing_ = false;
                motion.set("saver:change", 0);
            }
        }
        if (photos_.empty())
            return false;
        if (!shownAny_) {
            if (host.pictureReady(photos_[at_].asset)) {
                shownAny_ = true;
                bornAt_ = now;
                dueAt_ = now + seconds(host) * 1000;
                motion.tween("saver:in", 1, kAppearMs, kit::easing(kit::motion::ease::inOut));
            } else if (now - dueAt_ > kMissingMs)
                passOver(now);
            return false;
        }
        if (changing_ && !motion.moving("saver:change")) {
            at_ = next_;
            ++turn_;
            bornAt_ = nextBornAt_;
            side_ = nextSide_;
            changing_ = false;
            motion.set("saver:change", 0);
            dueAt_ = now + seconds(host) * 1000;
            host.invalidate();
        }
        if (!changing_ && photos_.size() > 1) {
            next_ = (at_ + 1) % photos_.size();
            // Asked for well before its turn, so the change never waits.
            const bool ready = host.pictureReady(photos_[next_].asset);
            if (now >= dueAt_ && ready) {
                changing_ = true;
                nextBornAt_ = now;
                nextSide_ = (host.view().minute / 10) % 2;
                motion.tween("saver:change", 1, kChangeMs, kit::easing(kit::motion::ease::inOut));
            } else if (now >= dueAt_ + kMissingMs) {
                photos_.erase(photos_.begin() + static_cast<std::ptrdiff_t>(next_));
                if (next_ < at_)
                    --at_;
            }
        }
        // The movement follows the frame's clock: an ambient tween keeps frames coming at half the rate.
        if (kit::motionLevel() != kit::MotionLevel::Off && !motion.moving("saver:move")) {
            motion.ambient("saver:move");
            motion.play("saver:move", Tween(0, 1, 4000, Easing::linear()));
        }
        return false;
    }
    void build(ScreenHost &host, kit::Paint paint) override {
        const ViewState &state = host.view();
        Scene &scene = paint.scene;
        const float in = static_cast<float>(host.motion().value("saver:in"));
        const float change = changing_ ? static_cast<float>(host.motion().value("saver:change")) : 0;
        scene.background = {0, 0, 0, 1};
        scene.hits.push_back({{0, 0, kit::canvas::width, kit::canvas::height}, "saver:close"});
        scene.pushClip({0, 0, kit::canvas::width, kit::canvas::height});
        if (shownAny_ && !photos_.empty()) {
            picture(host, scene, photos_[at_], turn_, bornAt_, in);
            if (changing_)
                picture(host, scene, photos_[next_], turn_ + 1, nextBornAt_, change);
        }
        scene.popClip();
        if (state.hour >= 22 || (state.hour >= 0 && state.hour < 6))
            scene.shape({0, 0, kit::canvas::width, kit::canvas::height}, {0, 0, 0, kNight});
        // A soft shade along the foot, so the white reads over a bright photo.
        Node &shade = scene.shape({0, 680, kit::canvas::width, 400}, {0, 0, 0, 0});
        shade.gradient = Gradient::between(0, {0, 0, 0, .55f}, {0, 0, 0, 0});
        const bool moves = changing_ && nextSide_ != side_;
        words(paint, state, side_, moves ? 1 - change : 1);
        if (moves)
            words(paint, state, nextSide_, change);
        if (photos_.empty())
            return;
        named(paint, state, photos_[at_].name, side_, in * (1 - change));
        if (changing_)
            named(paint, state, photos_[next_].name, nextSide_, change);
    }
    Json snapshot() const override {
        Json value = Json::object();
        value.set("photos", Json::numeric(static_cast<double>(photos_.size())));
        value.set("shown", Json::text(shownAny_ && !photos_.empty() ? photos_[at_].asset : ""));
        value.set("turn", Json::numeric(static_cast<double>(turn_)));
        value.set("changing", Json::flag(changing_));
        return value;
    }

  private:
    static std::string revision(const ScreenHost &host) {
        const Json catalogue = host.view().catalogue;
        return catalogue["wallpapers"]["galleryRevision"].string() + "|" + catalogue["saver"]["source"].string();
    }
    static double seconds(const ScreenHost &host) {
        const double chosen = host.view().catalogue["saver"]["seconds"].number(kSeconds);
        return std::max(5.0, std::min(600.0, chosen));
    }
    // The photos in an order of their own each time, every one before any comes again.
    void load(ScreenHost &host) {
        revision_ = revision(host);
        photos_ = photosOf(host.view().catalogue);
        const ViewState &state = host.view();
        uint32_t seed = static_cast<uint32_t>(((state.month * 31 + state.day) * 24 + state.hour) * 60 + state.minute) * 2654435761u + 1;
        for (size_t i = photos_.size(); i > 1; --i) {
            seed = seed * 1664525u + 1013904223u;
            std::swap(photos_[i - 1], photos_[(seed >> 8) % i]);
        }
        at_ = next_ = 0;
    }
    void passOver(double now) {
        photos_.erase(photos_.begin() + static_cast<std::ptrdiff_t>(at_));
        at_ = photos_.empty() ? 0 : at_ % photos_.size();
        dueAt_ = now;
    }
    void picture(const ScreenHost &host, Scene &scene, const Photo &photo, size_t turn, double born, float alpha) const {
        const double life = seconds(host) * 1000 + 2 * kChangeMs;
        const double progress = std::max(0.0, std::min(1.0, (host.nowMs() - born) / life));
        scene.pushTransform(movement(turn, progress));
        // picture(), not image(): that one leaves out the movement pushed around it.
        scene.picture({0, 0, kit::canvas::width, kit::canvas::height}, 0, 0, false, {1, 1, 1, alpha}).value = photo.asset;
        scene.popTransform();
    }
    // Where the words stand this minute: nine places a few pixels apart.
    static float stepX(const ViewState &state) {
        return static_cast<float>(((state.minute % 9) + 9) % 9 % 3) * 14;
    }
    static float stepY(const ViewState &state) {
        return static_cast<float>(((state.minute % 9) + 9) % 9 / 3) * 10;
    }
    static void words(kit::Paint paint, const ViewState &state, int side, float alpha) {
        const Node::Align align = side ? Node::Align::Right : Node::Align::Left;
        const float x = side ? kit::canvas::width - 96 - 900 - stepX(state) : 96 + stepX(state), y = 860 + stepY(state);
        paint.glyphs.text(paint.scene, {x, y, 900, kTime.line}, homeClockText(state), kTime, {1, 1, 1, .95f * alpha}, align);
        paint.glyphs.text(paint.scene, {side ? x - 5 : x + 5, y + kTime.line, 900, kit::type::bodyL.line}, homeDateText(state),
                          kit::type::bodyL, {1, 1, 1, .78f * alpha}, align);
    }
    static void named(kit::Paint paint, const ViewState &state, const std::string &name, int side, float alpha) {
        if (name.empty())
            return;
        const float x = side ? 96 + stepX(state) : kit::canvas::width - 96 - 760 - stepX(state);
        paint.glyphs.text(paint.scene, {x, 860 + stepY(state) + kTime.line, 760, kit::type::bodyL.line}, name,
                          kit::type::bodyL, {1, 1, 1, .62f * alpha}, side ? Node::Align::Left : Node::Align::Right);
    }
    // Once: the key that closes the saver may repeat while the page leaves.
    void close(ScreenHost &host) {
        if (closed_)
            return;
        closed_ = true;
        if (trial_) {
            host.open(returnRoute(host.cameFrom()));
            return;
        }
        host.services().write("saver", Operation::HomeSaver, Json::object());
        host.open("home");
    }

    bool trial_, closed_ = false;
    std::vector<Photo> photos_;
    std::string revision_;
    size_t at_ = 0, next_ = 0, turn_ = 0;
    bool shownAny_ = false, changing_ = false;
    double bornAt_ = 0, nextBornAt_ = 0, dueAt_ = 0;
    int side_ = 0, nextSide_ = 0;
};
} // namespace

bool sentPicture(const std::string &id) {
    return id.size() == 9 && id[0] == 'a' && id.find_first_not_of("0123456789abcdef", 1) == std::string::npos;
}

std::unique_ptr<ScreenView> makePhotoSaverScreen(const std::string &route) {
    return route == "saver:photos" || route == "saver:try"
               ? std::unique_ptr<ScreenView>(new PhotoSaverScreen(route == "saver:try"))
               : nullptr;
}
} // namespace nativetv
