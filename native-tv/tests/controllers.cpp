#include "ui/application.hpp"
#include "ui/home_layout.hpp"
#include <algorithm>
#include <clocale>
#include <cmath>
#include <cstdio>
#include <map>
#include <set>
#include <stdexcept>

using namespace nativetv;
namespace {
int checks = 0;
void check(bool condition, const char *message) {
    ++checks;
    if (!condition)
        throw std::runtime_error(message);
}
struct FakeTransport final : Services {
    struct Request {
        std::string channel;
        Operation operation;
        Json body;
    };
    std::vector<Request> requests;
    std::map<std::string, unsigned> revisions;
    unsigned read(const std::string &channel, Operation operation,
                  const Json &arguments = Json()) override {
        requests.push_back({channel, operation, arguments});
        return ++revisions[channel];
    }
    unsigned write(const std::string &channel, Operation operation, const Json &body) override {
        requests.push_back({channel, operation, body});
        return ++revisions[channel];
    }
    void cancel(const std::string &channel) override {
        ++revisions[channel];
    }
    size_t count(const std::string &channel) const {
        size_t count = 0;
        for (const auto &request : requests)
            if (request.channel == channel)
                ++count;
        return count;
    }
};
void reply(Application &app, const std::string &channel, const std::string &json, long status = 200,
           unsigned generation = 0) {
    Response response;
    response.generation = generation;
    response.channel = channel;
    response.status = status;
    response.bytes = json;
    app.response(response);
}
const char *catalogue =
    R"({"ok":true,"apps":[{"id":"a","title":"Alpha"}],"devices":[{"id":"hdmi1","name":"Console","port":1}],"channels":[],"order":{"app":["a"],"dev":["hdmi1"]},"layout":{"rows":["app","dev"],"hidden":{},"showInputs":true},"profiles":[{"id":"main","name":"Main","active":true}]})";
const char *feed =
    R"({"ok":true,"enabled":true,"titlesEnabled":true,"rows":[{"key":"trending","items":[{"id":7,"type":"movie","title":"Coast","overview":"A journey."}]}]})";
const Node *imageNode(const Scene &scene, const std::string &path) {
    for (const auto &node : scene.nodes)
        if (node.kind == Node::Kind::Image && node.value == path)
            return &node;
    return nullptr;
}
const Node *textNode(const Scene &scene, const std::string &value) {
    for (const auto &node : scene.nodes)
        if (node.kind == Node::Kind::Text && node.value == value)
            return &node;
    return nullptr;
}
// Frames at 60 Hz from `from` for `ms`: the animation advances by what the clock shows.
uint32_t run(Application &app, uint32_t from, uint32_t ms) {
    uint32_t at = from;
    for (uint32_t step = 0; step <= ms * 60 / 1000; ++step) {
        at = from + step * 1000 / 60;
        app.update(at);
    }
    return at;
}
// Pictures the test decides the readiness of.
struct FakePictures final : Pictures {
    std::vector<std::string> asked;
    std::map<std::string, TextureId> ready;
    std::set<std::string> failed; // pictures the server has none of
    ImageView view(const std::string &id, int width, int height, ImageFit fit, double) override {
        asked.push_back(id + "@" + std::to_string(width) + "x" + std::to_string(height) +
                        (fit == ImageFit::Contain ? "c" : ""));
        ImageView result;
        auto found = ready.find(id);
        if (found != ready.end()) {
            result.texture = found->second;
            result.fade = .5f;
        }
        result.failed = failed.count(id) != 0;
        return result;
    }
};
// A registered screen, to show what a screen added in its own file sees of the application.
struct ProbeScreen final : ScreenView {
    std::vector<Key> keys;
    std::vector<std::string> clicks, responses;
    bool entered = false, left = false, backHandled = false, focused = false;
    std::string name() const override {
        return "probe";
    }
    int barTab() const override {
        return -1;
    }
    void enter(ScreenHost &) override {
        entered = true;
    }
    void leave(ScreenHost &) override {
        left = true;
    }
    bool key(ScreenHost &, Key key) override {
        keys.push_back(key);
        return key == Key::Down || key == Key::Left;
    }
    bool back(ScreenHost &) override {
        bool handled = backHandled;
        backHandled = false;
        return handled;
    }
    void focus(ScreenHost &) override {
        focused = true;
    }
    void click(ScreenHost &, const std::string &id) override {
        clicks.push_back(id);
    }
    void response(ScreenHost &, const Response &response) override {
        responses.push_back(response.channel);
    }
    void build(ScreenHost &, kit::Paint paint) override {
        paint.scene.shape({100, 400, 300, 100}, kit::color::surface2, 12);
        paint.scene.hits.push_back({{100, 400, 300, 100}, "probe:hit"});
    }
};
ProbeScreen *probe = nullptr;
bool hasHit(const Scene &scene, const std::string &id) {
    for (const auto &hit : scene.hits)
        if (hit.id == id)
            return true;
    return false;
}
} // namespace
int main() {
    try {
        FakeTransport splashTransport;
        Application splash(splashTransport, "splash");
        check(splash.screenName() == "splash", "Native launch selects the OpenGL splash");
        check(splashTransport.requests.empty(), "The splash does not wait on daemon readiness");
        splash.update(1000);
        Scene splashScene = splash.scene();
        check(splashScene.background.r == kit::color::ink.r &&
                  splashScene.background.g == kit::color::ink.g &&
                  splashScene.background.b == kit::color::ink.b,
              "The startup splash covers the screen in Home's ink");
        check(splashScene.nodes.size() == 5 &&
                  imageNode(splashScene, "local:icons/material/mark.svg"),
              "The splash renders its Native Tv mark, its dot and three breathing dots");
        splash.key(Key::Back);
        check(splash.screenName() == "splash", "Remote keys do not dismiss startup splash");
        splash.active(false);
        check(!splash.update(1500), "A background splash pauses its animation");
        splash.active(true);
        check(splash.update(2000), "A resumed splash redraws its animation");

        {   // Fork: Home opens with what it showed last, before the server is up.
            FakeTransport waiting;
            Application home(waiting);
            home.holdForSetupCheck();
            home.update(16);
            check(!imageNode(home.scene(), "app:a"), "Without a memory the first frames wait for the server");
            home.remember(Json::parse("{\"ok\":false}"));
            check(!home.answeredCatalogue().valid(), "Something else than an answer is not shown");
            home.remember(Json::parse(catalogue));
            run(home, 32, 600);
            check(imageNode(home.scene(), "app:a"), "The remembered apps are on the screen");
            check(!home.answeredCatalogue().valid(), "They do not pass for the server's answer");
            reply(home, "catalogue", "", 0);
            run(home, 700, 5200);
            reply(home, "catalogue", "", 0);
            check(waiting.count("beat") == 0, "A server that is not up yet is not missed");
            check(!home.snapshot()["silent"].boolean(), "Nor is it said to be silent within six seconds");
            home.key(Key::Right);
            reply(home, "catalogue",
                  R"({"ok":true,"apps":[{"id":"a","title":"Alpha"},{"id":"b","title":"Beta"}],"devices":[],"channels":[],"order":{"app":["a","b"]},"layout":{"rows":["app"],"hidden":{}},"profiles":[]})");
            run(home, 6000, 600);
            check(imageNode(home.scene(), "app:b") && home.answeredCatalogue()["apps"].size() == 2,
                  "The server's answer takes its place");
            home.remember(Json::parse(catalogue));
            check(home.answeredCatalogue()["apps"].size() == 2, "And is not replaced by the memory again");
            run(home, 6700, 5200);
            check(waiting.count("beat") > 0, "From then on the heartbeat runs");
            FakeTransport fresh;
            Application setup(fresh);
            setup.remember(Json::parse(catalogue));
            reply(setup, "caps", R"({"ok":true,"setupNeeded":true})");
            check(setup.screenName() == "setup:welcome", "A server that needs its setup opens it all the same");
        }

        FakeTransport transport;
        Application app(transport);
        app.update(1000);
        reply(app, "catalogue", catalogue);
        reply(app, "discover", feed);
        check(app.snapshot()["rows"].number() == 2, "Live catalogue and feed rows are combined");
        check(app.snapshot()["row"].number() == 0 && app.snapshot()["column"].number() == 0,
              "Initial selection lands on the apps row, with the top picks behind it");
        app.key(Key::Down);
        check(app.snapshot()["row"].number() == 1 && app.snapshot()["column"].number() == 0,
              "Down reaches the first top pick");
        app.key(Key::Ok);
        check(app.screenName() == "details", "OK on a title opens details");
        check(transport.count("action") == 0, "Opening details does not launch the title");
        app.key(Key::Back);
        check(app.screenName() == "home" && app.snapshot()["row"].number() == 1,
              "Back restores Home's row selection");
        app.key(Key::Back);
        check(app.snapshot()["row"].number() == 0, "Back first returns to the first Home row");
        app.key(Key::Back);
        check(app.snapshot()["navigation"].boolean(), "Back from the first row goes to the bar");
        app.key(Key::Back);
        check(app.screenName() == "home" && app.snapshot()["navigation"].boolean() &&
                  transport.count("recents") == 0,
              "A tap of Back on the bar does nothing");
        app.longBack();
        check(app.screenName() == "quick:recents", "Back held opens recent apps");
        FakeTransport navigationTransport;
        Application navigation(navigationTransport);
        reply(navigation, "catalogue", catalogue);
        reply(navigation, "discover", feed);
        navigation.key(Key::Up); // from the apps row to the bar
        for (int i = 0; i < 3; ++i)
            navigation.key(Key::Right);
        navigation.key(Key::Ok);
        check(navigation.screenName() == "search",
              "From the first tab the third Right reaches Search, drawn left of Quick settings");
        FakeTransport gearTransport;
        Application gear(gearTransport);
        reply(gear, "catalogue", catalogue);
        reply(gear, "discover", feed);
        gear.key(Key::Up);
        gear.key(Key::Up);
        for (int i = 0; i < 4; ++i)
            gear.key(Key::Right);
        gear.key(Key::Ok);
        check(gear.screenName() == "quick", "A fourth Right reaches Quick settings");
        FakeTransport avatarTransport;
        Application avatar(avatarTransport);
        reply(avatar, "catalogue", catalogue);
        reply(avatar, "discover", feed);
        avatar.key(Key::Up);
        avatar.key(Key::Up);
        avatar.key(Key::Left);
        avatar.key(Key::Ok);
        check(avatar.screenName() == "profiles",
              "The avatar is on the bar's path with one profile, and opens Who's watching?");

        std::setlocale(LC_TIME, "C");
        Json twelveHourCatalogue = Json::parse(catalogue);
        twelveHourCatalogue["layout"].set("clockFormat", Json::text("12h"));
        FakeTransport clockTransport;
        Application clock(clockTransport);
        clock.wallClock(17, 5, 0, 25, 9);
        reply(clock, "catalogue", twelveHourCatalogue.dump());
        Scene twelveHourScene = clock.scene();
        const Node *twelveHourTime = textNode(twelveHourScene, "5:05");
        check(twelveHourTime && twelveHourTime->rect.x == 1556 && twelveHourTime->rect.y == 72 &&
                  twelveHourTime->rect.w == 100 && twelveHourTime->align == Node::Align::Right,
              "The 12-hour clock sits right-aligned before the brand name at the bar's right margin");
        Json twentyFourHourCatalogue = Json::parse(catalogue);
        FakeTransport clock24Transport;
        Application clock24(clock24Transport);
        clock24.wallClock(17, 5, 0, 25, 9);
        reply(clock24, "catalogue", twentyFourHourCatalogue.dump());
        check(textNode(clock24.scene(), "17:05") != nullptr,
              "The clock keeps the catalogue's 24-hour format");
        FakeTransport blackWallpaperTransport;
        Application blackWallpaper(blackWallpaperTransport);
        blackWallpaper.wallClock(6, 0);
        reply(blackWallpaper, "catalogue", catalogue);
        Scene blackScene = blackWallpaper.scene();
        bool hasWallpaper = false;
        for (const auto &node : blackScene.nodes)
            hasWallpaper = hasWallpaper ||
                           (node.kind == Node::Kind::Image &&
                            node.value.compare(0, 10, "wallpaper:") == 0);
        check(!hasWallpaper && blackWallpaper.snapshot()["wallpaper"].string() == "black",
              "A Home with no uploaded wallpaper keeps its OLED-black background");
        Json wallpapers = Json::parse(catalogue);
        wallpapers.set(
            "wallpapers",
            Json::parse(
                R"({"available":true,"slots":{"night":true,"morning":true,"afternoon":true,"evening":true},"revision":"r1"})"));
        FakeTransport wallpaperTransport;
        Application wallpaper(wallpaperTransport);
        wallpaper.update(1000);
        wallpaper.wallClock(5, 0);
        reply(wallpaper, "catalogue", wallpapers.dump());
        reply(wallpaper, "discover", feed);
        Scene loadingWallpaper = wallpaper.scene();
        const Node *nightPending = imageNode(loadingWallpaper, "wallpaper:night@r1");
        check(nightPending && nightPending->color.a == 0 &&
                  wallpaper.snapshot()["wallpaper"].string() == "loading-black",
              "A requested slot remains black until its image is decoded");
        wallpaper.imageFailed("wallpaper:night@r1");
        check(wallpaper.snapshot()["wallpaper"].string() == "failed-black" &&
                  wallpaper.scene().background.r < .06f,
              "A missing or offline wallpaper leaves the near-black ink fallback");
        wallpaper.imageReady("wallpaper:night@r1");
        check(wallpaper.snapshot()["wallpaper"].string() == "transitioning",
              "A successfully decoded first wallpaper fades in");
        wallpaper.update(1600);
        Scene fadingWallpaper = wallpaper.scene();
        const Node *fadingNight = imageNode(fadingWallpaper, "wallpaper:night@r1");
        check(fadingNight && fadingNight->color.a > 0 && fadingNight->color.a < .55f,
              "The first slot blends from black over the timed transition");
        wallpaper.update(3400);
        check(wallpaper.snapshot()["wallpaper"].string() == "visible",
              "The first wallpaper reaches its configured night opacity");
        struct SlotCheck {
            int hour;
            const char *slot;
            float opacity;
        } slotChecks[] = {{6, "morning", .7f}, {11, "afternoon", .62f},
                          {17, "evening", .72f}, {21, "night", .65f}};
        uint32_t slotTime = 3400;
        for (const auto &expected : slotChecks) {
            wallpaper.wallClock(expected.hour, 0);
            std::string asset = std::string("wallpaper:") + expected.slot + "@r1";
            wallpaper.imageReady(asset);
            slotTime += 2400;
            wallpaper.update(slotTime);
            Scene changedWallpaper = wallpaper.scene();
            const Node *visibleWallpaper = imageNode(changedWallpaper, asset);
            check(wallpaper.snapshot()["wallpaperSlot"].string() == expected.slot &&
                      wallpaper.snapshot()["wallpaper"].string() == "visible" &&
                      visibleWallpaper && std::fabs(visibleWallpaper->color.a - expected.opacity) < .01f,
                  "The Home clock selects and fades to the correct wallpaper time slot");
        }
        wallpaper.key(Key::Down); // from the apps row to the top pick, which the hero then shows
        run(wallpaper, slotTime, 1500);
        Scene focusedWallpaper = wallpaper.scene();
        const Node *carouselTitle = textNode(focusedWallpaper, "Coast");
        bool focusedCard = false;
        for (const auto &hit : focusedWallpaper.hits)
            focusedCard = focusedCard || hit.id == "card:1:0";
        check(wallpaper.snapshot()["wallpaper"].string() == "visible" &&
                  wallpaper.snapshot()["row"].number() == 1 && focusedCard && carouselTitle &&
                  carouselTitle->rect.x == 80 && carouselTitle->rect.w == 1400 &&
                  carouselTitle->color.a == 1,
              "The hero title keeps the design's geometry over the wallpaper");
        check(imageNode(focusedWallpaper, "wallpaper:night@r1"),
              "The uploaded wallpaper stays behind the hero");
        Json partialWallpapers = Json::parse(catalogue);
        partialWallpapers.set(
            "wallpapers",
            Json::parse(
                R"({"available":true,"slots":{"morning":true},"revision":"r1"})"));
        FakeTransport partialWallpaperTransport;
        Application partialWallpaper(partialWallpaperTransport);
        partialWallpaper.wallClock(1, 0);
        reply(partialWallpaper, "catalogue", partialWallpapers.dump());
        check(partialWallpaper.snapshot()["wallpaper"].string() == "black" &&
                  !imageNode(partialWallpaper.scene(), "wallpaper:night@r1"),
              "A time slot without an upload remains OLED black");
        FakeTransport pictureTransport;
        Application pictureApp(pictureTransport);
        reply(pictureApp, "catalogue", catalogue);
        check(pictureTransport.count("home-now") == 0, "Picture polling remains opt-in");
        Json withPicture = Json::parse(catalogue);
        withPicture["layout"].set("picture", Json::flag(true));
        reply(pictureApp, "catalogue", withPicture.dump());
        reply(pictureApp, "home-now", R"({"kind":"input","port":4})", 200,
              pictureTransport.revisions["home-now"]);
        check(pictureTransport.requests.back().body["port"].number() == 4,
              "Picture reads target the active input, independently of the focused card");
        unsigned oldPicture = pictureTransport.revisions["home-picture"];
        const char *hdr =
            R"({"ok":true,"signal":{"width":3840,"height":2160,"hz":24,"hdr":"hdr10"},"mode":{"display":"HDR Filmmaker"}})";
        reply(pictureApp, "home-picture", hdr, 200, oldPicture);
        check(pictureApp.snapshot()["picture"].string().find("3840 × 2160 at 24 Hz") !=
                  std::string::npos,
              "The native plate formats resolution and refresh rate");
        reply(pictureApp, "catalogue", withPicture.dump());
        reply(pictureApp, "home-now", R"({"kind":"app","appId":"netflix"})", 200,
              pictureTransport.revisions["home-now"]);
        check(pictureApp.snapshot()["picture"].string().empty(),
              "A changed video source clears the previous plate");
        check(pictureTransport.requests.back().body["app"].string() == "netflix",
              "App video metadata uses the active app ID");
        reply(pictureApp, "home-picture", hdr, 200, oldPicture);
        check(pictureApp.snapshot()["picture"].string().empty(),
              "A delayed input reply cannot replace the app picture");
        reply(
            pictureApp, "home-picture",
            R"({"ok":true,"signal":{"width":1920,"height":1080,"hz":23.98,"hdr":"dolby_vision"},"mode":{"display":"Cinema"}})",
            200, pictureTransport.revisions["home-picture"]);
        check(pictureApp.snapshot()["picture"].string().find("23.98 Hz  ·  Dolby Vision") !=
                  std::string::npos,
              "Fractional rates and Dolby Vision remain readable");
        reply(pictureApp, "catalogue", withPicture.dump());
        reply(pictureApp, "home-now", R"({"kind":"input","port":2})", 200,
              pictureTransport.revisions["home-now"]);
        reply(pictureApp, "home-picture", R"({"ok":true,"signal":null,"mode":null})", 200,
              pictureTransport.revisions["home-picture"]);
        check(pictureApp.snapshot()["picture"].string().empty(),
              "An input without a signal hides the plate");
        reply(pictureApp, "catalogue", withPicture.dump());
        reply(pictureApp, "home-now", R"({"kind":"input","port":4})", 200,
              pictureTransport.revisions["home-now"]);
        oldPicture = pictureTransport.revisions["home-picture"];
        reply(pictureApp, "catalogue", catalogue);
        reply(pictureApp, "home-picture", hdr, 200, oldPicture);
        check(pictureApp.snapshot()["picture"].string().empty(),
              "A delayed reply cannot restore a disabled plate");
        size_t recentReads = pictureTransport.count("recents");
        pictureApp.longPress();
        pictureApp.key(Key::Back);
        check(pictureTransport.count("recents") == recentReads &&
                  !pictureApp.snapshot()["editing"].boolean(),
              "Holding OK on an app, then a tap of Back, does not open the recent apps");
        pictureApp.longBack();
        const char *recent =
            R"({"ok":true,"apps":[{"id":"one","title":"One","image":true},{"id":"two","title":"Two","image":false}]})";
        reply(pictureApp, "recents", recent, 200, pictureTransport.revisions["recents"]);
        check(pictureApp.snapshot()["recentApps"].number() == 2, "Recents expose screenshot cards");
        run(pictureApp, 1000, 400);
        std::string image;
        for (const auto &node : pictureApp.scene().nodes)
            if (node.kind == Node::Kind::Image && node.value.find("recent:") == 0)
                image = node.value;
        check(!image.empty(), "A screenshot becomes a native image node");
        reply(pictureApp, "recents", recent, 200, pictureTransport.revisions["recents"]);
        std::string refreshed;
        for (const auto &node : pictureApp.scene().nodes)
            if (node.kind == Node::Kind::Image && node.value.find("recent:") == 0)
                refreshed = node.value;
        check(image != refreshed, "A refreshed screenshot gets a new renderer cache reference");
        pictureApp.key(Key::Right);
        pictureApp.key(Key::Down);
        check(pictureApp.snapshot()["recentFocus"].string() == "close",
              "Down focuses the selected card's Close action");
        size_t actions = pictureTransport.count("action");
        pictureApp.key(Key::Ok);
        pictureApp.key(Key::Ok);
        check(pictureTransport.count("action") == actions + 1 &&
                  pictureTransport.requests.back().body["id"].string() == "two",
              "Close targets its own card and held OK cannot duplicate it");
        reply(pictureApp, "action", R"({"ok":false,"error":"Refused"})", 400);
        check(pictureApp.snapshot()["recentApps"].number() == 2,
              "A failed close retains cards for retry");
        pictureApp.key(Key::Up);
        pictureApp.key(Key::Up);
        pictureApp.key(Key::Ok);
        check(pictureTransport.requests.back().body["action"].string() == "closeAll",
              "Up from the card selects Close all");
        reply(pictureApp, "action", R"({"ok":true,"apps":[]})");
        check(pictureApp.screenName() == "home", "Successful Close all returns to Home");
        pictureApp.longBack();
        reply(pictureApp, "recents", R"({"ok":false})", 200, pictureTransport.revisions["recents"]);
        size_t reads = pictureTransport.count("recents");
        pictureApp.key(Key::Ok);
        check(pictureTransport.count("recents") == reads + 1,
              "Unavailable recent apps can be retried without claiming the list is empty");

        // ---- Home on the kit: focus paths, tabs, hero, pages, idle and the beat ----------------
        const char *fullCatalogue =
            R"({"ok":true,"apps":[{"id":"a","title":"Alpha"},{"id":"b","title":"Beta"},{"id":"c","title":"Gamma"},{"id":"d","title":"Delta"},{"id":"e","title":"Epsilon"},{"id":"f","title":"Zeta"},{"id":"g","title":"Eta"},{"id":"h","title":"Theta"}],"devices":[{"id":"hdmi1","name":"Console","port":1},{"id":"hdmi2","name":"Stick","port":2,"unused":true}],"channels":[],"order":{"app":["a","b","c","d","e","f","g","h","lg-home"],"dev":["hdmi1","hdmi2"]},"layout":{"rows":["app","dev"],"hidden":{},"showInputs":true},"profiles":[{"id":"main","name":"Main","active":true}]})";
        const char *fullFeed =
            R"({"ok":true,"enabled":true,"titlesEnabled":true,"rows":[{"key":"trending","items":[{"id":1,"type":"movie","title":"One","overview":"First."},{"id":2,"type":"movie","title":"Two","overview":"Second."},{"id":3,"type":"tv","title":"Three","overview":"Third."},{"id":4,"type":"movie","title":"Four"},{"id":5,"type":"movie","title":"Five"},{"id":6,"type":"movie","title":"Six"},{"id":7,"type":"movie","title":"Seven"},{"id":8,"type":"movie","title":"Eight"},{"id":10,"type":"movie","title":"Ten"},{"id":11,"type":"movie","title":"Eleven"},{"id":12,"type":"movie","title":"Twelve"},{"id":13,"type":"movie","title":"Thirteen"},{"id":14,"type":"movie","title":"Fourteen"},{"id":15,"type":"movie","title":"Fifteen"}]},{"key":"movies","items":[{"id":9,"type":"movie","title":"Nine"}]}]})";
        FakeTransport homeTransport;
        Application home(homeTransport);
        home.update(0);
        reply(home, "catalogue", fullCatalogue);
        reply(home, "discover", fullFeed);
        check(home.snapshot()["slides"].number() == 6,
              "The hero cycles through at most six top picks");
        {
            // The carousel's titles leave the top picks row each time Home is built: the focus stays
            // on its card, back from a title's details and when the feed is read again.
            FakeTransport picksTransport;
            Application picks(picksTransport);
            picks.update(0);
            reply(picks, "catalogue", fullCatalogue);
            reply(picks, "discover", fullFeed);
            uint32_t picksMs = run(picks, 16, 1500);
            picks.key(Key::Down);
            picks.key(Key::Right);
            picksMs = run(picks, picksMs, 600);
            const std::string card = picks.snapshot()["focusCard"].string();
            check(card == "8", "The second of the top picks the carousel left has the focus");
            picks.key(Key::Ok);
            picksMs = run(picks, picksMs, 600);
            check(picks.screenName() == "details", "OK opens it");
            picks.key(Key::Back);
            picksMs = run(picks, picksMs, 600);
            check(picks.screenName() == "home" && picks.snapshot()["focusCard"].string() == card,
                  "Back from its details returns to it");
            reply(picks, "discover", fullFeed);
            run(picks, picksMs, 600);
            check(picks.snapshot()["focusCard"].string() == card, "A new read of the feed leaves it there");
        }
        // Entrance: nothing shows until its stagger delay, then each row's items rise in turn.
        Motion &motion = home.animation();
        check(motion.value("EC:0.0") == 1 && motion.value("ER:1") == 1,
              "Every item of a page that is entering starts hidden");
        uint32_t clockMs = run(home, 16, 200);
        check(motion.value("EC:0.0") < 1 && motion.value("EC:1.4") == 1,
              "Row 0 starts rising before row 1's staggered items");
        clockMs = run(home, clockMs, 1200);
        check(motion.value("EC:0.0") == 0 && motion.value("EC:1.5") == 0 &&
                  motion.value("ER:0") == 0,
              "The entrance finishes for every item");
        check(home.snapshot()["heroTitle"].string() == "One",
              "The hero shows the first top pick once its art is ready");
        // Focus: ring and lift follow the focused card, the row keeps the 4th slot. The apps
        // row starts focused, with the hero on the carousel; the top picks (row 1) hold the
        // eight titles the carousel's six left.
        check(motion.value("f:0.0") == 1 && motion.value("f:1.0") == 0,
              "The apps row starts focused");
        home.key(Key::Down);
        clockMs = run(home, clockMs, 300);
        check(motion.value("f:1.0") == 1 && home.snapshot()["rowCards"].number() == 8,
              "Down reaches the first of the top picks the carousel left");
        for (int i = 0; i < 6; ++i)
            home.key(Key::Right);
        clockMs = run(home, clockMs, 900);
        check(motion.value("f:1.6") == 1 && motion.value("f:1.0") == 0,
              "Focus moves with the keys and the old card drops its ring");
        float rowTarget = kit::geometry::rowScrollTarget(6, 8, 300, 24);
        check(rowTarget < 0 && std::fabs(motion.value("rx:1") - rowTarget) < .5,
              "The row scrolls so the focused card keeps the keyline slot");
        check(home.snapshot()["heroTitle"].string() == "Fourteen",
              "The hero follows a focused title after the key settles");
        home.key(Key::Down);
        clockMs = run(home, clockMs, 900);
        check(std::fabs(motion.value("sy") + 252) < .5 && motion.value("rd:1") == 1 &&
                  motion.value("rd:2") == 0,
              "Down snaps the stack one row up and dims the row left behind");
        Scene stacked = home.scene();
        check(hasHit(stacked, "card:2:0"), "The rows follow the focus");
        home.key(Key::Up);
        check(std::fabs(motion.value("sy")) < .5 || motion.moving("sy"),
              "Up to the top picks brings the stack back");
        home.key(Key::Up);
        check(!home.snapshot()["navigation"].boolean() && home.snapshot()["row"].number() == 0,
              "Up from the top picks reaches the apps row");
        clockMs = run(home, clockMs, 900);
        check(!home.snapshot()["heroTitle"].string().empty() && home.snapshot()["heroTitle"].string() != "Alpha",
              "An app has no preview in the hero: it stays on a top pick");
        home.key(Key::Up);
        check(home.snapshot()["navigation"].boolean(), "Up from the apps row focuses the bar");
        clockMs = run(home, clockMs, 900);
        check(std::fabs(motion.value("sy")) < .5, "The bar returns the stack to the top");

        // The bar: the pill leads with the focus, the page follows after the focus rests.
        kit::LegacyGlyphs glyphs;
        std::vector<Rect> tabBoxes = kit::tabRects(glyphs, {"Home", "Apps", "Inputs"});
        check(std::fabs(motion.value("pill:0") - tabBoxes[0].x) < .5 &&
                  std::fabs(motion.value("pill:1") - (tabBoxes[0].x + tabBoxes[0].w)) < .5,
              "The pill rests on the selected tab");
        home.key(Key::Right);
        clockMs = run(home, clockMs, 100);
        check(home.snapshot()["tab"].string() == "home" && motion.moving("pill:1"),
              "The pill leaves at once while the page waits for the focus to rest");
        double lead = motion.value("pill:1") - (tabBoxes[0].x + tabBoxes[0].w),
               trail = motion.value("pill:0") - tabBoxes[0].x;
        check(lead > trail,
              "The leading edge runs ahead of the trailing one, so the pill stretches");
        clockMs = run(home, clockMs, 600);
        check(home.snapshot()["tab"].string() == "apps" &&
                  std::fabs(motion.value("pill:0") - tabBoxes[1].x) < .5,
              "The page opens once the focus has rested on its tab");
        check(motion.value("pgx") == 0 && motion.value("wall") == 0,
              "The Apps page has no hero wall");
        home.key(Key::Right);
        home.key(Key::Left);
        clockMs = run(home, clockMs, 600);
        check(home.snapshot()["tab"].string() == "apps",
              "Moving along the tabs and back does not reload the page");
        // Home again: its hero comes back with the page.
        home.key(Key::Left);
        clockMs = run(home, clockMs, 2000);
        check(home.snapshot()["tab"].string() == "home" && home.snapshot()["heroTitle"].string() == "One" &&
                  motion.value("wall") == 1,
              "Coming back to Home shows its hero and wall again");
        home.key(Key::Right);
        clockMs = run(home, clockMs, 1000);

        // Apps: the apps by kind (this catalogue lists no kinds, so they come as one row).
        home.key(Key::Down);
        clockMs = run(home, clockMs, 800);
        check(home.snapshot()["navigation"].boolean() == false && home.snapshot()["row"].number() == 0 &&
                  home.snapshot()["column"].number() == 0,
              "Down from the Apps tab lands on the first tile");
        home.key(Key::Right);
        clockMs = run(home, clockMs, 800);
        check(home.snapshot()["column"].number() == 1 && motion.value("f:0.1") == 1 &&
                  motion.value("f:0.0") == 0,
              "The tile focus follows the row");

        // Back goes to the first tab from any other, then up one level at a time, and stops at the
        // bar; it never opens the recent apps.
        home.key(Key::Back);
        clockMs = run(home, clockMs, 600);
        check(home.snapshot()["tab"].string() == "home" && !home.snapshot()["navigation"].boolean() &&
                  home.snapshot()["row"].number() == 0,
              "Back from an Apps tile goes to the Home tab, focus on its apps row");
        home.key(Key::Down);
        check(home.snapshot()["row"].number() == 1, "Down from the apps row reaches the top picks");
        home.key(Key::Back);
        check(home.snapshot()["row"].number() == 0 && !home.snapshot()["navigation"].boolean(),
              "Back from the top picks goes to the apps row");
        home.key(Key::Back);
        check(home.snapshot()["navigation"].boolean(), "Back from the first row goes to the bar");
        home.key(Key::Back);
        check(home.screenName() == "home" && home.snapshot()["navigation"].boolean(),
              "Back on the bar does nothing");

        // Apps by kind: one row per kind. Holding OK lifts the focused row as a card; Up reaches its
        // buttons, Move kind picks the card up so that Down moves it, and Back finishes and saves.
        const char *kindCatalogue =
            R"({"ok":true,"apps":[{"id":"a","title":"Alpha","kind":"video"},{"id":"b","title":"Beta","kind":"music"},{"id":"c","title":"Gamma","kind":"games"}],"devices":[],"channels":[],"kinds":[{"key":"video","label":"Movies & TV"},{"key":"music","label":"Music & audio"},{"key":"games","label":"Games"}],"order":{"app":["a","b","c"],"dev":[]},"layout":{"rows":["app"],"hidden":{},"sort":{"app":"kind"},"showInputs":false,"showLgHome":false},"profiles":[{"id":"main","name":"Main","active":true}]})";
        FakeTransport kindTransport;
        Application kinds(kindTransport);
        kinds.update(0);
        reply(kinds, "catalogue", kindCatalogue);
        reply(kinds, "discover", fullFeed);
        uint32_t kindMs = run(kinds, 16, 1500);
        kinds.key(Key::Up);
        kinds.key(Key::Up);
        kinds.key(Key::Right);
        kinds.key(Key::Ok);
        kindMs = run(kinds, kindMs, 1200);
        check(kinds.snapshot()["tab"].string() == "apps" && kinds.snapshot()["rows"].number() == 3 &&
                  kinds.snapshot()["rowGroup"].string() == "video",
              "The Apps tab sorted by kind opens on the first kind's row");
        kinds.longPress();
        check(kinds.snapshot()["arranging"].boolean() && kinds.screenName() == "home",
              "Holding OK on a row lifts it as a card instead of opening the recent apps");
        kinds.key(Key::Up);    // the card's buttons: Hide
        kinds.key(Key::Right); // Move kind
        kinds.key(Key::Ok);    // picks the card up
        kinds.key(Key::Down);
        check(kinds.snapshot()["row"].number() == 1 && kinds.snapshot()["rowGroup"].string() == "video",
              "Down moves the carried card under the next one, the focus with it");
        // The ten-second refresh answers while a card is lifted: the move stays.
        reply(kinds, "catalogue", kindCatalogue);
        reply(kinds, "discover", fullFeed);
        check(kinds.snapshot()["arranging"].boolean() && kinds.snapshot()["row"].number() == 1 &&
                  kinds.snapshot()["rowGroup"].string() == "video",
              "A refresh that lands while a card is lifted does not put it back");
        kinds.key(Key::Down);
        kinds.key(Key::Down); // no row below the last: nothing moves
        kinds.key(Key::Ok);   // puts the card down
        size_t writes = kindTransport.requests.size();
        kinds.key(Key::Back); // finishes the card and saves
        const Json &saved = kindTransport.requests.back().body;
        check(!kinds.snapshot()["arranging"].boolean() && kindTransport.requests.size() == writes + 1 &&
                  kindTransport.requests.back().channel == "action" &&
                  saved["kinds"].size() == 3 && saved["kinds"][0].string() == "music" &&
                  saved["kinds"][1].string() == "games" && saved["kinds"][2].string() == "video",
              "Back finishes the card and saves the kinds in their new order");

        const auto replaced = [](std::string text, const std::string &from, const std::string &to) {
            text.replace(text.find(from), from.size(), to);
            return text;
        };
        // The Apps page has its own hidden apps (`hidden.appsTab`) apart from Home's row
        // (`hidden.app`). An Apps page by kind loses a kind whose apps are all hidden; arranging
        // saves the kinds with the missing one where it was.
        {
            const std::string hiddenKinds = replaced(kindCatalogue, R"("hidden":{})",
                                                     R"("hidden":{"app":[],"appsTab":["b"]})");
            FakeTransport hiddenTransport;
            Application hiddenApps(hiddenTransport);
            hiddenApps.update(0);
            reply(hiddenApps, "catalogue", hiddenKinds);
            reply(hiddenApps, "discover", fullFeed);
            uint32_t hiddenMs = run(hiddenApps, 16, 1500);
            hiddenApps.key(Key::Up);
            hiddenApps.key(Key::Up);
            hiddenApps.key(Key::Right);
            hiddenApps.key(Key::Ok);
            hiddenMs = run(hiddenApps, hiddenMs, 1200);
            check(hiddenApps.snapshot()["tab"].string() == "apps" &&
                      hiddenApps.snapshot()["rows"].number() == 2,
                  "A kind whose apps are all hidden has no row on the Apps page");
            check(!hasHit(hiddenApps.scene(), "card:2:0") && hasHit(hiddenApps.scene(), "card:1:0"),
                  "The hidden app has no tile");
            hiddenApps.longPress();
            hiddenApps.key(Key::Up);
            hiddenApps.key(Key::Right);
            hiddenApps.key(Key::Ok);
            hiddenApps.key(Key::Down);
            hiddenApps.key(Key::Ok);
            hiddenApps.key(Key::Back);
            const Json &order = hiddenTransport.requests.back().body;
            check(order["kinds"].size() == 3 && order["kinds"][0].string() == "games" &&
                      order["kinds"][1].string() == "music" && order["kinds"][2].string() == "video",
                  "Arranging the visible kinds leaves the kind with no row where it was");
            // Back on the Apps page is a step back to the first tab, not to the recent apps.
            hiddenApps.key(Key::Back);
            hiddenMs = run(hiddenApps, hiddenMs, 600);
            check(hiddenApps.snapshot()["tab"].string() == "home" &&
                      !hiddenApps.snapshot()["navigation"].boolean() &&
                      hiddenTransport.count("recents") == 0,
                  "Back from the Apps page by kind goes to the Home tab with focus in its content");
            check(hasHit(hiddenApps.scene(), "card:0:2"),
                  "An app hidden on the Apps page is still on Home's row");
            hiddenApps.key(Key::Right);
            hiddenApps.key(Key::Up);
            hiddenApps.key(Key::Up);
            hiddenApps.key(Key::Right);
            hiddenApps.key(Key::Ok);
            run(hiddenApps, hiddenMs, 1200);
            hiddenApps.longBack();
            check(hiddenApps.screenName() == "quick:recents" && hiddenTransport.count("recents") == 1,
                  "Back held opens the recent apps from the Apps tab");
        }
        // The other way round: an app hidden on Home's row stays on the Apps page.
        {
            const std::string hiddenOnHome = replaced(kindCatalogue, R"("hidden":{})",
                                                      R"("hidden":{"app":["b"],"appsTab":[]})");
            FakeTransport homeTransport;
            Application homeHidden(homeTransport);
            homeHidden.update(0);
            reply(homeHidden, "catalogue", hiddenOnHome);
            reply(homeHidden, "discover", fullFeed);
            uint32_t homeHiddenMs = run(homeHidden, 16, 1500);
            homeHidden.key(Key::Up); // Home's row: Alpha and Gamma only
            homeHiddenMs = run(homeHidden, homeHiddenMs, 200);
            check(hasHit(homeHidden.scene(), "card:0:1") && !hasHit(homeHidden.scene(), "card:0:2"),
                  "An app hidden on Home's row is not on it");
            homeHidden.key(Key::Up);
            homeHidden.key(Key::Right);
            homeHidden.key(Key::Ok);
            run(homeHidden, homeHiddenMs, 1200);
            check(homeHidden.snapshot()["tab"].string() == "apps" &&
                      homeHidden.snapshot()["rows"].number() == 3,
                  "and the Apps page by kind still has its row");
        }
        // The Apps page by kind has no head: three rows fit from y 160 and the page follows the
        // focus once it passes the second row, ending with the last rows flush with the screen.
        {
            const char *fiveKinds =
                R"({"ok":true,"apps":[{"id":"a","title":"A","kind":"video"},{"id":"b","title":"B","kind":"music"},{"id":"c","title":"C","kind":"games"},{"id":"d","title":"D","kind":"home"},{"id":"e","title":"E","kind":"tools"}],"devices":[],"channels":[],"kinds":[{"key":"video","label":"Movies & TV"},{"key":"music","label":"Music & audio"},{"key":"games","label":"Games"},{"key":"home","label":"Smart home"},{"key":"tools","label":"Tools"}],"order":{"app":["a","b","c","d","e"],"dev":[]},"layout":{"rows":["app"],"hidden":{"app":[]},"sort":{"app":"kind"},"showInputs":false,"showLgHome":false},"profiles":[{"id":"main","name":"Main","active":true}]})";
            FakeTransport fiveTransport;
            Application five(fiveTransport);
            five.update(0);
            reply(five, "catalogue", fiveKinds);
            reply(five, "discover", fullFeed);
            uint32_t fiveMs = run(five, 16, 1500);
            five.key(Key::Up);
            five.key(Key::Up);
            five.key(Key::Right);
            five.key(Key::Ok);
            fiveMs = run(five, fiveMs, 1200);
            check(five.snapshot()["rows"].number() == 5, "Five kinds are five rows");
            Motion &fiveMotion = five.animation();
            five.key(Key::Down);
            fiveMs = run(five, fiveMs, 800);
            check(std::fabs(fiveMotion.value("sy")) < .5, "The first two kind rows stay where they are");
            five.key(Key::Down);
            fiveMs = run(five, fiveMs, 800);
            check(std::fabs(fiveMotion.value("sy") + kit::look::rowPitch) < .5,
                  "On the third row the page moves up one row so the next one shows");
            for (int i = 0; i < 2; ++i)
                five.key(Key::Down);
            fiveMs = run(five, fiveMs, 800);
            check(five.snapshot()["row"].number() == 4 &&
                      std::fabs(fiveMotion.value("sy") + 2 * kit::look::rowPitch) < .5,
                  "The last rows end flush with the screen: three stay in view");
        }

        // An app's menu: holding OK on an app opens it. Move carries the app, the arrows swap it with
        // its neighbour and OK or Back saves with one request; Hide hides it at once with one request.
        const char *editCatalogue =
            R"({"ok":true,"apps":[{"id":"a","title":"Alpha"},{"id":"b","title":"Beta"},{"id":"c","title":"Gamma"},{"id":"h","title":"Hidden"}],"devices":[],"channels":[],"order":{"app":["a","h","b","c"],"dev":[]},"layout":{"rows":["app"],"hidden":{"app":["h"]},"sort":{"app":"recent"},"showInputs":false,"showLgHome":false},"profiles":[{"id":"main","name":"Main","active":true}]})";
        const auto layoutWrites = [](const FakeTransport &transport) {
            std::vector<Json> bodies;
            for (const auto &request : transport.requests)
                if (request.channel == "action" && request.operation == Operation::SetHomeLayout)
                    bodies.push_back(request.body);
            return bodies;
        };
        // `tab`: 0 holds OK on Home's apps row, 1 on the Apps page's grid.
        const auto editable = [&](Application &app, const std::string &catalogueJson, int tab) {
            app.update(0);
            reply(app, "catalogue", catalogueJson);
            reply(app, "discover", feed);
            uint32_t at = run(app, 16, 1500);
            if (tab) { // Home opens on the apps row; the bar is one Up
                app.key(Key::Up);
                app.key(Key::Right);
                app.key(Key::Ok);
                at = run(app, at, 1200);
            }
            app.longPress();
            run(app, at, 900); // the page settles under the focus
        };
        const std::string hiddenToast = "Alpha hidden. Settings, Home, Apps shows it again.";
        {
            FakeTransport transport;
            Application app(transport);
            editable(app, editCatalogue, 0);
            const Json opened = app.snapshot();
            check(opened["appMenu"].boolean() && opened["appMenuItem"].string() == "move" &&
                      !opened["editing"].boolean() && textNode(app.scene(), "Move") &&
                      textNode(app.scene(), "Hide from Home") && textNode(app.scene(), "Hidden apps") &&
                      hasHit(app.scene(), "appmenu:2"),
                  "Holding OK on an app opens its menu: Move, Hide from Home and Hidden apps, Move focused");
            check(opened["rowHead"].string() == "a,b,c" && opened["focusCard"].string() == "a" &&
                      !hasHit(app.scene(), "card:0:3"),
                  "The row stays as it was under the menu");
            app.key(Key::Ok); // Move
            check(app.snapshot()["editing"].boolean() && !app.snapshot()["appMenu"].boolean() &&
                      textNode(app.scene(), "Moving Alpha") && !hasHit(app.scene(), "card:0:3"),
                  "Move carries the app: the row says so and lists the shown apps only");
            app.key(Key::Up);
            app.key(Key::Down);
            check(app.snapshot()["editing"].boolean() && app.snapshot()["focusCard"].string() == "a" &&
                      app.snapshot()["rowHead"].string() == "a,b,c",
                  "Up and Down do nothing while an app is moved");
            app.key(Key::Right);
            check(app.snapshot()["rowHead"].string() == "b,a,c" && app.snapshot()["focusCard"].string() == "a",
                  "Right swaps the app with the one after it");
            app.key(Key::Ok);
            const auto writes = layoutWrites(transport);
            check(writes.size() == 1 &&
                      writes[0].dump() == R"({"order":{"app":["b","h","a","c"]}})",
                  "OK puts the app down and saves the order once, the hidden app where it was");
            check(!app.snapshot()["editing"].boolean() && app.snapshot()["rowHead"].string() == "b,a,c",
                  "The row shows the saved order at once");
        }
        {
            FakeTransport transport;
            Application app(transport);
            editable(app, editCatalogue, 0);
            app.key(Key::Ok); // Move
            app.key(Key::Right);
            app.key(Key::Back);
            check(layoutWrites(transport).size() == 1 && !app.snapshot()["editing"].boolean(),
                  "Back puts the app down and saves the move");
        }
        {
            FakeTransport transport;
            Application app(transport);
            editable(app, editCatalogue, 0);
            app.key(Key::Ok); // Move
            app.longPress();
            run(app, 3000, 400);
            check(layoutWrites(transport).empty() && !app.snapshot()["editing"].boolean() &&
                      !textNode(app.scene(), "Moving Alpha"),
                  "Holding OK again puts the app down, and with no change nothing is saved");
        }
        {
            FakeTransport transport;
            Application app(transport);
            editable(app, editCatalogue, 0);
            app.key(Key::Down);
            check(app.snapshot()["appMenuItem"].string() == "hide", "Down chooses the next item");
            app.key(Key::Back);
            check(!app.snapshot()["appMenu"].boolean() && !app.snapshot()["editing"].boolean() &&
                      !app.snapshot()["navigation"].boolean() && app.snapshot()["focusCard"].string() == "a" &&
                      layoutWrites(transport).empty(),
                  "Back closes the menu and changes nothing");
            app.longPress();
            run(app, 3000, 400);
            app.key(Key::Right);
            check(!app.snapshot()["appMenu"].boolean() && app.snapshot()["focusCard"].string() == "a" &&
                      layoutWrites(transport).empty(),
                  "Left and Right close it too");
        }
        {
            FakeTransport transport;
            Application app(transport);
            editable(app, editCatalogue, 0);
            app.key(Key::Down); // Hide from Home
            app.key(Key::Ok);
            auto writes = layoutWrites(transport);
            check(writes.size() == 1 && writes[0].dump() == R"({"hidden":{"app":["h","a"]}})",
                  "Hide from Home takes the app off Home at once: it joins the hidden ones, no order is sent");
            check(app.screenName() == "home" && !app.snapshot()["appMenu"].boolean() &&
                      !app.snapshot()["editing"].boolean() && app.snapshot()["rowHead"].string() == "b,c" &&
                      app.snapshot()["focusCard"].string() == "b",
                  "Home stays, the menu closes and the focus is on the app that took its place");
            run(app, 3000, 300);
            check(textNode(app.scene(), hiddenToast) != nullptr, "A toast says where the app is shown again");
            reply(app, "action", R"({"ok":true})");
            run(app, 3300, 100);
            check(textNode(app.scene(), hiddenToast) && !textNode(app.scene(), "Saved"),
                  "The save's answer leaves that toast up");
            // The next app is hidden the same way: hold OK on it, Hide.
            app.longPress();
            run(app, 3400, 400);
            check(app.snapshot()["appMenu"].boolean() && app.snapshot()["focusCard"].string() == "b",
                  "Holding OK on the app that took its place opens that app's menu");
            app.key(Key::Down);
            app.key(Key::Ok);
            writes = layoutWrites(transport);
            check(writes.size() == 2 && writes[1].dump() == R"({"hidden":{"app":["h","a","b"]}})" &&
                      app.snapshot()["rowHead"].string() == "c" && app.snapshot()["focusCard"].string() == "c",
                  "A second app is hidden with one more write");
            // Hiding on Home leaves the Apps page alone.
            app.key(Key::Up);
            app.key(Key::Right);
            app.key(Key::Ok);
            run(app, 4000, 1200);
            check(app.snapshot()["tab"].string() == "apps" && app.snapshot()["rowHead"].string() == "a,b,c",
                  "Apps hidden on Home are still on the Apps page");
        }
        {
            // A catalogue read before the save does not bring the hidden app back; a refusal does, by
            // the read that follows it. A move made meanwhile is not saved, and says so.
            FakeTransport transport;
            Application app(transport);
            editable(app, editCatalogue, 0);
            app.key(Key::Red);
            reply(app, "catalogue", editCatalogue);
            check(app.snapshot()["rowHead"].string() == "b,c", "A hidden app stays hidden while its save is on its way");
            app.longPress();
            run(app, 3000, 400);
            app.key(Key::Ok); // Move
            app.key(Key::Right);
            app.key(Key::Ok);
            run(app, 3400, 300);
            check(layoutWrites(transport).size() == 1 && app.snapshot()["rowHead"].string() == "b,c" &&
                      textNode(app.scene(), "Still saving the last change. Try again in a moment."),
                  "A move while a save is on its way goes back and says why");
            reply(app, "action", R"({"ok":false,"error":"No"})");
            reply(app, "catalogue", editCatalogue);
            check(app.snapshot()["rowHead"].string() == "a,b,c", "A refused hide brings the app back");
        }
        {
            FakeTransport transport;
            Application app(transport);
            editable(app, editCatalogue, 0);
            app.key(Key::Red);
            const auto writes = layoutWrites(transport);
            check(writes.size() == 1 && writes[0].dump() == R"({"hidden":{"app":["h","a"]}})" &&
                      !app.snapshot()["appMenu"].boolean() && app.snapshot()["rowHead"].string() == "b,c",
                  "Red in the menu hides the app too, as a shortcut");
        }
        {
            FakeTransport transport;
            Application app(transport);
            editable(app, editCatalogue, 0);
            check(app.activate("appmenu:1") && layoutWrites(transport).size() == 1 &&
                      app.snapshot()["rowHead"].string() == "b,c",
                  "A click on Hide from Home hides the app as OK does");
        }
        {
            FakeTransport transport;
            Application app(transport);
            editable(app, editCatalogue, 0);
            app.key(Key::Down);
            app.key(Key::Down);
            check(app.snapshot()["appMenuItem"].string() == "hidden", "Hidden apps is the last item");
            app.key(Key::Ok);
            check(app.screenName() == "dashboard:home" && layoutWrites(transport).empty(),
                  "Hidden apps opens the Home settings, where hidden apps are shown again");
        }
        {
            const std::string noneHidden =
                replaced(editCatalogue, R"("hidden":{"app":["h"]})", R"("hidden":{"app":[]})");
            FakeTransport transport;
            Application app(transport);
            editable(app, noneHidden, 0);
            check(app.snapshot()["appMenu"].boolean() && !textNode(app.scene(), "Hidden apps") &&
                      hasHit(app.scene(), "appmenu:1") && !hasHit(app.scene(), "appmenu:2"),
                  "With no app hidden there is no Hidden apps item");
        }
        {
            // LG Home has its own switch.
            const std::string withHome =
                replaced(replaced(editCatalogue, R"("order":{"app":["a",)", R"("order":{"app":["lg-home","a",)"),
                         R"("showLgHome":false)", R"("showLgHome":true)");
            FakeTransport transport;
            Application app(transport);
            editable(app, withHome, 0);
            check(app.snapshot()["focusCard"].string() == "lg-home" && app.snapshot()["appMenu"].boolean() &&
                      !textNode(app.scene(), "Hide from Home") && hasHit(app.scene(), "appmenu:1") &&
                      !hasHit(app.scene(), "appmenu:2"),
                  "LG Home's menu has no Hide: Move and Hidden apps only");
            app.key(Key::Red);
            check(layoutWrites(transport).empty() && !app.snapshot()["appMenu"].boolean(),
                  "LG Home cannot be hidden from the remote");
        }
        {
            // With the apps sorted by kind an app moves among its own kind; any move keeps the sort.
            const char *kindEdit =
                R"({"ok":true,"apps":[{"id":"a","title":"Alpha","kind":"video"},{"id":"b","title":"Beta","kind":"music"},{"id":"c","title":"Gamma","kind":"video"}],"devices":[],"channels":[],"kinds":[{"key":"video","label":"Movies & TV"},{"key":"music","label":"Music & audio"}],"order":{"app":["a","b","c"],"dev":[]},"layout":{"rows":["app"],"hidden":{"app":[]},"sort":{"app":"kind"},"showInputs":false,"showLgHome":false},"profiles":[{"id":"main","name":"Main","active":true}]})";
            FakeTransport transport;
            Application app(transport);
            editable(app, kindEdit, 0);
            app.key(Key::Ok);    // Move
            app.key(Key::Right); // a and c are both Movies & TV: they swap
            app.key(Key::Right); // Beta is Music: nothing moves
            check(app.snapshot()["focusCard"].string() == "a" && app.snapshot()["rowHead"].string() == "c,a,b",
                  "An app is swapped with the apps of its kind only");
            app.key(Key::Ok);
            const auto writes = layoutWrites(transport);
            check(writes.size() == 1 && writes[0].dump() == R"({"order":{"app":["c","a","b"]}})",
                  "A move among the apps of a kind saves their order and keeps the apps by kind");
        }
        {
            // The Apps page's grid has its own hidden apps: Home hides `h`, the Apps page `b`.
            const std::string pageCatalogue = replaced(editCatalogue, R"("hidden":{"app":["h"]})",
                                                       R"("hidden":{"app":["h"],"appsTab":["b"]})");
            FakeTransport transport;
            Application app(transport);
            editable(app, pageCatalogue, 1);
            check(app.snapshot()["appMenu"].boolean() && app.snapshot()["rowHead"].string() == "a,h,c" &&
                      !hasHit(app.scene(), "card:0:3") && textNode(app.scene(), "Hide from Apps"),
                  "On the Apps page the menu hides from the Apps page, which lists the apps hidden on Home");
            app.key(Key::Down);
            app.key(Key::Ok);
            const auto writes = layoutWrites(transport);
            check(writes.size() == 1 && writes[0].dump() == R"({"hidden":{"appsTab":["b","a"]}})" &&
                      app.snapshot()["rowHead"].string() == "h,c",
                  "Hide on the Apps page hides the app there and sends only the Apps page's list");
            // The apps hidden on the Apps page do not change Home's row.
            app.key(Key::Back);
            run(app, 4000, 600);
            app.key(Key::Up);
            check(app.snapshot()["tab"].string() == "home" && app.snapshot()["rowHead"].string() == "a,b,c",
                  "An app hidden on the Apps page is still on Home's row");
        }
        {
            // Holding OK anywhere but on an app does nothing; Back held is the only way to the
            // recent apps, and it is ignored while an app's menu is open.
            FakeTransport transport;
            Application app(transport);
            app.update(0);
            reply(app, "catalogue", editCatalogue);
            reply(app, "discover", feed);
            run(app, 16, 1500);
            app.key(Key::Down); // from the apps row to a title of the top picks
            app.longPress();
            check(app.screenName() == "home" && !app.snapshot()["appMenu"].boolean() &&
                      !app.snapshot()["editing"].boolean() && transport.count("recents") == 0,
                  "Holding OK on a title does nothing");
            app.key(Key::Up);
            app.key(Key::Up); // the bar
            app.longPress();
            check(!app.snapshot()["appMenu"].boolean() && transport.count("recents") == 0,
                  "Holding OK on the bar does nothing");
            app.key(Key::Down);
            app.longPress();
            check(app.snapshot()["appMenu"].boolean(), "Holding OK on an app opens its menu");
            app.longBack();
            check(app.snapshot()["appMenu"].boolean() && transport.count("recents") == 0,
                  "Back held is ignored while the menu is open");
            app.key(Key::Back);
            app.longBack();
            check(app.screenName() == "quick:recents" && transport.count("recents") == 1,
                  "Back held opens the recent apps from Home");
        }

        // The Native Tv tile is this client, already in front while Home shows it: OK opens the
        // settings in the client and asks the server for no launch, wherever the tile is; the
        // other apps still launch.
        const std::string ownApps =
            R"("apps":[{"id":"com.tvweb.dashboard","title":"Native Tv","kind":"tools"},{"id":"a","title":"Alpha","kind":"video"}],"devices":[],"channels":[],"kinds":[{"key":"tools","label":"Tools"},{"key":"video","label":"Movies & TV"}],"order":{"app":["com.tvweb.dashboard","a"],"dev":[]},)";
        const std::string ownProfiles = R"("profiles":[{"id":"main","name":"Main","active":true}]})";
        for (int layoutCase = 0; layoutCase < 2; ++layoutCase) {
            // 0: the apps row on Home's first page; 1: the Apps tab, by kind.
            const std::string layout =
                R"("layout":{"rows":["app"],"hidden":{},"showInputs":false,"showLgHome":false},)";
            FakeTransport ownTransport;
            Application own(ownTransport);
            own.update(0);
            reply(own, "catalogue", R"({"ok":true,)" + ownApps + layout + ownProfiles);
            reply(own, "discover", fullFeed);
            uint32_t ownMs = run(own, 16, 1500);
            if (layoutCase) { // Home opens on the apps row; the bar is one Up
                own.key(Key::Up);
                own.key(Key::Right); // the Apps tab, after Home's
                own.key(Key::Ok);
                ownMs = run(own, ownMs, 1200);
                check(own.snapshot()["tab"].string() == "apps", "The Apps tab opens for the tile");
            }
            check(own.snapshot()["column"].number() == 0, "The Native Tv tile is the one focused");
            size_t launches = ownTransport.count("action");
            own.key(Key::Ok);
            check(own.screenName() == "dashboard" && ownTransport.count("action") == launches,
                  "OK on the Native Tv tile opens the settings and sends no launch");
            own.key(Key::Back);
            check(own.screenName() == "home", "Back from the settings returns to Home");
            run(own, ownMs, 600);
            own.key(layoutCase ? Key::Down : Key::Right); // by kind, Alpha has its own row
            own.key(Key::Ok);
            check(ownTransport.count("open") == 1 && ownTransport.count("action") == launches &&
                      ownTransport.requests.back().operation == Operation::OpenHomeItem &&
                      ownTransport.requests.back().body["kind"].string() == "app" &&
                      ownTransport.requests.back().body["id"].string() == "a",
                  "OK on another app still launches it through the server");
            own.key(Key::Ok);
            check(ownTransport.count("open") == 1, "A second OK waits for the answer to the first");
            reply(own, "open", R"({"ok":false,"error":"Not now"})");
            own.key(Key::Ok);
            check(ownTransport.count("open") == 2, "After a failed launch OK asks again");
        }

        // Idle: after thirty quiet seconds the screen dims, and the first key only wakes it.
        clockMs = run(home, clockMs, 33000);
        check(home.snapshot()["idle"].boolean() && std::fabs(motion.value("dim") - .66) < .01,
              "The screen dims after thirty seconds without a key");
        size_t position = home.snapshot()["nav"].number();
        home.key(Key::Right);
        check(home.snapshot()["nav"].number() == position && !home.snapshot()["idle"].boolean(),
              "The first key after dimming only wakes the screen");
        clockMs = run(home, clockMs, 400);
        check(motion.value("dim") == 0, "The dim lifts quickly on the first key");
        home.key(Key::Right);
        check(home.snapshot()["nav"].number() != position, "The next key acts");

        // The beat: every five seconds, three silent beats raise the banner, a new build reloads.
        FakeTransport beatTransport;
        Application beating(beatTransport);
        beating.update(0);
        reply(beating, "catalogue", fullCatalogue);
        reply(beating, "discover", fullFeed);
        run(beating, 16, 4000);
        check(beatTransport.count("beat") == 0, "The beat waits five seconds");
        uint32_t beatClock = run(beating, 4016, 1500);
        check(beatTransport.count("beat") == 1 &&
                  beatTransport.requests.back().operation == Operation::HomeBeat,
              "Home beats the server every five seconds");
        reply(beating, "beat", R"({"ok":true,"build":"one","layoutVersion":"1","wallpapers":{"available":false}})");
        size_t catalogueReads = beatTransport.count("catalogue");
        beatClock = run(beating, beatClock, 5200);
        reply(beating, "beat", R"({"ok":true,"build":"one","layoutVersion":"2"})");
        check(beatTransport.count("catalogue") > catalogueReads,
              "A changed layout version reloads the catalogue");
        catalogueReads = beatTransport.count("catalogue");
        beatClock = run(beating, beatClock, 5200);
        reply(beating, "beat", R"({"ok":true,"build":"two","layoutVersion":"2"})");
        check(beatTransport.count("catalogue") > catalogueReads,
              "A new server build reloads Home's data");
        for (int i = 0; i < 3; ++i) {
            beatClock = run(beating, beatClock, 5200);
            reply(beating, "beat", "", 503);
        }
        check(beating.snapshot()["silent"].boolean(),
              "Three silent beats raise the not-answering banner");
        run(beating, beatClock, 400);
        check(beating.shows("Native Tv is not answering"), "The banner names the problem");
        reply(beating, "beat", R"({"ok":true,"build":"two","layoutVersion":"2"})");
        check(!beating.snapshot()["silent"].boolean(), "An answer takes the banner away");

        // The TV's start from cold: Home is up before the server. It asks again quickly and says
        // nothing at first; the banner is for a server that stays silent.
        FakeTransport coldTransport;
        Application cold(coldTransport);
        cold.update(0);
        size_t coldReads = coldTransport.count("catalogue");
        reply(cold, "catalogue", "", 0);
        check(!cold.snapshot()["silent"].boolean(), "One read without an answer raises no banner");
        uint32_t coldClock = run(cold, 16, 700);
        check(coldTransport.count("catalogue") > coldReads,
              "A first catalogue without an answer is asked for again within a second");
        for (int i = 0; i < 12; ++i) {
            reply(cold, "catalogue", "", 0);
            coldClock = run(cold, coldClock, 600);
        }
        check(cold.snapshot()["silent"].boolean(), "A server that stays silent raises the banner");
        reply(cold, "catalogue", fullCatalogue);
        check(!cold.snapshot()["silent"].boolean(), "The first answer takes it away");
        coldReads = coldTransport.count("catalogue");
        run(cold, coldClock, 2000);
        check(coldTransport.count("catalogue") <= coldReads + 1,
              "Once answered, the catalogue is read at its usual pace");

        // Screens registered in their own files are hosted without Home changing.
        FakeTransport hostTransport;
        Application host(hostTransport);
        host.update(0);
        reply(host, "catalogue", fullCatalogue);
        reply(host, "discover", fullFeed);
        host.screens().add([](const std::string &route) -> std::unique_ptr<ScreenView> {
            if (route != "probe")
                return nullptr;
            probe = new ProbeScreen();
            return std::unique_ptr<ScreenView>(probe);
        });
        host.open("probe");
        check(host.screenName() == "probe" && probe && probe->entered,
              "A registered screen is entered by its route");
        host.key(Key::Down);
        check(probe->keys.size() == 1 && !host.snapshot()["barFocus"].boolean(),
              "The screen gets the keys first and keeps the ones it uses");
        host.key(Key::Up);
        check(host.snapshot()["barFocus"].boolean(),
              "An unused Up gives the focus to the bar");
        host.key(Key::Down);
        check(probe->focused && !host.snapshot()["barFocus"].boolean(),
              "Down from the bar hands the focus back to the screen");
        Scene probeScene = host.scene();
        check(hasHit(probeScene, "probe:hit") && hasHit(probeScene, "nav:tab:0"),
              "The page is drawn under the top bar");
        host.click(200, 450);
        check(probe->clicks.size() == 1 && probe->clicks[0] == "probe:hit",
              "A click on the screen's hit reaches it");
        reply(host, "stats", R"({"ok":true})");
        check(probe->responses.size() >= 1 && probe->responses.back() == "stats",
              "Replies reach the screen");
        probe->backHandled = true;
        host.key(Key::Back);
        check(host.screenName() == "probe", "A screen can use Back for a level of its own");
        host.key(Key::Back);
        check(host.screenName() == "home", "Back leaves a registered screen for Home");

        // ---- Pictures: asked for at their drawn size, waited for by the hero, faded in -------
        const char *artFeed =
            R"({"ok":true,"enabled":true,"titlesEnabled":true,"rows":[{"key":"trending","items":[{"id":1,"type":"movie","title":"One","backdrop":"/b1.jpg"},{"id":2,"type":"movie","title":"Two","backdrop":"/b2.jpg"}]}]})";
        FakeTransport pictureHomeTransport;
        Application pictured(pictureHomeTransport);
        kit::LegacyGlyphs pictureGlyphs;
        FakePictures pictures;
        pictured.attach(pictureGlyphs, pictures);
        for (const char *app : {"a", "b", "c", "d", "e", "f", "g", "h"})
            pictures.ready[std::string("app:") + app] = 3; // the apps' icons are not this check's
        pictured.update(0);
        reply(pictured, "catalogue", fullCatalogue);
        reply(pictured, "discover", artFeed);
        uint32_t pictureClock = run(pictured, 16, 300);
        check(pictured.snapshot()["heroTitle"].string().empty(),
              "The hero keeps its place until the incoming art has been decoded");
        Scene waiting = pictured.scene();
        bool cardPicture = false;
        for (const auto &node : waiting.nodes)
            if (node.kind == Node::Kind::Image && node.texture == 0 && node.opacity == 0 &&
                node.value.empty())
                cardPicture = true;
        check(cardPicture, "A picture that has not arrived draws nothing over its placeholder");
        bool askedCard = false, askedHero = false;
        for (const auto &id : pictures.asked) {
            askedCard = askedCard || id == "tmdb:w500:/b1.jpg@330x186";
            askedHero = askedHero || id == "tmdb:w1280:/b1.jpg@1600x900";
        }
        check(askedCard && askedHero,
              "Cards are asked for at their focus-scaled size and the hero at 1600x900");
        pictures.ready["tmdb:w1280:/b1.jpg"] = 7;
        pictures.ready["tmdb:w500:/b1.jpg"] = 8;
        pictureClock = run(pictured, pictureClock, 200);
        check(pictured.snapshot()["heroTitle"].string() == "One", "The hero shows once its art is ready");
        Scene shown = pictured.scene();
        bool faded = false, hero = false;
        for (const auto &node : shown.nodes) {
            if (node.kind == Node::Kind::Image && node.texture == 8 && node.opacity == .5f)
                faded = true;
            if (node.kind == Node::Kind::Image && node.texture == 7 && node.rect.w == 1920)
                hero = true;
        }
        check(faded && hero, "Ready pictures carry the loader's fade-in and their texture");
        // The apps lead Home and enter on their icons, ahead of the feed: nothing is drawn until
        // the icons are in (a circle would enter as a colour and change under the eye), at most
        // 300 ms, and an icon the server has none of is not waited for.
        {
            FakeTransport iconTransport;
            Application iconed(iconTransport);
            FakePictures icons;
            iconed.attach(pictureGlyphs, icons);
            iconed.update(0);
            reply(iconed, "catalogue", fullCatalogue);
            uint32_t iconClock = run(iconed, 16, 200);
            check(!hasHit(iconed.scene(), "card:0:0"),
                  "The apps row is not drawn while its icons are on the way");
            bool askedIcon = false;
            for (const auto &id : icons.asked)
                askedIcon = askedIcon || id == "app:a@123x123";
            check(askedIcon, "The icons are asked for as soon as the rows exist, at the circles' size");
            for (const char *app : {"a", "b", "c", "d", "e", "f", "g", "h"})
                icons.ready[std::string("app:") + app] = 3;
            iconClock = run(iconed, iconClock, 300);
            check(hasHit(iconed.scene(), "card:0:0") && iconed.snapshot()["rows"].number() == 1,
                  "The apps enter on their icons, without the feed");
            reply(iconed, "discover", fullFeed);
            iconClock = run(iconed, iconClock, 300);
            check(iconed.snapshot()["rows"].number() == 3 && iconed.snapshot()["row"].number() == 0 &&
                      hasHit(iconed.scene(), "card:1:0"),
                  "The feed's rows enter when it answers and the focus stays on the apps row");

            FakeTransport lateTransport;
            Application late(lateTransport);
            FakePictures never;
            late.attach(pictureGlyphs, never);
            late.update(0);
            reply(late, "catalogue", fullCatalogue);
            uint32_t lateClock = run(late, 16, 250);
            check(!hasHit(late.scene(), "card:0:0"), "An icon that is slow holds its row back");
            run(late, lateClock, 500);
            check(hasHit(late.scene(), "card:0:0"),
                  "The apps enter without an icon that does not arrive within 300 ms");

            FakeTransport noneTransport;
            Application none(noneTransport);
            FakePictures missing;
            for (const char *app : {"a", "b", "c", "d", "e", "f", "g", "h"})
                missing.failed.insert(std::string("app:") + app);
            none.attach(pictureGlyphs, missing);
            none.update(0);
            reply(none, "catalogue", fullCatalogue);
            run(none, 16, 250);
            check(hasHit(none.scene(), "card:0:0"), "An icon the server has none of is not waited for");
        }
        // A picture that never arrives holds the hero back only briefly.
        FakeTransport slowTransport;
        Application slow(slowTransport);
        FakePictures nothing;
        slow.attach(pictureGlyphs, nothing);
        slow.update(0);
        reply(slow, "catalogue", fullCatalogue);
        reply(slow, "discover", artFeed);
        run(slow, 16, 2500);
        check(slow.snapshot()["heroTitle"].string() == "One",
              "The hero is not held back for ever by art that does not arrive");
        // The wallpaper starts fading in by itself once its picture is ready.
        FakeTransport wallpaperHomeTransport;
        Application wallpaperHome(wallpaperHomeTransport);
        FakePictures wallpaperPictures;
        wallpaperHome.attach(pictureGlyphs, wallpaperPictures);
        wallpaperHome.update(0);
        wallpaperHome.wallClock(5, 0);
        reply(wallpaperHome, "catalogue", wallpapers.dump());
        run(wallpaperHome, 16, 200);
        check(wallpaperHome.snapshot()["wallpaper"].string() == "loading-black",
              "The wallpaper waits for its picture");
        wallpaperPictures.ready["wallpaper:night@r1"] = 9;
        run(wallpaperHome, 300, 100);
        check(wallpaperHome.snapshot()["wallpaper"].string() == "transitioning",
              "The wallpaper fades in as soon as the loader has it");
        // A theme with a dock lays Home out as one scroll: Home's first apps with Search and Settings on
        // the dock, then every app, the picks and the inputs, the page rising from the dock to the grid, the bar resting as a pill and
        // coming in while focus is on it, and the apps edited as one row.
        {
            const char *dockCatalogue =
                R"({"ok":true,"apps":[{"id":"a1","title":"A1"},{"id":"a2","title":"A2"},{"id":"a3","title":"A3"},{"id":"a4","title":"A4"},{"id":"a5","title":"A5"},{"id":"a6","title":"A6"},{"id":"a7","title":"A7"},{"id":"a8","title":"A8"},{"id":"a9","title":"A9"}],"devices":[{"id":"hdmi1","name":"Console","port":1}],"channels":[],"order":{"app":["a1","a2","a3","a4","a5","a6","a7","a8","a9"],"dev":["hdmi1"]},"layout":{"rows":["app","dev"],"hidden":{},"showInputs":true},"profiles":[{"id":"main","name":"Main","active":true}]})";
            kit::useTheme("n-apple-tv");
            FakeTransport dockTransport;
            Application dock(dockTransport);
            dock.update(0);
            dock.wallClock(17, 5, 0, 25, 9);
            reply(dock, "catalogue", dockCatalogue);
            reply(dock, "discover", feed);
            uint32_t dockMs = run(dock, 16, 1500);
            Motion &dockMotion = dock.animation();
            check(dock.snapshot()["rows"].number() == 4 && dock.snapshot()["rowCards"].number() == 6 &&
                      dock.snapshot()["rowHead"].string() == "a1,a2,a3",
                  "The dock is the first row, every app the second, then the top picks and the inputs");
            check(std::fabs(dockMotion.value("sy")) < .5 && dockMotion.value("bar") < .01,
                  "At rest the page is down and the bar is a pill");
            const Scene restScene = dock.scene();
            const Node *restClock = textNode(restScene, "17:05");
            check(restClock && restClock->rect.x > 1600,
                  "The pill holds the clock at the right, not where the whole bar has it");
            for (int i = 0; i < 4; ++i)
                dock.key(Key::Right);
            check(dock.snapshot()["focusCard"].string() == "tool:search", "Search is the fifth tile");
            dock.key(Key::Ok);
            check(dock.screenName() == "search", "OK on the Search tile opens Search");
            dock.key(Key::Back);
            check(dock.screenName() == "home" && dock.snapshot()["focusCard"].string() == "tool:search",
                  "Back returns to the tile it came from");
            dock.key(Key::Right);
            dock.key(Key::Ok);
            check(dock.screenName() == "quick", "OK on the Settings tile opens Quick settings");
            dock.key(Key::Back);
            dockMs = run(dock, dockMs + 16, 300);
            dock.key(Key::Down);
            dockMs = run(dock, dockMs + 16, 900);
            check(dock.snapshot()["row"].number() == 1 &&
                      std::fabs(dockMotion.value("sy") + kit::look::dockRise) < .5,
                  "One row down the page has risen by the dock's rise, so the dock is the top row");
            dock.key(Key::Down);
            dockMs = run(dock, dockMs + 16, 900);
            check(dock.snapshot()["row"].number() == 2 &&
                      std::fabs(dockMotion.value("sy") + kit::look::dockRise + kit::look::dockPitch) < .5,
                  "Each row after that moves the page by one pitch");
            dock.key(Key::Up);
            dock.key(Key::Up);
            dock.key(Key::Up);
            dockMs = run(dock, dockMs + 16, 900);
            const Scene barScene = dock.scene();
            const Node *barClock = textNode(barScene, "17:05");
            check(dock.snapshot()["navigation"].boolean() && dockMotion.value("bar") > .99 &&
                      std::fabs(dockMotion.value("sy")) < .5 && barClock && barClock->rect.x == 1556,
                  "Up from the dock brings the whole bar in over the pill");
            dock.key(Key::Down);
            dockMs = run(dock, dockMs + 16, 900);
            check(!dock.snapshot()["navigation"].boolean() && dockMotion.value("bar") < .01,
                  "Down from the bar puts it back to a pill");
            dock.click(900, 80);
            dockMs = run(dock, dockMs + 16, 900);
            check(dock.snapshot()["navigation"].boolean() && dockMotion.value("bar") > .99,
                  "A click in the bar's band, where the tabs are hidden, brings the bar in");
            dock.key(Key::Down);
            dockMs = run(dock, dockMs + 16, 600);
            dock.longPress();
            check(dock.snapshot()["appMenu"].boolean() && dock.snapshot()["rows"].number() == 4,
                  "Holding OK on a tile of the dock opens its menu, and the rows stay as they are");
            dock.key(Key::Ok); // Move
            check(dock.snapshot()["editing"].boolean() && dock.snapshot()["rows"].number() == 4 &&
                      dock.snapshot()["rowCards"].number() == 9 && dock.snapshot()["focusCard"].string() == "a1",
                  "Move carries the app along Home's apps as one row, without Search and Settings");
            dockMs = run(dock, dockMs + 16, 900);
            check(std::fabs(dockMotion.value("sy") + kit::look::dockEditLift) < .5,
                  "The row is lifted clear of the hint keys while it is edited");
            dock.key(Key::Back);
            check(!dock.snapshot()["editing"].boolean() && dock.snapshot()["rows"].number() == 4 &&
                      dock.snapshot()["rowCards"].number() == 6,
                  "Finishing the edit puts the dock back");
            // The Apps page's rows on Home are edited as they are there: its own hidden list, its kinds'
            // order, and never the rows round them.
            dock.key(Key::Down);
            dock.key(Key::Right);
            const char *kindsCatalogue =
                R"({"ok":true,"apps":[{"id":"a1","title":"A1","kind":"video"},{"id":"a2","title":"A2","kind":"tools"},{"id":"a3","title":"A3","kind":"video"},{"id":"a4","title":"A4","kind":"games"}],"kinds":[{"key":"video","label":"Movies & TV"},{"key":"music","label":"Music"},{"key":"games","label":"Games"},{"key":"tools","label":"Tools"}],"devices":[{"id":"hdmi1","name":"Console","port":1}],"channels":[],"order":{"app":["a1","a2","a3","a4"],"dev":["hdmi1"],"ch":[]},"layout":{"rows":["app","dev"],"hidden":{"app":[],"appsTab":[]},"showLgHome":false},"sources":{"channels":0}})";
            dock.key(Key::Up);
            reply(dock, "catalogue", kindsCatalogue);
            dockMs = run(dock, dockMs + 16, 300);
            check(dock.snapshot()["rows"].number() == 6 && dock.snapshot()["row"].number() == 0,
                  "The dock, a row for each of three kinds, the picks and the inputs");
            dock.key(Key::Down);
            dock.key(Key::Right);
            check(dock.snapshot()["row"].number() == 1 && dock.snapshot()["focusCard"].string() == "a3",
                  "The first kind's second app has the focus");
            reply(dock, "catalogue", kindsCatalogue);
            check(dock.snapshot()["row"].number() == 1 && dock.snapshot()["focusCard"].string() == "a3",
                  "A refresh leaves it there, not on the same app in the dock");
            dock.longPress();
            check(dock.snapshot()["arranging"].boolean(), "Holding OK on it lifts its kind");
            dock.key(Key::Up);
            dock.key(Key::Right);
            dock.key(Key::Ok); // Move kind
            dock.key(Key::Up);
            check(dock.snapshot()["row"].number() == 1, "The first kind does not move past the dock");
            for (int i = 0; i < 5; ++i)
                dock.key(Key::Down);
            check(dock.snapshot()["row"].number() == 3, "nor the last past the picks");
            dock.key(Key::Ok);
            dock.key(Key::Back);
            Json saved;
            for (const auto &request : dockTransport.requests)
                if (request.body["kinds"].isArray())
                    saved = request.body["kinds"];
            check(saved.dump() == R"(["games","music","tools","video"])",
                  "The kinds are saved in their new order, one with no apps keeping its place");
            check(!dock.snapshot()["arranging"].boolean() && dock.snapshot()["row"].number() == 3 &&
                      dock.snapshot()["focusCard"].string() == "a3",
                  "and the focus stays on the app");
            // A theme changed under an open Apps tab that the new one does not have opens Home.
            kit::useTheme("n-google-tv");
            dockMs = run(dock, dockMs + 16, 300);
            dock.key(Key::Back);
            dock.key(Key::Back);
            dock.key(Key::Right);
            dock.key(Key::Ok);
            dockMs = run(dock, dockMs + 16, 900);
            check(dock.snapshot()["tab"].string() == "apps", "Google TV has its Apps tab");
            kit::useTheme("n-apple-tv");
            dockMs = run(dock, dockMs + 16, 1500);
            check(dock.snapshot()["tab"].string() == "home" && dock.snapshot()["rows"].number() == 6 &&
                      dock.snapshot()["focusCard"].string() == "a4",
                  "The dock's theme opens Home in its place");
            // A click on another row while an app is moved: the order saved is the apps', not that row's.
            dock.longPress();
            dock.key(Key::Ok); // Move
            check(dock.snapshot()["editing"].boolean(), "An app of the dock is being moved");
            dockMs = run(dock, dockMs + 16, 900);
            dock.click(200, 900);
            check(!dock.snapshot()["editing"].boolean() && dock.snapshot()["row"].number() == 0 &&
                      dock.screenName() == "home",
                  "A click on another row puts it down and opens nothing");
            kit::useTheme("n-google-tv");
        }
        // A page Settings opened hands Back to Settings, and Settings hands it to Home, not to that page.
        for (const char *page : {"tvtheme", "setup:handoff"}) {
            FakeTransport settingsTransport;
            Application settings(settingsTransport);
            settings.update(0);
            reply(settings, "catalogue", catalogue);
            uint32_t settingsMs = run(settings, 16, 1000);
            settings.open("dashboard:settings");
            settings.open(page);
            settings.open("dashboard:settings"); // what Back does there
            for (int i = 0; i < 3 && settings.screenName() != "home"; ++i) {
                settings.key(Key::Back);
                settingsMs = run(settings, settingsMs + 16, 400);
            }
            check(settings.screenName() == "home", "Back leaves Settings for Home after a page it opened");
        }
        // A feed that arrives again leaves the focus on its title, though the spotlight takes the first six
        // out of the row each time.
        {
            std::string titles;
            for (int i = 1; i <= 10; ++i)
                titles += (i > 1 ? "," : "") + std::string(R"({"id":)") + std::to_string(i) + R"(,"type":"movie","title":"T)" +
                          std::to_string(i) + R"("})";
            const std::string longFeed =
                R"({"ok":true,"enabled":true,"titlesEnabled":true,"rows":[{"key":"trending","items":[)" + titles + "]}]}";
            FakeTransport feedTransport;
            Application picks(feedTransport);
            picks.update(0);
            reply(picks, "catalogue", catalogue);
            reply(picks, "discover", longFeed);
            uint32_t picksMs = run(picks, 16, 1500);
            for (int i = 0; i < 4 && picks.snapshot()["focusCard"].string() != "7"; ++i)
                picks.key(Key::Down);
            picks.key(Key::Right);
            check(picks.snapshot()["focusCard"].string() == "8", "The row starts after the spotlight's six");
            reply(picks, "discover", longFeed);
            run(picks, picksMs + 16, 300);
            check(picks.snapshot()["focusCard"].string() == "8", "The same feed again keeps the focused title");
        }
        // A floating theme: the tabs in a capsule at the foot, reached by Down from the last row, the round
        // buttons at the top right, reached by Up from the first; and an app that grows from its tile.
        {
            kit::useTheme("n-calm");
            const char *calmCatalogue =
                R"({"ok":true,"apps":[{"id":"a1","title":"A1"},{"id":"a2","title":"A2"}],"devices":[{"id":"hdmi1","name":"Console","port":1}],"channels":[],"order":{"app":["a1","a2"],"dev":["hdmi1"]},"layout":{"rows":["app"],"hidden":{},"showInputs":true},"profiles":[{"id":"main","name":"Main","active":true}]})";
            FakeTransport calmTransport;
            Application calm(calmTransport);
            calm.update(0);
            calm.wallClock(17, 5, 0, 25, 9);
            reply(calm, "catalogue", calmCatalogue);
            uint32_t calmMs = run(calm, 16, 1500);
            check(calm.snapshot()["focusCard"].string() == "a1", "Calm opens on the first app");
            calm.key(Key::Down);
            check(calm.snapshot()["navigation"].boolean() && calm.snapshot()["nav"].number() == 0,
                  "Down from the last row reaches the tabs at the foot, on the page's own");
            calmMs = run(calm, calmMs + 16, 600);
            const Scene footScene = calm.scene();
            bool foot = false;
            for (const Hit &hit : footScene.hits)
                foot = foot || (hit.id == "nav:tab:0" && hit.rect.y >= kit::layout::capsuleTop &&
                                hit.rect.y + hit.rect.h <= kit::layout::capsuleTop + kit::layout::capsuleH);
            check(foot, "The tabs stand in the capsule");
            calm.key(Key::Up);
            check(!calm.snapshot()["navigation"].boolean() && calm.snapshot()["focusCard"].string() == "a1",
                  "Up from the tabs returns to the apps");
            // Keys faster than a page changes: the pill ends where the page does.
            for (Key quick : {Key::Down, Key::Right, Key::Ok, Key::Down})
                calm.key(quick);
            calmMs = run(calm, calmMs + 16, 900);
            check(calm.snapshot()["navigation"].boolean() && calm.snapshot()["tab"].string() == "apps" &&
                      calm.snapshot()["nav"].number() == 1,
                  "A page on its way takes the pill of the tabs with it");
            calm.key(Key::Left);
            calmMs = run(calm, calmMs + 16, 1200);
            calm.key(Key::Right);
            calm.key(Key::Ok);
            calm.key(Key::Down);
            calm.key(Key::Left);
            calmMs = run(calm, calmMs + 16, 1200);
            check(calm.snapshot()["navigation"].boolean() && calm.snapshot()["tab"].string() == "home" &&
                      calm.snapshot()["nav"].number() == 0,
                  "Left again while the page changes brings the first one back");
            calm.key(Key::Up);
            calm.key(Key::Up);
            check(calm.snapshot()["navigation"].boolean() && calm.snapshot()["nav"].number() == 4,
                  "Up from the first row reaches the gear");
            calm.key(Key::Down);
            check(!calm.snapshot()["navigation"].boolean() && calm.snapshot()["row"].number() == 0,
                  "Down from the buttons returns to the apps");
            calm.key(Key::Ok);
            check(calm.snapshot()["opening"].boolean() && calmTransport.count("open") == 1,
                  "OK on an app grows its card at once and asks for the launch");
            calm.key(Key::Right);
            calm.key(Key::Ok);
            check(calm.snapshot()["focusCard"].string() == "a1" && calmTransport.count("open") == 1,
                  "Keys wait while an app is on its way");
            calmMs = run(calm, calmMs + 16, 600);
            calm.key(Key::Back);
            check(!calm.snapshot()["opening"].boolean() && calm.screenName() == "home",
                  "Back puts the card back into its tile");
            reply(calm, "open", R"({"ok":true})");
            calmMs = run(calm, calmMs + 16, 3000);
            calm.key(Key::Ok);
            reply(calm, "open", R"({"ok":false,"error":"Not now"})");
            check(!calm.snapshot()["opening"].boolean(), "A launch that failed gives Home back");
            calm.key(Key::Ok);
            reply(calm, "open", R"({"ok":true})");
            calmMs = run(calm, calmMs + 16, 1000);
            check(calm.snapshot()["opening"].boolean(), "The card stays until the app covers Home");
            calmMs = run(calm, calmMs + 16, 3000);
            check(!calm.snapshot()["opening"].boolean(), "An app that never came gives Home back");
            kit::useTheme("n-google-tv");
        }
        FakeTransport idleTransport;
        Application idle(idleTransport);
        idle.update(1000);
        idle.update(1200);
        check(!idle.update(1300) || idle.ambientOnly(),
              "Idle UI asks for no frames but the atmosphere's ambient ones");
        FakeTransport stillTransport;
        Application still(stillTransport);
        still.update(1000);
        reply(still, "catalogue", "{\"ok\":true,\"layout\":{\"motion\":\"off\"}}");
        for (uint32_t at = 1016; at < 3000; at += 16)
            still.update(at);
        check(!still.update(3016), "Idle UI with motion off does not request a continuous redraw");

        {
            // Fork: a live wallpaper replaces the aurora, motes and drift, so an idle Home over it asks for no
            // frames at all; without one the atmosphere keeps its half-rate ambient frames. Top picks cycle in
            // the hero, whose progress is ambient too.
            auto settled = [&](bool live, bool picks) {
                FakeTransport transport;
                Application app(transport);
                app.update(0);
                std::string catalogue = fullCatalogue;
                const std::string extra = live ? R"("liveWallpaper":"black-hole.mp4","motion":"full",)" : R"("motion":"full",)";
                catalogue.replace(catalogue.find("\"layout\":{") + 10, 0, extra);
                if (live)
                    catalogue.replace(catalogue.rfind('}'), 0, R"(,"videos":[{"id":"black-hole.mp4","title":"black hole","credit":""}])");
                reply(app, "catalogue", catalogue);
                reply(app, "discover", picks ? fullFeed : R"({"ok":true,"rails":[]})");
                app.scene();
                uint32_t at = run(app, 16, 9000);
                bool anyFrame = false, onlyAmbient = true;
                for (int i = 1; i <= 5; ++i) {
                    const bool frame = app.update(at + 16u * static_cast<uint32_t>(i));
                    anyFrame = anyFrame || frame;
                    onlyAmbient = onlyAmbient && (!frame || app.ambientOnly());
                }
                return std::make_pair(anyFrame, onlyAmbient);
            };
            const auto overVideo = settled(true, false);
            check(!overVideo.first, "An idle Home over a live wallpaper asks for no frames");
            check(settled(true, true).second, "Top picks cycling over a live wallpaper ask only for ambient frames");
            const auto overWall = settled(false, true);
            check(overWall.first && overWall.second, "Without a live wallpaper the atmosphere keeps only ambient frames");
        }
        // ---- Fork: the live wallpaper screen saver (saver_screen.cpp) ---------------------------
        {
            // With a saver time set, an idle screen is left to the saver: no dimming first.
            FakeTransport dimTransport;
            Application undimmed(dimTransport);
            undimmed.update(0);
            reply(undimmed, "catalogue", fullCatalogue);
            reply(undimmed, "discover", fullFeed);
            uint32_t clock = run(undimmed, 16, 5600);
            reply(undimmed, "beat", R"({"ok":true,"build":"one","layoutVersion":"1","saverOn":true})");
            clock = run(undimmed, clock, 40000);
            check(undimmed.animation().value("dim") < .01, "With the screen saver on, an idle Home does not dim");
        }
        {
            FakeTransport transport;
            Application app(transport);
            app.update(0);
            reply(app, "catalogue", fullCatalogue);
            reply(app, "discover", fullFeed);
            uint32_t at = run(app, 16, 5600);
            check(app.screenName() == "home", "Home shows before any screen saver");
            reply(app, "beat", R"({"ok":true,"build":"one","layoutVersion":"1","saver":true})");
            at = run(app, at, 300);
            check(app.screenName() == "saver", "The beat's word opens the screen saver");
            bool saverVideo = false;
            for (const auto &request : transport.requests)
                saverVideo = saverVideo || (request.operation == Operation::HomeVideo &&
                                            request.body["play"].boolean() && request.body["saver"].boolean() &&
                                            !request.body["sound"].boolean());
            check(saverVideo, "The screen saver asks for its own video");
            Scene saver = app.scene();
            check(saver.background.a == 0 && hasHit(saver, "saver:close"),
                  "The screen saver leaves the window see-through for the video and closes on a click");
            at = run(app, at, 200000);
            check(app.screenName() == "saver" && app.animation().value("dim") < .01,
                  "The screen saver never dims, however long it shows");
            app.key(Key::Down);
            bool told = false;
            for (const auto &request : transport.requests)
                told = told || (request.channel == "saver" && request.operation == Operation::HomeSaver);
            check(transport.count("saver") == 1 && told, "The first key closes the screen saver and tells the server");
            at = run(app, at, 600);
            check(app.screenName() == "home", "Closing the screen saver goes back to Home");
            reply(app, "beat", R"({"ok":true,"build":"one","layoutVersion":"1","saver":true})");
            at = run(app, at, 300);
            app.active(false);
            check(app.screenName() == "home", "The screen saver ends when the app leaves the front");
        }
        // ---- Fork: the photo screen saver (photo_saver_screen.cpp) ------------------------------
        {
            const char *const photos =
                R"({"ok":true,"apps":[{"id":"a1","title":"A1"}],"saver":{"source":"aurelle","minutes":5,"seconds":10},"wallpapers":{"galleryRevision":"r1","gallery":[{"id":"a0000000b","name":"12 May 2026","orientation":"portrait"},{"id":"a0000000c","name":"IMG_2044","orientation":"landscape"},{"id":"g01","name":"Lake","orientation":"landscape"}]}})";
            const std::string tall = "wallpaper:a0000000b-fit@r1", wide = "wallpaper:a0000000c@r1", lake = "wallpaper:g01@r1";
            const auto shown = [](const Application &app) { return app.snapshot()["shown"].string(); };
            FakeTransport transport;
            Application app(transport);
            FakePictures pictures;
            app.attach(pictureGlyphs, pictures);
            app.update(0);
            reply(app, "catalogue", photos);
            reply(app, "discover", fullFeed);
            uint32_t at = run(app, 16, 5600);
            reply(app, "beat", R"({"ok":true,"build":"one","layoutVersion":"1","saver":true,"saverSource":"aurelle"})");
            at = run(app, at, 500);
            check(app.screenName() == "saver:photos" && app.snapshot()["photos"].number() == 2,
                  "The beat's word opens the photo saver with the photos from Aurelle alone");
            check(shown(app).empty() && hasHit(app.scene(), "saver:close"), "Nothing shows before a photo is there");
            pictures.ready[tall] = 5;
            pictures.ready[wide] = 6;
            pictures.ready[lake] = 7;
            at = run(app, at, 3000);
            const std::string first = shown(app);
            check(first == tall || first == wide, "A portrait stands on its own canvas, a landscape fills the screen");
            check(app.scene().background.a == 1, "The photos stand on black, not on the video");
            bool video = false;
            for (const auto &request : transport.requests)
                video = video || (request.operation == Operation::HomeVideo && request.body["saver"].boolean());
            check(!video, "The photo saver asks for no video");
            at = run(app, at, 12000);
            const std::string second = shown(app);
            check(second != first && (second == tall || second == wide), "After its seconds the next photo takes its place");
            at = run(app, at, 200000);
            check(app.screenName() == "saver:photos" && app.animation().value("dim") < .01,
                  "The photo saver never dims, however long it shows");
            app.key(Key::Down);
            app.key(Key::Down);
            check(transport.count("saver") == 1, "The first key closes the photo saver and tells the server once");
            at = run(app, at, 600);
            check(app.screenName() == "home", "Closing it goes back to Home");
            // A photo the server does not give is passed over.
            pictures.ready.erase(tall);
            reply(app, "beat", R"({"ok":true,"build":"one","layoutVersion":"1","saver":true,"saverSource":"aurelle"})");
            at = run(app, at, 40000);
            check(shown(app) == wide, "A photo that never arrives is passed over");
            pictures.ready[tall] = 5;
            bool back = false;
            for (int i = 0; i < 100 && !back; ++i) {
                at = run(app, at, 1000);
                back = shown(app) == tall;
            }
            check(back, "A photo that did not arrive is asked for again later");
            // The gallery changes while the saver shows.
            at = run(app, at, 3000);
            reply(app, "catalogue",
                  R"({"ok":true,"apps":[{"id":"a1","title":"A1"}],"saver":{"source":"aurelle","minutes":5,"seconds":10},"wallpapers":{"galleryRevision":"r2","gallery":[{"id":"a0000000c","name":"IMG_2044","orientation":"landscape"}]}})");
            pictures.ready.clear();
            pictures.ready["wallpaper:a0000000c@r2"] = 8;
            at = run(app, at, 30000);
            check(shown(app) == "wallpaper:a0000000c@r2" && app.snapshot()["photos"].number() == 1,
                  "A photo taken off the TV gives way to those that are left");
            const double turned = app.snapshot()["turn"].number();
            at = run(app, at, 30000);
            check(app.snapshot()["turn"].number() >= turned + 2 && shown(app) == "wallpaper:a0000000c@r2",
                  "One photo alone follows itself, so the picture never stands still");
            reply(app, "catalogue",
                  R"({"ok":true,"apps":[{"id":"a1","title":"A1"}],"saver":{"source":"aurelle","minutes":5,"seconds":10},"wallpapers":{"galleryRevision":"r3","gallery":[]}})");
            at = run(app, at, 5000);
            check(app.screenName() == "saver:photos" && shown(app).empty(), "With the last photo gone only the time stays");
            reply(app, "catalogue", photos);
            pictures.ready[wide] = 6;
            pictures.ready[tall] = 5;
            at = run(app, at, 3000);
            check(shown(app) == wide || shown(app) == tall, "Photos sent while only the time shows come onto the screen");
            app.active(false);
            check(app.screenName() == "home", "The photo saver ends when the app leaves the front");
            check(wallpaperSoft("wallpaper:a0000000b-fit@r1") == "wallpaper:a0000000b-blur@r1" &&
                      wallpaperSoft("wallpaper:g07@r1") == "wallpaper:g07-blur@r1" &&
                      wallpaperSoft("wallpaper:afternoon@r1").empty() && wallpaperSoft("wallpaper:night@r1").empty(),
                  "A sent picture has a softened copy as the gallery's have, a time of day has none");
            {
                // One broken photo among many: the others need a moment to load and must not go with it.
                std::string many = R"({"ok":true,"apps":[{"id":"a1","title":"A1"}],"saver":{"source":"aurelle","minutes":5,"seconds":5},"wallpapers":{"galleryRevision":"r1","gallery":[)";
                for (int i = 0; i < 8; ++i)
                    many += std::string(i ? "," : "") + R"({"id":"a000000)" + std::to_string(10 + i) + R"(","orientation":"landscape"})";
                FakeTransport manyTransport;
                Application saver(manyTransport);
                FakePictures slow;
                saver.attach(pictureGlyphs, slow);
                saver.update(0);
                reply(saver, "catalogue", many + "]}}");
                reply(saver, "discover", fullFeed);
                uint32_t clock = run(saver, 16, 5600);
                reply(saver, "beat", R"({"ok":true,"build":"one","layoutVersion":"1","saver":true,"saverSource":"aurelle"})");
                std::set<std::string> seen;
                size_t fewest = 8;
                for (int i = 0; i < 250; ++i) {
                    clock = run(saver, clock, 400);
                    // Each one is there 400 ms after it was first asked for; a0000013 never is.
                    for (int n = 0; n < 8; ++n) {
                        const std::string asset = "wallpaper:a000000" + std::to_string(10 + n) + "@r1";
                        const bool wanted = std::any_of(slow.asked.begin(), slow.asked.end(), [&](const std::string &request) {
                            return request.compare(0, asset.size() + 1, asset + "@") == 0;
                        });
                        if (n != 3 && wanted)
                            slow.ready[asset] = 20 + n;
                    }
                    seen.insert(shown(saver));
                    fewest = std::min(fewest, static_cast<size_t>(saver.snapshot()["photos"].number()));
                }
                seen.erase("");
                check(seen.size() == 7 && fewest == 7, "One broken photo is passed over alone");
            }
            // Without a picture and without live wallpapers the time shows on black.
            FakeTransport clockTransport;
            Application clock(clockTransport);
            clock.update(0);
            clock.wallClock(17, 5, 0, 25, 9);
            reply(clock, "catalogue", fullCatalogue);
            reply(clock, "discover", fullFeed);
            at = run(clock, 16, 5600);
            reply(clock, "beat", R"({"ok":true,"build":"one","layoutVersion":"1","saver":true,"saverSource":"clock"})");
            run(clock, at, 500);
            check(clock.screenName() == "saver:photos" && textNode(clock.scene(), "17:05") && clock.scene().background.a == 1,
                  "With nothing to show the saver is the time on black");
        }
        std::printf("%d native controller checks passed\n", checks);
        return 0;
    } catch (const std::exception &error) {
        std::fprintf(stderr, "FAIL: %s\n", error.what());
        return 1;
    }
}
