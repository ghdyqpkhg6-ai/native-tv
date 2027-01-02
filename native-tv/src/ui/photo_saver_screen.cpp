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
constexpr double kAgainMs = 60000;  // and asked for again this much later: the server may have restarted
constexpr double kNightMs = 8000;   // getting darker in the evening takes this long
constexpr int kSeconds = 20;
constexpr float kNight = .4f; // how much darker from ten in the evening to six

struct Photo {
    std::string id, asset, name;
};
// A photo on the screen: when it came, how long it moves, and on which side the time stands over it.
struct Showing {
    Photo photo;
    size_t turn = 0;
    double bornAt = 0, lifeMs = 1;
    int side = 0;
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
        photo.id = item["id"].string();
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
        host.motion().set("saver:night", night(host) ? 1 : 0);
        night_ = night(host);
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
        if (night_ != night(host)) {
            night_ = !night_;
            motion.tween("saver:night", night_ ? 1 : 0, kNightMs, kit::easing(kit::motion::ease::inOut));
        }
        if (changing_ && !motion.moving("saver:change")) {
            shown_ = coming_;
            changing_ = false;
            motion.set("saver:change", 0);
            dueAt_ = now + seconds(host) * 1000;
            host.invalidate();
        }
        // Pictures came or went, or some did not arrive a while ago. Not in the middle of a change; the one
        // on the screen stays until its own.
        if (!changing_ && (revision(host) != revision_ || (missed_ && now >= againAt_)))
            load(host);
        if (!photos_.empty() && !changing_) {
            // Asked for well before its turn, so the change never waits.
            const Photo &next = photos_[at_];
            const bool ready = host.pictureReady(next.asset);
            if (ready && (!shownAny_ || now >= dueAt_)) {
                Showing &to = shownAny_ ? coming_ : shown_;
                to.photo = next;
                to.turn = shownAny_ ? shown_.turn + 1 : 0;
                to.bornAt = now;
                to.lifeMs = seconds(host) * 1000 + 2 * kChangeMs;
                to.side = (host.view().minute / 10) % 2;
                changing_ = shownAny_;
                motion.tween(shownAny_ ? "saver:change" : "saver:in", 1, shownAny_ ? kChangeMs : kAppearMs,
                             kit::easing(kit::motion::ease::inOut));
                if (!shownAny_)
                    dueAt_ = now + seconds(host) * 1000;
                shownAny_ = true;
                at_ = (at_ + 1) % photos_.size(); // one photo alone follows itself, moving another way
                askedAt_ = now;
            } else if (now >= std::max(dueAt_, askedAt_) + kMissingMs) {
                photos_.erase(photos_.begin() + static_cast<std::ptrdiff_t>(at_));
                at_ = photos_.empty() ? 0 : at_ % photos_.size();
                askedAt_ = now; // the next one gets its own time to arrive
                if (!missed_)
                    againAt_ = now + kAgainMs;
                missed_ = true;
            }
        }
        // The movement follows the frame's clock: an ambient tween keeps frames coming at half the rate.
        if (shownAny_ && kit::motionLevel() != kit::MotionLevel::Off && !motion.moving("saver:move")) {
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
        if (shownAny_)
            picture(host, scene, shown_, in);
        if (changing_)
            picture(host, scene, coming_, change);
        scene.popClip();
        const float dark = static_cast<float>(host.motion().value("saver:night")) * kNight;
        if (dark > 0)
            scene.shape({0, 0, kit::canvas::width, kit::canvas::height}, {0, 0, 0, dark});
        // A soft shade along the foot, so the white reads over a bright photo.
        Node &shade = scene.shape({0, 680, kit::canvas::width, 400}, {0, 0, 0, 0});
        shade.gradient = Gradient::between(0, {0, 0, 0, .55f}, {0, 0, 0, 0});
        const bool moves = changing_ && coming_.side != shown_.side;
        words(paint, state, shown_.side, moves ? 1 - change : 1);
        if (moves)
            words(paint, state, coming_.side, change);
        if (shownAny_)
            named(paint, state, shown_.photo.name, shown_.side, in * (1 - change));
        if (changing_)
            named(paint, state, coming_.photo.name, coming_.side, change);
    }
    Json snapshot() const override {
        Json value = Json::object();
        value.set("photos", Json::numeric(static_cast<double>(photos_.size())));
        value.set("shown", Json::text(shownAny_ ? shown_.photo.asset : ""));
        value.set("turn", Json::numeric(static_cast<double>(shown_.turn)));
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
    static bool night(const ScreenHost &host) {
        const int hour = host.view().hour;
        return hour >= 22 || (hour >= 0 && hour < 6);
    }
    // The photos in an order of their own each time, every one before any comes again; the one on the screen
    // comes last. Without any left, only the time stays.
    void load(ScreenHost &host) {
        revision_ = revision(host);
        photos_ = photosOf(host.view().catalogue);
        const ViewState &state = host.view();
        uint32_t seed = static_cast<uint32_t>(((state.month * 31 + state.day) * 24 + state.hour) * 60 + state.minute) * 2654435761u + 1;
        for (size_t i = photos_.size(); i > 1; --i) {
            seed = seed * 1664525u + 1013904223u;
            std::swap(photos_[i - 1], photos_[(seed >> 8) % i]);
        }
        for (size_t i = 0; shownAny_ && i + 1 < photos_.size(); ++i)
            if (photos_[i].id == shown_.photo.id)
                std::rotate(photos_.begin() + static_cast<std::ptrdiff_t>(i),
                            photos_.begin() + static_cast<std::ptrdiff_t>(i) + 1, photos_.end());
        at_ = 0;
        missed_ = false;
        askedAt_ = host.nowMs();
        if (photos_.empty()) {
            shownAny_ = false;
            shown_ = Showing();
            host.motion().set("saver:in", 0);
        }
        host.invalidate();
    }
    static void picture(const ScreenHost &host, Scene &scene, const Showing &one, float alpha) {
        const double progress = std::max(0.0, std::min(1.0, (host.nowMs() - one.bornAt) / one.lifeMs));
        scene.pushTransform(movement(one.turn, progress));
        // picture(), not image(): that one leaves out the movement pushed around it.
        scene.picture({0, 0, kit::canvas::width, kit::canvas::height}, 0, 0, false, {1, 1, 1, alpha}).value = one.photo.asset;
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
    size_t at_ = 0; // the next one
    Showing shown_, coming_;
    bool shownAny_ = false, changing_ = false, missed_ = false, night_ = false;
    double dueAt_ = 0, askedAt_ = 0, againAt_ = 0;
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
