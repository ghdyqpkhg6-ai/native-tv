// The Quick settings drawer: a panel that springs in from the right over the page it was opened
// from, with the TV's volume, picture mode, light, sound output, input and sleep timer, the
// screensaver and Screen off, the recent apps, the profile and Home's own switches.
//
// Opening it shows each row's last known value at once (kept in the application between openings)
// or a spinner where there is none yet, and reads the TV behind it. Every change goes through the
// optimistic-update layer (optimistic.hpp): the value is on screen the moment the key is pressed,
// the writes leave at a limited pace and carry the newest value, and a refusal puts the value back
// and says so. Volume and light are absolute targets (/api/control "volume" and "backlight"), so a
// held key from 5 to 95 shows 5, 6, 7 ... 95 and nothing a late reply or a re-read brings can move
// it backwards.
#include "domain/models.hpp"
#include "domain/say.hpp"
#include "ui/application.hpp"
#include "ui/home_layout.hpp"
#include "ui/kit/overlay.hpp"
#include "ui/kit/tuning.hpp"
#include "ui/optimistic.hpp"
#include "ui/overlay_routes.hpp"
#include "ui/profile_names.hpp"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <iterator>

namespace nativetv {
namespace {
namespace layout = kit::layout;
using kit::easing;
using say::msg;

constexpr float kPanelW = 760, kPanelX = kit::canvas::width - kPanelW, kPad = 48,
                kRowW = kPanelW - 2 * kPad, kViewTop = 140, kViewBottom = kit::canvas::height - 96,
                kRowPitch = 92;
constexpr int kLightStep = 5;
constexpr double kRetryMs = 3000;
// The panel's own spring: quicker than a page's, still without overshoot.
constexpr kit::SpringTuning kSlide = {420, 1};
constexpr const char *kStats = "quick:stats", *kNow = "quick:now", *kSaved = "quick:saved";
constexpr const char *kStatsMemory = "quick.stats", *kNowMemory = "quick.now", *kSavedMemory = "quick.saved";
// A saved picture is written setting by setting, after its mode has settled.
constexpr double kSavedMs = 20000;

// In a theme with look::grouped the panel is a card that floats clear of the screen's edges.
constexpr float kCardW = 640, kCardMargin = 40, kCardTravel = 72;
constexpr Rect kCard = {kit::canvas::width - kCardMargin - kCardW, kCardMargin, kCardW,
                        kit::canvas::height - 2 * kCardMargin};
constexpr float kCardViewTop = 150, kCardFoot = 68; // the first row's edge, and the room under the last for the hint
// The most of the list the card shows.
constexpr float kCardView = kCard.y + kCard.h - kCardFoot - kCardViewTop;

// Keep: the names offered for the picture of now, opened from Picture.
enum class Level { Main, Picture, Sound, Input, Sleep, Layout, Rows, Keep };
const char *levelName(Level level) {
    switch (level) {
    case Level::Rows:
        return "rows";
    case Level::Keep:
        return "keep";
    case Level::Picture:
        return "picture";
    case Level::Sound:
        return "sound";
    case Level::Input:
        return "input";
    case Level::Sleep:
        return "sleep";
    case Level::Layout:
        return "layout";
    default:
        return "quick";
    }
}
// The row of the main list that opens a level.
const char *rowOpening(Level level) {
    switch (level) {
    case Level::Picture:
        return "picture";
    case Level::Sound:
        return "sound";
    case Level::Input:
        return "input";
    case Level::Sleep:
        return "sleep";
    default:
        return "layout";
    }
}
struct LayoutSwitch {
    const char *key, *icon;
};
const LayoutSwitch kSwitches[] = {{"clockFormat", "clock"}, {"appNames", "apps"},
                                  {"showLive", "tv"},       {"showInputs", "hdmi"},
                                  {"showLgHome", "home"},   {"picture", "display"}};
const char *kSleep[] = {"off", "10", "30", "60", "90", "120"};
// The names a picture can be saved under without typing; others are given on the dashboard.
std::vector<std::string> pictureNames() {
    return {msg("tv.quick.day", "Day"),   msg("tv.quick.evening", "Evening"), msg("tv.quick.night", "Night"),
            msg("tv.quick.film", "Film"), msg("tv.quick.sport", "Sport"),     msg("tv.quick.gaming", "Gaming")};
}
// Fork: Home settings rows that step through a list of values (Left and Right, or OK for the next
// one), saved in the Home layout like the switches.
struct LayoutChoice {
    const char *key, *icon, *fallback;
    std::vector<const char *> values;
};
const LayoutChoice kChoices[] = {
    {"motion", "speed", "subtle", {"off", "subtle", "full"}},
    // Fork: which set of app icons Home shows (service/app_icons.hpp).
    {"iconStyle", "apps", "colour", {"colour", "ios", "white", "tinted"}},
    {"wallpaperMode", "display", "auto", {"auto", "fit", "fill", "blur"}},
    {"wallpaperRotate", "timer", "off", {"off", "5", "15", "30", "60", "daylight"}},
    // Fork: the live wallpaper's playing speed.
    {"liveSpeed", "speed", "normal", {"normal", "slow", "slower"}},
    // Fork: how loud the song over the live wallpaper plays.
    {"liveMusicVolume", "speaker", "low", {"quiet", "low", "medium", "high"}}};
// Fork: Home's rows as Home settings > Home rows lists them; v0.118.0's order is the default.
const char *const kFeedRows[] = {"apps", "trending", "movies", "series", "netflix", "youtube", "subs"};
std::string feedRowTitle(const std::string &key) {
    if (key == "apps")
        return msg("tv.quick.rowApps", "Your apps");
    if (key == "trending")
        return msg("tv.quick.rowTop", "Top picks for you");
    if (key == "movies")
        return msg("tv.quick.rowFilms", "Trending films");
    if (key == "series")
        return msg("tv.quick.rowSeries", "Trending series");
    if (key == "netflix")
        return msg("tv.quick.rowNetflix", "Available on Netflix");
    if (key == "youtube")
        return msg("tv.quick.rowYoutube", "Trending on YouTube");
    return msg("tv.quick.rowSubs", "Latest from your subscriptions");
}
std::string feedRowIcon(const std::string &key) {
    return key == "apps" ? "apps" : key == "youtube" || key == "subs" ? "play" : "movie";
}
const LayoutChoice *layoutChoice(const std::string &key) {
    for (const LayoutChoice &choice : kChoices)
        if (key == choice.key)
            return &choice;
    return nullptr;
}
std::string choiceLabel(const std::string &key, const std::string &value) {
    if (key == "liveMusicVolume")
        return value == "quiet"    ? msg("tv.quick.quiet", "Quiet")
               : value == "medium" ? msg("tv.quick.medium", "Medium")
               : value == "high"   ? msg("tv.quick.high", "High")
                                   : msg("tv.quick.low", "Low");
    if (key == "liveSpeed")
        return value == "slow"     ? msg("tv.quick.liveSlow", "Slow")
               : value == "slower" ? msg("tv.quick.liveSlower", "Slower")
                                   : msg("tv.quick.normal", "Normal");
    if (key == "motion")
        return value == "off"    ? msg("tv.quick.motionOff", "Off")
               : value == "full" ? msg("tv.quick.motionFull", "Full")
                                 : msg("tv.quick.motionSubtle", "Subtle");
    if (key == "iconStyle")
        return value == "white"    ? msg("tv.quick.iconsWhite", "White")
               : value == "tinted" ? msg("tv.quick.iconsTinted", "Own colour on grey")
               : value == "ios"    ? msg("tv.quick.iconsIos", "iOS look")
                                   : msg("tv.quick.iconsColour", "Colourful");
    if (key == "wallpaperMode")
        return value == "fit"    ? msg("tv.quick.wallFit", "Fit")
               : value == "fill" ? msg("tv.quick.wallFill", "Fill")
               : value == "blur" ? msg("tv.quick.wallBlur", "Blur background")
                                 : msg("tv.quick.wallAuto", "Automatic");
    if (key == "wallpaperRotate")
        return value == "off"        ? msg("tv.quick.off", "Off")
               : value == "daylight" ? msg("tv.quick.daylight", "With the time of day")
                                     : msg("tv.quick.minutes", "{n} min", fields({{"n", Json::text(value)}}));
    return value;
}

double clamp(double value, double low, double high) {
    return std::max(low, std::min(high, value));
}
Write controlWrite(const char *action) {
    Write write;
    write.operation = Operation::Control;
    const std::string name = action;
    write.body = [name](const Json &target) {
        Json body = Json::object();
        body.set("action", Json::text(name));
        body.set("value", target);
        return body;
    };
    write.readChannel = kStats;
    write.readOperation = Operation::Metrics;
    return write;
}
Write layoutWrite(const std::string &key) {
    Write write;
    write.operation = Operation::SetHomeLayout;
    write.body = [key](const Json &target) {
        Json body = Json::object();
        body.set(key, key == "clockFormat" ? Json::text(target.boolean() ? "24h" : "12h") : target);
        return body;
    };
    write.readChannel = "catalogue";
    write.readOperation = Operation::HomeCatalogue;
    return write;
}
// Rows whose value is read from the TV: they wait for the first read.
bool readsStats(const std::string &id) {
    return id == "volume" || id == "light" || id == "picture" || id == "sound" || id == "input" ||
           id == "sleep";
}

class QuickScreen final : public ScreenView {
    struct Row {
        // Heading: a fork, a group's name in a long list; focus passes over it.
        enum class Kind { Plain, Slider, Choice, Switch, Heading } kind = Kind::Plain;
        std::string id, icon, title, raw, trail;
        bool go = false, dim = false, on = false;
    };

  public:
    explicit QuickScreen(Level level = Level::Main) : level_(level) {}

    std::string name() const override {
        return level_ == Level::Main ? "quick" : std::string("quick:") + levelName(level_);
    }
    bool hasBar() const override {
        return false;
    }
    bool paintsWall() const override {
        return true;
    }

    void enter(ScreenHost &host) override {
        host.motion().set("quick:x", kPanelW);
        host.motion().spring("quick:x", 0, kit::springParams(kSlide));
        // What was read last time shows at once; the read behind it brings today's values.
        auto &memory = host.memory();
        if (memory.count(kStatsMemory) && memory[kStatsMemory].isObject()) {
            stats_ = memory[kStatsMemory];
            loaded_ = true;
        }
        if (memory.count(kNowMemory) && memory[kNowMemory].isObject())
            nowPort_ = memory[kNowMemory]["port"].string();
        if (memory.count(kSavedMemory))
            saved_ = memory[kSavedMemory];
        statsGeneration_ = host.services().read(kStats, Operation::Metrics);
        nowGeneration_ = host.services().read(kNow, Operation::HomeNow);
        syncShown(host);
        rebuild(host, true);
        focusMoved(host, true);
        playEntrance(host);
    }
    void leave(ScreenHost &host) override {
        // Writes in flight are the layer's and finish without this page.
        for (const char *channel : {kStats, kNow, kSaved})
            host.services().cancel(channel);
        host.motion().erasePrefix("quick:");
    }
    bool update(ScreenHost &host) override {
        double now = host.nowMs();
        if (closing_ && !closed_ && !host.motion().moving("quick:x")) {
            closed_ = true;
            host.open(destination_);
            return false;
        }
        if (retryAt_ > 0 && now >= retryAt_) {
            retryAt_ = 0;
            statsGeneration_ = host.services().read(kStats, Operation::Metrics);
        }
        if (needsRebuild_) {
            needsRebuild_ = false;
            rebuild(host, false);
        }
        syncShown(host);
        // The switches follow what is shown, so a refusal that takes one back moves it back.
        if (level_ == Level::Layout)
            for (size_t i = 0; i < rows_.size(); ++i)
                if (rows_[i].kind == Row::Kind::Switch)
                    host.motion().tween("quick:t:" + std::to_string(i), layoutFlag(host, rows_[i].id) ? 1 : 0,
                                    kit::motion::ms::fast, easing(kit::motion::ease::out));
        // The spinner turns while anything is being read.
        return !loaded_ || retryAt_ > 0;
    }

    // ---- Keys --------------------------------------------------------------------------------

    bool key(ScreenHost &host, Key key) override {
        if (closing_)
            return true;
        switch (key) {
        case Key::Up:
        case Key::Down:
        case Key::PageUp:
        case Key::PageDown: {
            int delta = (key == Key::Up || key == Key::PageUp ? -1 : 1) *
                        (key == Key::PageUp || key == Key::PageDown ? 6 : 1);
            size_t last = rows_.empty() ? 0 : rows_.size() - 1;
            size_t next = static_cast<size_t>(clamp(static_cast<double>(focus_) + delta, 0, static_cast<double>(last)));
            // Fork: a group's heading is passed over; at the list's end the focus stays.
            const int step = delta < 0 ? -1 : 1;
            while (next < rows_.size() && rows_[next].kind == Row::Kind::Heading) {
                if ((step < 0 && next == 0) || (step > 0 && next == last)) {
                    next = focus_;
                    break;
                }
                next = static_cast<size_t>(static_cast<long>(next) + step);
            }
            if (next != focus_) {
                focus_ = next;
                focusMoved(host, false);
            }
            return true;
        }
        case Key::Left:
        case Key::Right:
            sideways(host, key == Key::Right ? 1 : -1);
            return true;
        case Key::Ok:
            press(host);
            return true;
        default:
            return false;
        }
    }
    bool back(ScreenHost &host) override {
        if (closing_)
            return true;
        if (level_ == Level::Rows) {
            // Back to Home settings, on the row that opened the list.
            openLevel(host, Level::Layout);
            for (size_t i = 0; i < rows_.size(); ++i)
                if (rows_[i].id == "feedRows")
                    focus_ = i;
            focusMoved(host, true);
        } else if (level_ == Level::Keep)
            toPicture(host);
        else if (level_ != Level::Main)
            toMain(host);
        else
            close(host, returnRoute(host.cameFrom()));
        return true;
    }
    void click(ScreenHost &host, const std::string &id) override {
        if (closing_)
            return;
        if (id == "quick:close") {
            close(host, returnRoute(host.cameFrom()));
            return;
        }
        if (id.compare(0, 10, "quick:row:") != 0)
            return;
        size_t index = static_cast<size_t>(std::atoi(id.c_str() + 10));
        if (index >= rows_.size())
            return;
        focus_ = index;
        focusMoved(host, false);
        press(host);
    }

    // ---- Replies -----------------------------------------------------------------------------

    // What the TV said. The layer decides what shows while a change of ours is pending, so what is
    // read is simply taken.
    void response(ScreenHost &host, const Response &response) override {
        const std::string &channel = response.channel;
        Json data = response.json();
        bool ok = response.ok() && data.valid() && (!data.has("ok") || data["ok"].boolean());
        if (channel == "catalogue") {
            needsRebuild_ = true; // the inputs and the profile names come from it
        } else if (channel == kStats && response.generation >= statsGeneration_) {
            if (ok) {
                stats_ = data;
                host.memory()[kStatsMemory] = data;
                loaded_ = true;
                readFailed_ = false;
                retryAt_ = 0;
                needsRebuild_ = true;
                // What was written may have made another saved picture the one on screen.
                if (level_ == Level::Picture || level_ == Level::Keep)
                    readSaved(host);
            } else if (!loaded_) {
                // Nothing to show yet and the TV did not answer: dashes, and another try.
                loaded_ = true;
                readFailed_ = true;
                retryAt_ = host.nowMs() + kRetryMs;
                needsRebuild_ = true;
            }
        } else if (channel == kSaved && response.generation >= savedGeneration_) {
            // A server without saved pictures leaves the list of modes as it was; one that only did not
            // answer this time takes nothing away.
            if (!ok && response.status != 404)
                return;
            saved_ = ok ? data : Json();
            host.memory()[kSavedMemory] = saved_;
            if (level_ == Level::Picture || level_ == Level::Keep)
                refill(host);
        } else if (channel == kNow && response.generation >= nowGeneration_) {
            nowPort_ = ok && data["kind"].string() == "input" ? data["port"].string() : "";
            if (ok)
                host.memory()[kNowMemory] = data;
            needsRebuild_ = true;
        } else
            return;
        host.invalidate();
    }

    // ---- Drawing -----------------------------------------------------------------------------

    void build(ScreenHost &host, kit::Paint paint) override {
        const Motion &motion = host.motion();
        Scene &scene = paint.scene;
        float slide = static_cast<float>(motion.value("quick:x"));
        float open = kit::focus::clamp01(1 - slide / kPanelW);
        syncShown(host);
        if (kit::look::grouped) {
            buildCard(host, paint, open);
            return;
        }
        if (host.cameFrom() == "home" && !host.view().home.tabs.empty())
            drawHome(paint, Frame{host.view(), motion, host.nowMs()});
        else
            kit::ambientWall(paint, 1, host.view().home.art.wallTint);
        kit::veil(paint, .62f * open); // the one dim scrim over the page
        scene.hits.push_back({{0, 0, kPanelX, kit::canvas::height}, "quick:close"});

        scene.pushTransform(Transform::translate(slide, 0));
        Node &panel = scene.shape({kPanelX, 0, kPanelW, kit::canvas::height}, kit::color::surface1);
        panel.corners = {kit::radius::xl, 0, 0, kit::radius::xl};
        panel.ring = {1, 0, kit::alpha::outline};
        scene.hits.push_back({{kPanelX, 0, kPanelW, kit::canvas::height}, "quick:panel"});
        paint.glyphs.text(scene, {kPanelX + kPad, 56, kRowW, kit::type::headline.line}, title(),
                          kit::type::headline, kit::color::onSurface);

        scene.pushClip({kPanelX + slide, kViewTop, kPanelW, kViewBottom - kViewTop});
        float scroll = static_cast<float>(motion.value("quick:sy"));
        for (size_t i = 0; i < rows_.size(); ++i) {
            Rect rest = {kPanelX + kPad, kViewTop + layout::srowGap + static_cast<float>(i) * kRowPitch + scroll,
                         kRowW, layout::srowH};
            if (rest.y + rest.h < kViewTop - 40 || rest.y > kViewBottom + 40)
                continue;
            drawRow(host, paint, rows_[i], i, rest);
        }
        scene.popClip();
        if (!hint().empty())
            paint.glyphs.text(scene, {kPanelX + kPad, kit::canvas::height - 64, kRowW, kit::type::labelM.line},
                              hint(), kit::type::labelM,
                              readFailed_ ? kit::color::warn : kit::color::onSurface3);
        scene.popTransform();
    }
    Json snapshot() const override {
        Json value = Json::object();
        value.set("level", Json::text(levelName(level_)));
        value.set("selected", Json::numeric(static_cast<double>(focus_)));
        if (focus_ < rows_.size())
            value.set("focus", Json::text(rows_[focus_].title));
        value.set("volume", Json::numeric(shownVolume_));
        value.set("muted", Json::flag(shownMuted_));
        value.set("light", Json::numeric(shownLight_));
        value.set("sleep", Json::text(shownSleep_));
        value.set("picture", Json::text(shownPicture_));
        value.set("writing", Json::flag(writing_));
        value.set("loading", Json::flag(!loaded_));
        value.set("readFailed", Json::flag(readFailed_));
        value.set("closing", Json::flag(closing_));
        value.set("rows", Json::numeric(static_cast<double>(rows_.size())));
        value.set("volumeBackwards", Json::numeric(volumeBackwards_));
        value.set("lightBackwards", Json::numeric(lightBackwards_));
        return value;
    }

  private:
    // ---- What is shown -----------------------------------------------------------------------

    bool volumeKnown() const {
        return stats_["volume"].isNumber();
    }
    bool lightKnown() const {
        return stats_["picture"]["backlight"].isNumber();
    }
    // The values on screen, as the layer decides them: the wanted one while a change is pending.
    double volume(ScreenHost &host) {
        return host.optimistic().number("quick.volume", stats_["volume"].number(0));
    }
    double light(ScreenHost &host) {
        return host.optimistic().number("quick.light", stats_["picture"]["backlight"].number(0));
    }
    bool muted(ScreenHost &host) {
        return host.optimistic().flag("quick.mute", stats_["muted"].boolean());
    }
    std::string sleepValue(ScreenHost &host) {
        return host.optimistic().text("quick.sleep", stats_["sleepTimer"].string());
    }
    std::string pictureValue(ScreenHost &host) {
        return host.optimistic().text("quick.picture", stats_["picture"]["mode_raw"].string());
    }
    // ---- Saved pictures (the server's picture profiles): the mode and its settings under a name ----
    void readSaved(ScreenHost &host) {
        savedGeneration_ = host.services().read(kSaved, Operation::PictureProfiles);
    }
    std::string savedOn(ScreenHost &host) {
        std::string server;
        for (const Json &picture : saved_["profiles"].items())
            if (picture["on"].boolean())
                server = picture["id"].string();
        return host.optimistic().text("quick.saved", server);
    }
    static Write savedWrite(const char *action) {
        Write write = controlWrite(action);
        write.timeoutMs = kSavedMs;
        return write;
    }
    void keepPicture(ScreenHost &host, const std::string &name) {
        Write write = savedWrite("pictureSave");
        write.body = [name](const Json &) {
            Json body = Json::object();
            body.set("action", Json::text("pictureSave"));
            body.set("value", Json::text(name));
            return body;
        };
        ScreenHost *const page = &host;
        write.done = [page, name](bool ok, const Json &) {
            if (ok)
                page->toast(msg("tv.quick.kept", "The picture is saved as {name}", fields({{"name", Json::text(name)}})));
        };
        if (!host.optimistic().run("quick.keep", write))
            host.toast(msg("tv.quick.stillSaving", "The last picture is still being saved. Try again in a moment."));
    }
    void undoPicture(ScreenHost &host) {
        Write write = savedWrite("pictureUndo");
        write.body = [](const Json &) { return fields({{"action", Json::text("pictureUndo")}}); };
        host.optimistic().run("quick.undo", write);
    }
    std::string soundValue(ScreenHost &host) {
        return host.optimistic().text("quick.sound", stats_["sound"]["output_raw"].string());
    }
    // What the catalogue says of a Home switch; the clock is "24h" or "12h".
    static bool layoutServer(const ScreenHost &host, const std::string &key) {
        Json layout = host.view().catalogue["layout"];
        return key == "clockFormat"                                                 ? layout["clockFormat"].string() == "24h"
               : key == "appNames" || key == "showInputs" || key == "showLgHome"
                   ? layout[key].boolean(true)
                                                                                  : layout[key].boolean(false);
    }
    bool layoutFlag(ScreenHost &host, const std::string &key) {
        return host.optimistic().flag("layout." + key, layoutServer(host, key));
    }
    // Fork: a stepping row's value, as the server has it and as it is shown.
    static std::string layoutServerText(const ScreenHost &host, const LayoutChoice &choice) {
        const std::string value = host.view().catalogue["layout"][choice.key].string();
        for (const char *candidate : choice.values)
            if (value == candidate)
                return value;
        return choice.fallback;
    }
    // Fork: Home's live wallpaper: Off, then the videos on the TV (the catalogue's "videos"), in
    // turn. A choice still being saved already counts.
    std::string liveValue(ScreenHost &host) {
        return host.optimistic().text("layout.liveWallpaper",
                                      host.view().catalogue["layout"]["liveWallpaper"].string());
    }
    std::string liveTitle(ScreenHost &host, const std::string &id) {
        for (const Json &video : host.view().catalogue["videos"].items())
            if (video["id"].string() == id)
                return video["title"].string(id);
        return msg("tv.quick.off", "Off");
    }
    // Fork: the song over the live wallpaper: Off, then the songs on the TV or its USB drive
    // (the catalogue's "songs"), in turn.
    std::string musicValue(ScreenHost &host) {
        return host.optimistic().text("layout.liveMusic", host.view().catalogue["layout"]["liveMusic"].string());
    }
    std::string musicTitle(ScreenHost &host, const std::string &id) {
        for (const Json &song : host.view().catalogue["songs"].items())
            if (song["id"].string() == id)
                return song["title"].string(id);
        return msg("tv.quick.off", "Off");
    }
    void stepMusic(ScreenHost &host, int direction) {
        std::vector<std::string> values = {""};
        for (const Json &song : host.view().catalogue["songs"].items())
            values.push_back(song["id"].string());
        const std::string current = musicValue(host);
        size_t at = 0;
        for (size_t i = 0; i < values.size(); ++i)
            if (values[i] == current)
                at = i;
        const size_t count = values.size();
        const size_t next = direction > 0 ? (at + 1) % count : (at + count - 1) % count;
        host.optimistic().set("layout.liveMusic", Json::text(values[next]),
                              Json::text(host.view().catalogue["layout"]["liveMusic"].string()),
                              layoutWrite("liveMusic"));
        host.invalidate();
    }
    void stepLive(ScreenHost &host, int direction) {
        std::vector<std::string> values = {""};
        for (const Json &video : host.view().catalogue["videos"].items())
            values.push_back(video["id"].string());
        const std::string current = liveValue(host);
        size_t at = 0;
        for (size_t i = 0; i < values.size(); ++i)
            if (values[i] == current)
                at = i;
        const size_t count = values.size();
        const size_t next = direction > 0 ? (at + 1) % count : (at + count - 1) % count;
        host.optimistic().set("layout.liveWallpaper", Json::text(values[next]),
                              Json::text(host.view().catalogue["layout"]["liveWallpaper"].string()),
                              layoutWrite("liveWallpaper"));
        host.invalidate();
    }
    std::string layoutText(ScreenHost &host, const LayoutChoice &choice) {
        return host.optimistic().text(std::string("layout.") + choice.key, layoutServerText(host, choice));
    }
    void stepChoice(ScreenHost &host, const LayoutChoice &choice, int direction) {
        const std::string current = layoutText(host, choice);
        const size_t count = choice.values.size();
        size_t at = 0;
        for (size_t i = 0; i < count; ++i)
            if (current == choice.values[i])
                at = i;
        const size_t next = direction > 0 ? (at + 1) % count : (at + count - 1) % count;
        host.optimistic().set(std::string("layout.") + choice.key, Json::text(choice.values[next]),
                              Json::text(layoutServerText(host, choice)), layoutWrite(choice.key));
        host.invalidate();
    }
    // Fork: the photo screen saver is the one in use.
    static bool photoSaver(const ScreenHost &host) {
        const Json saver = host.view().catalogue["saver"];
        const std::string source = saver["source"].string();
        return saver["minutes"].number() > 0 && (source == "gallery" || source == "aurelle");
    }
    // The gallery's pictures are listed with the wallpapers once the TV has some.
    static bool hasGallery(const ScreenHost &host) {
        return host.view().catalogue["wallpapers"]["gallery"].size() > 0;
    }
    // Fork: Home's row order ("feedOrder", every row, in order) or the rows switched off
    // ("feedHidden"), as shown: a change still being saved already counts.
    std::vector<std::string> feedList(ScreenHost &host, const char *key, bool order) {
        const Json server = host.view().catalogue["layout"][key];
        Json fallback = Json::array();
        if (order)
            for (const char *row : kFeedRows)
                fallback.add(Json::text(row));
        const Json shown = host.optimistic().shown(std::string("layout.") + key, server.isArray() ? server : fallback);
        std::vector<std::string> result;
        for (const Json &item : shown.items()) {
            const std::string value = item.string();
            const bool known = std::find(std::begin(kFeedRows), std::end(kFeedRows), value) != std::end(kFeedRows);
            if (known && std::find(result.begin(), result.end(), value) == result.end())
                result.push_back(value);
        }
        if (order)
            for (const char *row : kFeedRows)
                if (std::find(result.begin(), result.end(), row) == result.end())
                    result.push_back(row);
        return result;
    }
    void setFeedList(ScreenHost &host, const char *key, const std::vector<std::string> &values) {
        Json list = Json::array();
        for (const std::string &value : values)
            list.add(Json::text(value));
        const Json server = host.view().catalogue["layout"][key];
        host.optimistic().set(std::string("layout.") + key, list, server.isArray() ? server : Json::array(),
                              layoutWrite(key));
    }
    // For the snapshot and for the held-key checks: what is shown now, and whether it ever went
    // against the key that is held.
    void syncShown(ScreenHost &host) {
        double volumeNow = volume(host), lightNow = light(host);
        if (volumeDirection_ && (volumeNow - shownVolume_) * volumeDirection_ < 0)
            ++volumeBackwards_;
        if (lightDirection_ && (lightNow - shownLight_) * lightDirection_ < 0)
            ++lightBackwards_;
        shownVolume_ = volumeNow;
        shownLight_ = lightNow;
        shownMuted_ = muted(host);
        shownSleep_ = sleepValue(host);
        shownPicture_ = pictureValue(host);
        writing_ = false;
        for (const char *key : {"quick.volume", "quick.light", "quick.mute", "quick.sleep", "quick.picture", "quick.sound"})
            writing_ = writing_ || host.optimistic().pending(key);
    }
    std::string modeLabel(const std::string &raw) const {
        for (const auto &mode : stats_["picture"]["modes"].items())
            if (mode["value"].string() == raw)
                return mode["label"].string();
        return raw == stats_["picture"]["mode_raw"].string() ? stats_["picture"]["mode"].string() : raw;
    }
    std::string outputLabel(const std::string &raw) const {
        for (const auto &output : stats_["sound"]["outputs"].items())
            if (output["id"].string() == raw)
                return output["name"].string();
        return raw == stats_["sound"]["output_raw"].string() ? stats_["sound"]["output"].string() : raw;
    }
    static std::string sleepLabel(const std::string &value) {
        return value == "off" ? msg("tv.quick.off", "Off")
                              : msg("tv.quick.minutes", "{n} min", fields({{"n", Json::text(value)}}));
    }
    std::string title() const {
        switch (level_) {
        case Level::Picture:
            return msg("tv.quick.pictureMode", "Picture mode");
        case Level::Sound:
            return msg("tv.quick.sound", "Sound output");
        case Level::Input:
            return msg("tv.quick.input", "Input");
        case Level::Sleep:
            return msg("tv.quick.sleep", "Sleep timer");
        case Level::Layout:
            return msg("tv.quick.settings", "Home settings");
        case Level::Rows:
            return msg("tv.quick.rows", "Home rows");
        case Level::Keep:
            return msg("tv.quick.keep", "Save this picture");
        default:
            return msg("tv.quick.title", "Quick settings");
        }
    }
    // The cards of the Inputs tab: the devices in the layout's order, less the ones hidden.
    std::vector<Card> inputs(const ScreenHost &host) const {
        std::vector<CardRow> rows = homeRows("inputs", host.view().catalogue, host.view().discover,
                                             host.view().guide);
        return rows.empty() ? std::vector<Card>() : rows[0].cards;
    }
    bool inputOn(const Card &card) const {
        return !nowPort_.empty() && card.data["port"].string() == nowPort_;
    }
    static std::string inputTitle(const Card &card) {
        return card.data["unused"].boolean()
                   ? msg("tv.quick.port", "HDMI {port}", fields({{"port", card.data["port"]}}))
                   : card.title;
    }
    std::string activeProfile(const ScreenHost &host) const {
        std::string model = stats_["device"]["model"].string();
        for (const auto &person : host.view().catalogue["profiles"].items())
            if (person["active"].boolean())
                return profileName(person, model);
        return "";
    }
    // The text at the right of a row.
    std::string trail(ScreenHost &host, const Row &row) {
        if (row.kind != Row::Kind::Plain)
            return row.trail;
        if (level_ == Level::Layout && row.id == "liveWallpaper")
            return liveTitle(host, liveValue(host));
        if (level_ == Level::Layout && row.id == "liveMusic")
            return musicTitle(host, musicValue(host));
        if (level_ == Level::Layout)
            if (const LayoutChoice *choice = layoutChoice(row.id))
                return choiceLabel(row.id, layoutText(host, *choice));
        if (level_ == Level::Rows) {
            const std::vector<std::string> hidden = feedList(host, "feedHidden", false);
            return std::find(hidden.begin(), hidden.end(), row.id) != hidden.end()
                       ? msg("tv.quick.rowHidden", "Hidden")
                       : msg("tv.quick.rowShown", "Shown");
        }
        if (readFailed_ && readsStats(row.id))
            return "—";
        if (level_ == Level::Keep)
            return row.on ? msg("tv.quick.replaces", "Replaces the saved one") : "";
        if (row.id == "pictureUndo")
            return saved_["undo"]["detail"].string();
        if (row.id == "picture") {
            std::string raw = pictureValue(host);
            return raw.empty() ? "—" : modeLabel(raw);
        }
        if (row.id == "sound") {
            std::string raw = soundValue(host);
            return raw.empty() ? stats_["audio_output"].string("—") : outputLabel(raw);
        }
        if (row.id == "input") {
            for (const Card &card : inputs(host))
                if (inputOn(card))
                    return inputTitle(card);
            return "";
        }
        if (row.id == "sleep") {
            std::string value = sleepValue(host);
            return value.empty() ? "—" : sleepLabel(value);
        }
        if (row.id == "profile")
            return activeProfile(host);
        return "";
    }
    bool rowOn(ScreenHost &host, const Row &row) {
        if (row.kind == Row::Kind::Switch)
            return layoutFlag(host, row.id);
        if (level_ == Level::Picture)
            return row.id.compare(0, 6, "saved:") == 0 ? row.raw == savedOn(host) : row.raw == pictureValue(host);
        if (level_ == Level::Sound)
            return row.raw == soundValue(host);
        if (level_ == Level::Sleep)
            return row.raw == sleepValue(host);
        return row.on;
    }
    void rebuild(ScreenHost &host, bool jump) {
        std::vector<Row> rows;
        auto add = [&](Row::Kind kind, const std::string &id, const std::string &icon,
                       const std::string &title, const std::string &raw = "", bool go = false,
                       bool dim = false, bool on = false, const std::string &trail = "") {
            Row row;
            row.kind = kind;
            row.id = id;
            row.icon = icon;
            row.title = title;
            row.raw = raw;
            row.go = go;
            row.dim = dim;
            row.on = on;
            row.trail = trail;
            rows.push_back(row);
        };
        const Json &s = stats_;
        if (level_ == Level::Main) {
            bool oled = s["oled"].valid() && (s["oled"].isObject() || s["oled"].boolean());
            add(Row::Kind::Slider, "volume", "volume", msg("tv.quick.volume", "Volume"));
            add(Row::Kind::Plain, "picture", "picture", msg("tv.quick.pictureMode", "Picture mode"), "", true);
            add(Row::Kind::Slider, "light", "light",
                oled ? msg("tv.quick.oledLight", "OLED light") : msg("tv.quick.backlight", "Backlight"));
            add(Row::Kind::Plain, "sound", "speaker", msg("tv.quick.sound", "Sound output"), "", true);
            add(Row::Kind::Plain, "input", "hdmi", msg("tv.quick.input", "Input"), "", true);
            add(Row::Kind::Plain, "sleep", "clock", msg("tv.quick.sleep", "Sleep timer"), "", true);
            add(Row::Kind::Plain, "saver", "monitor", msg("tv.quick.screensaver", "Screensaver"));
            add(Row::Kind::Plain, "off", "power", msg("tv.quick.screenOff", "Screen off"));
            add(Row::Kind::Plain, "recents", "apps", msg("tv.quick.recents", "Recent apps"), "", true);
            add(Row::Kind::Plain, "profile", "profile", msg("tv.quick.profile", "Profile"), "", true);
            add(Row::Kind::Plain, "layout", "gear", msg("tv.quick.settings", "Home settings"), "", true);
        } else if (level_ == Level::Picture) {
            const Json pictures = saved_["profiles"];
            const bool writable = saved_["writable"].boolean();
            const bool grouped = pictures.size() > 0;
            if (grouped)
                add(Row::Kind::Heading, "", "", msg("tv.quick.savedPictures", "Saved"));
            for (const Json &picture : pictures.items()) {
                // LG keeps the settings of SDR, HDR and Dolby Vision apart, so a picture fits one of them.
                const bool fits = picture["fits"].boolean() && writable;
                add(Row::Kind::Choice, "saved:" + picture["id"].string(), "picture", picture["called"].string(),
                    picture["id"].string(), false, !fits, false,
                    picture["fits"].boolean() ? picture["detail"].string()
                                              : msg("tv.quick.onlyFor", "Only for {range}", fields({{"range", picture["range"]}})));
            }
            if (grouped && writable && saved_["undo"].isObject())
                add(Row::Kind::Plain, "pictureUndo", "refresh",
                    msg("tv.quick.undoPicture", "Undo {name}", fields({{"name", saved_["undo"]["called"]}})));
            if (grouped && writable)
                add(Row::Kind::Plain, "pictureKeep", "add", msg("tv.quick.keep", "Save this picture"), "", true);
            if (grouped)
                add(Row::Kind::Heading, "", "", msg("tv.quick.modes", "Picture modes"));
            for (const auto &mode : s["picture"]["modes"].items())
                add(Row::Kind::Choice, mode["value"].string(), "picture", mode["label"].string(),
                    mode["value"].string());
            if (!grouped && writable)
                add(Row::Kind::Plain, "pictureKeep", "add", msg("tv.quick.keep", "Save this picture"), "", true);
        } else if (level_ == Level::Keep) {
            for (const std::string &name : pictureNames()) {
                bool taken = false;
                for (const Json &picture : saved_["profiles"].items())
                    taken = taken || picture["called"].string() == name;
                add(Row::Kind::Plain, "keep:" + name, "picture", name, name, false, false, false, "");
                rows.back().on = taken;
            }
        } else if (level_ == Level::Sound) {
            for (const auto &output : s["sound"]["outputs"].items())
                add(Row::Kind::Choice, output["id"].string(), "speaker", output["name"].string(),
                    output["id"].string());
        } else if (level_ == Level::Input) {
            for (const Card &card : inputs(host))
                add(Row::Kind::Choice, card.id, card.data["port"].string().empty() ? "tv" : "hdmi",
                    inputTitle(card), card.id, false,
                    card.data["unused"].boolean(), inputOn(card),
                    card.data["unused"].boolean() ? msg("tv.quick.nothingConnected", "Nothing connected") : "");
        } else if (level_ == Level::Rows) {
            for (const std::string &key : feedList(host, "feedOrder", true))
                add(Row::Kind::Plain, key, feedRowIcon(key), feedRowTitle(key));
        } else if (level_ == Level::Sleep) {
            for (const char *value : kSleep)
                add(Row::Kind::Choice, value, "timer", sleepLabel(value), value);
        } else {
            static const std::vector<std::pair<std::string, std::string>> titles = {
                {"clockFormat", msg("tv.quick.clock24", "24-hour clock")},
                {"appNames", msg("tv.quick.appNames", "App names")},
                {"showLive", msg("tv.quick.showLive", "Live tab")},
                {"showInputs", msg("tv.quick.showInputs", "Inputs tab")},
                {"showLgHome", msg("tv.quick.showLgHome", "LG Home tile")},
                {"picture", msg("tv.quick.picture", "Picture details")}};
            if (host.view().catalogue["videos"].size() > 0) {
                add(Row::Kind::Plain, "liveWallpaper", "play", msg("tv.quick.liveWallpaper", "Live wallpaper"));
                // Off (muted) unless switched on: a wallpaper's own sound is rarely wanted.
                add(Row::Kind::Switch, "liveSound", "speaker", msg("tv.quick.liveSound", "Live wallpaper sound"));
                // Off (the default) the chosen video loops; on, the videos of its folder play in turn.
                add(Row::Kind::Switch, "liveFolder", "timer",
                    msg("tv.quick.liveFolder", "Play the folder's videos in turn"));
                add(Row::Kind::Plain, "liveSpeed", "speed", msg("tv.quick.liveSpeed", "Live wallpaper speed"));
                // A song of the owner's over the wallpaper, once there is one (home-music, or a USB
                // drive's NativeTV folder).
                if (host.view().catalogue["songs"].size() > 0)
                    add(Row::Kind::Plain, "liveMusic", "speaker", msg("tv.quick.liveMusic", "Wallpaper music"));
                if (host.view().catalogue["songs"].size() > 0)
                    add(Row::Kind::Plain, "liveMusicVolume", "speaker", msg("tv.quick.liveMusicVolume", "Music volume"));
            }
            add(Row::Kind::Plain, "motion", "speed", msg("tv.quick.motion", "Animations"));
            add(Row::Kind::Plain, "iconStyle", "apps", msg("tv.quick.icons", "App icons"));
            if (hasGallery(host)) {
                add(Row::Kind::Plain, "wallpapers", "palette", msg("tv.quick.wallpapers", "Wallpapers"), "",
                    true);
                add(Row::Kind::Plain, "wallpaperMode", "display", msg("tv.quick.wallMode", "Wallpaper fit"));
                add(Row::Kind::Plain, "wallpaperRotate", "timer", msg("tv.quick.wallRotate", "Change wallpaper"));
            }
            add(Row::Kind::Plain, "feedRows", "apps", msg("tv.quick.rows", "Home rows"), "", true);
            add(Row::Kind::Plain, "youtubeAccount", "play", msg("tv.quick.youtube", "YouTube account"), "", true);
            for (const LayoutSwitch &entry : kSwitches)
                for (const auto &title : titles)
                    if (title.first == entry.key)
                        add(Row::Kind::Switch, entry.key, entry.icon, title.second);
        }
        if (rows.empty())
            add(Row::Kind::Plain, "", "", msg("tv.quick.nothing", "Nothing to choose from"), "", false, true);
        rows_ = rows;
        focus_ = std::min(focus_, rows_.size() - 1);
        // Switches slide to where they are shown.
        for (size_t i = 0; i < rows_.size(); ++i)
            if (rows_[i].kind == Row::Kind::Switch) {
                std::string id = "quick:t:" + std::to_string(i);
                double to = layoutFlag(host, rows_[i].id) ? 1 : 0;
                if (jump)
                    host.motion().set(id, to);
                else
                    host.motion().tween(id, to, kit::motion::ms::fast, easing(kit::motion::ease::out));
            }
        host.invalidate();
    }
    bool rowDim(const Row &row) const {
        if (row.dim)
            return true;
        if (!loaded_ && readsStats(row.id) && level_ == Level::Main)
            return true;
        return (row.id == "volume" && !volumeKnown()) || (row.id == "light" && !lightKnown());
    }
    std::string hint() const {
        if (closing_)
            return "";
        if (readFailed_)
            return msg("tv.quick.noAnswer", "The TV did not answer. Trying again…");
        if (focus_ >= rows_.size())
            return "";
        const Row &row = rows_[focus_];
        if (level_ == Level::Main && row.id == "volume")
            return msg("tv.quick.volumeHint", "Left and Right adjust. OK mutes.");
        if (level_ == Level::Main && row.id == "light")
            return msg("tv.quick.lightHint", "Left and Right adjust.");
        if (level_ == Level::Layout && layoutChoice(row.id))
            return msg("tv.quick.stepHint", "Left and Right change it. Back returns.");
        if (level_ == Level::Layout && row.id == "wallpapers")
            return msg("tv.quick.galleryHint", "OK opens the gallery. Back returns.");
        if (level_ == Level::Layout && (row.id == "feedRows" || row.id == "youtubeAccount"))
            return msg("tv.quick.openHint", "OK opens it. Back returns.");
        if (level_ == Level::Rows)
            return msg("tv.quick.rowsHint", "OK shows or hides it. Left and Right move it.");
        if (level_ == Level::Layout)
            return msg("tv.quick.switchHint", "OK switches. Left or Back returns.");
        if (row.id == "pictureKeep")
            return msg("tv.quick.keepHint", "Keeps the mode, light and colours of now.");
        if (level_ == Level::Keep)
            return msg("tv.quick.nameHint", "Choose a name. Back returns.");
        if (level_ != Level::Main)
            return msg("tv.quick.levelHint", "OK chooses. Left or Back returns.");
        return "";
    }

    // The floating card of a grouped theme.
    void buildCard(ScreenHost &host, kit::Paint paint, float open) {
        const Motion &motion = host.motion();
        Scene &scene = paint.scene;
        const Frame frame = {host.view(), motion, host.nowMs()};
        if (host.cameFrom() == "home")
            drawHome(paint, frame);
        else
            drawBackdrop(paint, frame);
        kit::veil(paint, .44f * open);
        scene.hits.push_back({{0, 0, kCard.x, kit::canvas::height}, "quick:close"});
        scene.pushOpacity(open);
        scene.pushTransform(Transform::translate(kCardTravel * (1 - open), 0));
        // The card is as tall as its rows, and grows or shrinks with them from one list to the next.
        const float view = static_cast<float>(motion.value("quick:h"));
        const Rect box = {kCard.x, kCard.y, kCard.w, kCardViewTop + view + kCardFoot - kCard.y};
        Node &card = scene.shape(box, kit::focus::withAlpha(kit::color::surface1, .96f), kit::radius::xl + layout::groupPad);
        card.ring = {1, 0, kit::alpha::glass};
        card.shadow = {0, kit::elevation::raised.dy, kit::elevation::raised.blur, 0, {0, 0, 0, .4f}};
        scene.hits.push_back({box, "quick:panel"});
        const float words = kCard.x + 2 * layout::groupPad + layout::groupPadX;
        const float room = kCard.x + kCard.w - words - 2 * layout::groupPad;
        paint.glyphs.text(scene, {words, kCard.y + kit::space::x32, room, kit::type::headline.line}, title(),
                          kit::type::headline, kit::color::onSurface);

        kit::GroupedList list;
        const float hidden = static_cast<float>(motion.value("quick:e:0"));
        list.viewport = {kCard.x, kCardViewTop, kCard.w, view};
        list.enter = {1 - hidden, layout::rise * hidden};
        list.cards = false;
        list.nowMs = host.nowMs();
        const float x = kCard.x + 2 * layout::groupPad, width = kCard.w - 4 * layout::groupPad;
        const float top = kCardViewTop + layout::groupPad + static_cast<float>(motion.value("quick:sy"));
        for (size_t i = 0; i < rows_.size(); ++i)
            list.rows.push_back(cardRow(host, rows_[i], i, {x, top + static_cast<float>(i) * layout::groupRowH, width,
                                                            layout::groupRowH}));
        list.pill = {x, top + static_cast<float>(motion.value("quick:fy")), width, layout::groupRowH};
        kit::groupedList(paint, list);
        paint.glyphs.text(scene, {words, kCardViewTop + view + kit::space::x12, room, kit::type::labelM.line}, hint(),
                          kit::type::labelM, readFailed_ ? kit::color::warn : kit::color::onSurface3);
        scene.popTransform();
        scene.popOpacity();
    }
    kit::SettingsRow cardRow(ScreenHost &host, const Row &row, size_t index, Rect rest) {
        Motion &motion = host.motion();
        kit::SettingsRow item;
        item.rest = rest;
        item.title = row.title;
        if (row.kind == Row::Kind::Heading) {
            item.heading = true;
            return item;
        }
        item.id = "quick:row:" + std::to_string(index);
        if (level_ == Level::Main)
            item.icon = row.icon; // the other lists are of one kind, told apart by their words
        item.enter.alpha = rowDim(row) ? .5f : 1;
        item.waiting = !loaded_ && readsStats(row.id) && level_ == Level::Main;
        if (row.kind == Row::Kind::Switch) {
            item.toggle = true;
            item.on = static_cast<float>(motion.value("quick:t:" + std::to_string(index)));
        } else if (row.kind == Row::Kind::Choice) {
            item.value = trail(host, row);
            item.mark = rowOn(host, row) ? 1 : 0;
        } else if (row.kind == Row::Kind::Slider) {
            const bool isVolume = row.id == "volume";
            const bool known = isVolume ? volumeKnown() : lightKnown();
            item.value = isVolume ? volumeText() : known ? std::to_string(static_cast<int>(shownLight_)) : "—";
            // The bar follows the value with a short glide, so each key repeat moves it a little.
            const std::string bar = "quick:bar:" + row.id;
            const double level = !known || (isVolume && shownMuted_) ? 0 : isVolume ? shownVolume_ : shownLight_;
            motion.tween(bar, clamp(level, 0, 100), 90, easing(kit::motion::ease::out));
            item.level = item.waiting ? -1 : static_cast<float>(clamp(motion.value(bar), 0, 100) / 100);
        } else {
            item.value = trail(host, row);
            const bool dim = rowDim(row);
            item.stepper = (level_ == Level::Main && steps(row.id) && loaded_ && !dim) ||
                           (level_ == Level::Layout &&
                            (layoutChoice(row.id) != nullptr || row.id == "liveWallpaper" || row.id == "liveMusic"));
            item.go = row.go && !item.stepper;
        }
        return item;
    }

    // ---- Motion ------------------------------------------------------------------------------

    void focusMoved(ScreenHost &host, bool jump) {
        Motion &motion = host.motion();
        for (size_t i = 0; i < rows_.size(); ++i) {
            double to = i == focus_ ? 1 : 0;
            std::string id = "quick:f:" + std::to_string(i);
            if (jump)
                motion.set(id, to);
            else
                motion.tween(id, to, kit::motion::ms::focus, easing(kit::motion::ease::out));
        }
        if (kit::look::grouped) {
            const float pill = static_cast<float>(focus_) * layout::groupRowH;
            const float total = static_cast<float>(rows_.size()) * layout::groupRowH + 2 * layout::groupPad;
            const double view = std::min(total, kCardView);
            const double scrolled = -clamp(pill + (layout::groupRowH - view) / 2, 0, total - view);
            const std::pair<const char *, double> targets[] = {{"quick:fy", pill}, {"quick:sy", scrolled}, {"quick:h", view}};
            for (const auto &target : targets)
                if (jump && !(target.first == std::string("quick:h") && motion.value("quick:h") > 0))
                    motion.set(target.first, target.second);
                else
                    motion.spring(target.first, target.second, kit::springParams(kit::motion::spring::glide));
            host.invalidate();
            return;
        }
        const float visible = std::floor((kViewBottom - kViewTop) / kRowPitch);
        float room = std::max(0.0f, static_cast<float>(rows_.size()) * kRowPitch + 2 * layout::srowGap -
                                        (kViewBottom - kViewTop));
        double target = -clamp((static_cast<double>(focus_) - (visible - 3)) * kRowPitch, 0, room);
        if (jump)
            motion.set("quick:sy", target);
        else
            motion.spring("quick:sy", target, kit::springParams(kit::motion::spring::list));
        host.invalidate();
    }
    void playEntrance(ScreenHost &host) {
        Timeline timeline;
        Tween rise(1, 0, kit::motion::ms::base, easing(kit::motion::ease::out));
        const size_t entering = kit::look::grouped ? 1 : 14; // the whole list comes in as one piece
        for (size_t i = 0; i < rows_.size() && i < entering; ++i) {
            std::string id = "quick:e:" + std::to_string(i);
            host.motion().set(id, 1);
            timeline.add(id, rise.delayedBy(kit::motion::stagger::pageItem * static_cast<double>(i) + 60));
        }
        timeline.play(host.motion());
    }
    void drawRow(ScreenHost &host, kit::Paint paint, const Row &row, size_t index, Rect rest) {
        const Motion &motion = host.motion();
        Scene &scene = paint.scene;
        std::string number = std::to_string(index);
        double hidden = index < 14 ? motion.value("quick:e:" + number) : 0;
        if (row.kind == Row::Kind::Heading) {
            // A group's name, quiet and set low in its row, close to the rows it heads.
            const kit::TypeStyle &type = kit::type::labelM;
            paint.glyphs.text(scene, {rest.x + 8, rest.y + rest.h - type.line - 6 + static_cast<float>(20 * hidden), rest.w - 16, type.line},
                              row.title, type, kit::focus::withAlpha(kit::color::accent, static_cast<float>(1 - hidden)));
            return;
        }
        bool dim = rowDim(row);
        bool waiting = !loaded_ && readsStats(row.id) && level_ == Level::Main;
        kit::SettingsRow item;
        item.rest = rest;
        item.id = "quick:row:" + number;
        item.icon = row.icon;
        item.title = row.title;
        item.focus = static_cast<float>(motion.value("quick:f:" + number));
        item.enter = {static_cast<float>(1 - hidden) * (dim ? .6f : 1.0f), static_cast<float>(20 * hidden)};
        if (row.kind == Row::Kind::Switch) {
            item.toggle = true;
            item.on = static_cast<float>(motion.value("quick:t:" + number));
        } else if (row.kind == Row::Kind::Slider) {
            if (!waiting)
                item.value = row.id == "volume" ? volumeText() : lightKnown() ? std::to_string(static_cast<int>(shownLight_)) : "—";
        } else if (!waiting) {
            item.value = trail(host, row);
            if (row.kind == Row::Kind::Choice)
                item.mark = rowOn(host, row) ? 1 : 0;
            // The rows Left and Right step through the values of show a chevron on each side.
            item.stepper = (level_ == Level::Main && steps(row.id) && loaded_ && !dim) ||
                           (level_ == Level::Layout &&
                            (layoutChoice(row.id) != nullptr || row.id == "liveWallpaper" || row.id == "liveMusic"));
        }
        kit::settingsRow(paint, item);
        float right = rest.x + rest.w - layout::srowPadRight;
        // A value still being read is a turning spinner where the number goes.
        if (waiting) {
            scene.pushOpacity(item.enter.alpha);
            scene.pushTransform(Transform::translate(0, item.enter.dy));
            kit::focus::Look look = kit::focus::lookAt(rest, kit::motion::scale::row, item.focus, kit::focus::leftCentre);
            scene.pushTransform(kit::focus::transformAt(rest, look.scale, kit::focus::leftCentre));
            kit::spinner(paint, {right - 28, rest.y + (rest.h - 28) / 2, 28, 28}, host.nowMs(),
                         kit::focus::inkAt(kit::color::onSurface2, kit::color::onFocus, item.focus));
            scene.popTransform();
            scene.popTransform();
            scene.popOpacity();
            return;
        }
        if (row.kind != Row::Kind::Slider && row.kind != Row::Kind::Choice)
            return;
        // The mark or the bar scales and fades with the row it sits on.
        kit::focus::Look look = kit::focus::lookAt(rest, kit::motion::scale::row, item.focus,
                                                   kit::focus::leftCentre);
        scene.pushOpacity(item.enter.alpha);
        scene.pushTransform(Transform::translate(0, item.enter.dy));
        scene.pushTransform(kit::focus::transformAt(rest, look.scale, kit::focus::leftCentre));
        if (row.kind == Row::Kind::Choice) {
            kit::radio(paint, {right - 28, rest.y + (rest.h - 28) / 2, 28, 28}, rowOn(host, row) ? 1.0f : 0.0f,
                       item.focus);
        } else {
            bool isVolume = row.id == "volume";
            double level = isVolume ? (volumeKnown() ? shownVolume_ : 0) : (lightKnown() ? shownLight_ : 0);
            std::string barId = std::string("quick:bar:") + row.id;
            // The bar follows the value with a short glide, so each key repeat moves it a little.
            host.motion().tween(barId, clamp(level, 0, 100), 90, easing(kit::motion::ease::out));
            float amount = static_cast<float>(clamp(host.motion().value(barId), 0, 100) / 100);
            if (isVolume && shownMuted_)
                amount = 0;
            Rect track = {right - 84 - 16 - 160, rest.y + (rest.h - layout::barH) / 2, 160, layout::barH};
            scene.shape(track, kit::focus::mix(kit::color::surface3, Color{0.075f, 0.067f, 0.094f, .14f}, item.focus),
                        layout::barH / 2);
            if (amount > 0) {
                Node &fill = scene.shape({track.x, track.y, track.w * amount, track.h},
                                         kit::focus::inkAt(kit::color::accent, kit::color::onAccent, item.focus));
                float end = amount >= .999f ? layout::barH / 2 : 0;
                fill.corners = {layout::barH / 2, end, end, layout::barH / 2};
            }
        }
        scene.popTransform();
        scene.popTransform();
        scene.popOpacity();
    }
    std::string volumeText() const {
        if (!volumeKnown())
            return "—";
        return shownMuted_ ? msg("tv.quick.muted", "Muted") : std::to_string(static_cast<int>(shownVolume_));
    }

    // ---- Doing things ------------------------------------------------------------------------

    void close(ScreenHost &host, const std::string &destination) {
        if (closing_)
            return;
        closing_ = true;
        destination_ = destination;
        host.motion().spring("quick:x", kPanelW, kit::springParams(kSlide));
        host.invalidate();
    }
    void openLevel(ScreenHost &host, Level level) {
        level_ = level;
        focus_ = 0;
        rebuild(host, true);
        // A list of choices opens on the one in force; a list of switches, on its first.
        for (size_t i = 0; i < rows_.size(); ++i)
            if (rows_[i].kind == Row::Kind::Choice && rowOn(host, rows_[i])) {
                focus_ = i;
                break;
            }
        // Never on a group's heading: the first row under it.
        while (focus_ + 1 < rows_.size() && rows_[focus_].kind == Row::Kind::Heading)
            ++focus_;
        host.motion().erasePrefix("quick:f:");
        focusMoved(host, true);
        playEntrance(host);
    }
    // The list of a level filled again behind the focus, which stays on its row or the row in force.
    void refill(ScreenHost &host) {
        const std::string id = focus_ < rows_.size() ? rows_[focus_].id : "";
        rebuild(host, true);
        for (size_t i = 0; i < rows_.size(); ++i)
            if (rows_[i].id == id)
                focus_ = i;
        while (focus_ + 1 < rows_.size() && rows_[focus_].kind == Row::Kind::Heading)
            ++focus_;
        focusMoved(host, true);
    }
    // From the names back to the list they were opened from, on the row that opened them.
    void toPicture(ScreenHost &host) {
        openLevel(host, Level::Picture);
        for (size_t i = 0; i < rows_.size(); ++i)
            if (rows_[i].id == "pictureKeep")
                focus_ = i;
        focusMoved(host, true);
    }
    void toMain(ScreenHost &host) {
        std::string opener = rowOpening(level_);
        level_ = Level::Main;
        rebuild(host, true);
        for (size_t i = 0; i < rows_.size(); ++i)
            if (rows_[i].id == opener)
                focus_ = i;
        host.motion().erasePrefix("quick:f:");
        focusMoved(host, true);
        playEntrance(host);
    }
    void sideways(ScreenHost &host, int direction) {
        if (focus_ >= rows_.size())
            return;
        const Row &row = rows_[focus_];
        if (level_ == Level::Rows) {
            // Left moves the row up, Right down; the focus goes with it.
            const std::string id = row.id;
            std::vector<std::string> order = feedList(host, "feedOrder", true);
            const size_t at = static_cast<size_t>(std::find(order.begin(), order.end(), id) - order.begin());
            if (at >= order.size() || (direction < 0 && at == 0) || (direction > 0 && at + 1 >= order.size()))
                return;
            const size_t to = direction < 0 ? at - 1 : at + 1;
            std::swap(order[at], order[to]);
            setFeedList(host, "feedOrder", order);
            rebuild(host, false);
            for (size_t i = 0; i < rows_.size(); ++i)
                if (rows_[i].id == id)
                    focus_ = i;
            focusMoved(host, false);
            return;
        }
        if (level_ != Level::Main) {
            if (level_ == Level::Layout && row.id == "liveWallpaper") {
                stepLive(host, direction);
                return;
            }
            if (level_ == Level::Layout && row.id == "liveMusic") {
                stepMusic(host, direction);
                return;
            }
            if (level_ == Level::Layout)
                if (const LayoutChoice *choice = layoutChoice(row.id)) {
                    stepChoice(host, *choice, direction);
                    return;
                }
            if (direction < 0 && level_ == Level::Keep)
                toPicture(host);
            else if (direction < 0)
                toMain(host);
            return;
        }
        if (row.id == "volume")
            stepVolume(host, direction);
        else if (row.id == "light")
            stepLight(host, direction * kLightStep);
        else if (steps(row.id))
            stepList(host, row.id, direction);
    }
    // Picture mode, Sound output and the Sleep timer have a list of values: OK opens it, and Left and Right
    // go to the previous or the next one without opening it.
    static bool steps(const std::string &id) {
        return id == "picture" || id == "sound" || id == "sleep";
    }
    void stepList(ScreenHost &host, const std::string &which, int direction) {
        if (!loaded_)
            return;
        std::vector<std::string> values;
        std::string current;
        if (which == "picture") {
            for (const auto &mode : stats_["picture"]["modes"].items())
                values.push_back(mode["value"].string());
            current = pictureValue(host);
        } else if (which == "sound") {
            for (const auto &output : stats_["sound"]["outputs"].items())
                values.push_back(output["id"].string());
            current = soundValue(host);
        } else {
            for (const char *value : kSleep)
                values.push_back(value);
            current = sleepValue(host);
        }
        if (values.empty())
            return;
        const auto found = std::find(values.begin(), values.end(), current);
        const size_t count = values.size();
        size_t target = found == values.end() ? (direction > 0 ? 0 : count - 1)
                        : direction > 0       ? (static_cast<size_t>(found - values.begin()) + 1) % count
                                              : (static_cast<size_t>(found - values.begin()) + count - 1) % count;
        const std::string &value = values[target];
        if (which == "picture")
            host.optimistic().set("quick.picture", Json::text(value), Json::text(stats_["picture"]["mode_raw"].string()),
                                  controlWrite("pictureMode"));
        else if (which == "sound")
            host.optimistic().set("quick.sound", Json::text(value), Json::text(stats_["sound"]["output_raw"].string()),
                                  controlWrite("soundOutput"));
        else
            host.optimistic().set("quick.sleep", Json::text(value), Json::text(stats_["sleepTimer"].string()),
                                  controlWrite("sleepTimer"));
        syncShown(host);
        host.invalidate();
    }
    // Held, the key repeats: each repeat changes the shown value at once and the layer sends the
    // newest target at most every 120 ms.
    void stepVolume(ScreenHost &host, int direction) {
        if (!volumeKnown() || !loaded_)
            return;
        double now = volume(host), target = clamp(now + direction, 0, 100);
        volumeDirection_ = direction;
        if (target == now)
            return;
        host.optimistic().set("quick.volume", Json::numeric(target), Json::numeric(stats_["volume"].number(0)),
                              controlWrite("volume"));
        syncShown(host);
        host.invalidate();
    }
    void stepLight(ScreenHost &host, int amount) {
        if (!lightKnown() || !loaded_)
            return;
        double now = light(host), target = clamp(now + amount, 0, 100);
        lightDirection_ = amount > 0 ? 1 : -1;
        if (target == now)
            return;
        host.optimistic().set("quick.light", Json::numeric(target),
                              Json::numeric(stats_["picture"]["backlight"].number(0)), controlWrite("backlight"));
        syncShown(host);
        host.invalidate();
    }
    void press(ScreenHost &host) {
        if (focus_ >= rows_.size())
            return;
        const Row &row = rows_[focus_];
        if (row.kind == Row::Kind::Heading || (rowDim(row) && !row.go))
            return;
        if (level_ != Level::Main) {
            choose(host, row);
            return;
        }
        if (!loaded_ && readsStats(row.id))
            return;
        if (row.id == "volume") {
            if (!volumeKnown())
                return;
            host.optimistic().set("quick.mute", Json::flag(!muted(host)), Json::flag(stats_["muted"].boolean()),
                                  controlWrite("mute"));
            syncShown(host);
            host.invalidate();
        } else if (row.id == "picture") {
            openLevel(host, Level::Picture);
            readSaved(host);
        }
        else if (row.id == "sound")
            openLevel(host, Level::Sound);
        else if (row.id == "input")
            openLevel(host, Level::Input);
        else if (row.id == "sleep")
            openLevel(host, Level::Sleep);
        else if (row.id == "layout")
            openLevel(host, Level::Layout);
        else if (row.id == "saver" && photoSaver(host))
            close(host, "saver:try"); // what an idle screen shows
        else if (row.id == "saver" || row.id == "off") {
            // The TV acts; the drawer is already gone, and a refusal is said by the layer.
            host.optimistic().run("quick.act", controlWrite(row.id == "saver" ? "screensaver" : "screenOff"));
            close(host, returnRoute(host.cameFrom()));
        } else if (row.id == "recents")
            close(host, "recents");
        else if (row.id == "profile")
            close(host, "profiles");
    }
    void choose(ScreenHost &host, const Row &row) {
        if (level_ == Level::Rows) {
            std::vector<std::string> hidden = feedList(host, "feedHidden", false);
            const auto found = std::find(hidden.begin(), hidden.end(), row.id);
            if (found != hidden.end())
                hidden.erase(found);
            else
                hidden.push_back(row.id);
            setFeedList(host, "feedHidden", hidden);
            host.invalidate();
            return;
        }
        if (level_ == Level::Layout && row.id == "feedRows") {
            openLevel(host, Level::Rows);
            return;
        }
        if (level_ == Level::Layout && row.id == "liveWallpaper") {
            stepLive(host, 1);
            return;
        }
        if (level_ == Level::Layout && row.id == "liveMusic") {
            stepMusic(host, 1);
            return;
        }
        if (level_ == Level::Layout && row.id == "youtubeAccount") {
            close(host, "youtube-account");
            return;
        }
        if (level_ == Level::Layout) {
            if (const LayoutChoice *choice = layoutChoice(row.id)) {
                stepChoice(host, *choice, 1);
                return;
            }
            if (row.id == "wallpapers") {
                close(host, "wallpapers");
                return;
            }
            bool on = !layoutFlag(host, row.id);
            host.optimistic().set("layout." + row.id, Json::flag(on), Json::flag(layoutServer(host, row.id)),
                                  layoutWrite(row.id));
            host.invalidate();
            return;
        }
        if (level_ == Level::Input) {
            if (row.dim)
                return;
            Write open;
            open.operation = Operation::OpenHomeItem;
            const std::string id = row.raw;
            open.body = [id](const Json &) {
                Json body = Json::object();
                body.set("kind", Json::text("dev"));
                body.set("id", Json::text(id));
                return body;
            };
            host.optimistic().run("quick.act", open);
            close(host, returnRoute(host.cameFrom()));
            return;
        }
        if (row.id == "pictureKeep") {
            openLevel(host, Level::Keep);
            return;
        }
        if (level_ == Level::Keep) {
            keepPicture(host, row.raw);
            toPicture(host); // where its name appears once the TV has read its settings
            return;
        }
        if (row.id == "pictureUndo") {
            undoPicture(host);
            host.invalidate();
            return;
        }
        if (level_ == Level::Picture && row.id.compare(0, 6, "saved:") == 0)
            host.optimistic().set("quick.saved", Json::text(row.raw), Json::text(savedOn(host)), savedWrite("pictureApply"));
        else if (level_ == Level::Picture)
            host.optimistic().set("quick.picture", Json::text(row.raw),
                                  Json::text(stats_["picture"]["mode_raw"].string()), controlWrite("pictureMode"));
        else if (level_ == Level::Sound)
            host.optimistic().set("quick.sound", Json::text(row.raw),
                                  Json::text(stats_["sound"]["output_raw"].string()), controlWrite("soundOutput"));
        else
            host.optimistic().set("quick.sleep", Json::text(row.raw), Json::text(stats_["sleepTimer"].string()),
                                  controlWrite("sleepTimer"));
        syncShown(host);
        toMain(host);
    }

    Level level_;
    Json stats_ = Json::object();
    Json saved_; // the saved pictures; no object until the server has answered with some
    std::string nowPort_;
    std::vector<Row> rows_;
    size_t focus_ = 0;
    bool loaded_ = false, readFailed_ = false, needsRebuild_ = false, closing_ = false, closed_ = false;
    double retryAt_ = 0;
    unsigned statsGeneration_ = 0, nowGeneration_ = 0, savedGeneration_ = 0;
    std::string destination_;
    // What is shown, for the snapshot and the held-key counts.
    double shownVolume_ = 0, shownLight_ = 0;
    bool shownMuted_ = false, writing_ = false;
    std::string shownSleep_, shownPicture_;
    int volumeDirection_ = 0, lightDirection_ = 0;
    unsigned volumeBackwards_ = 0, lightBackwards_ = 0;
};
} // namespace

std::unique_ptr<ScreenView> makeQuickScreen(const std::string &route) {
    return route == "quick" ? std::unique_ptr<ScreenView>(new QuickScreen()) : nullptr;
}
} // namespace nativetv
