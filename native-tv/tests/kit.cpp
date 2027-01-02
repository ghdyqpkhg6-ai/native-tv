#include "core/themes.hpp"
#include "ui/application.hpp"
#include "ui/kit/ambience.hpp"
#include "ui/kit/components.hpp"
#include "ui/kit/focus.hpp"
#include "ui/kit/geometry.hpp"
#include "ui/kit/run_glyphs.hpp"
#include "ui/kit/tuning.hpp"
#include "ui/kit/widgets.hpp"
#include <cmath>
#include <cstdio>
#include <set>
#include <stdexcept>
#include <utility>

using namespace nativetv;
namespace {
void check(bool condition, const char *message) {
    if (!condition)
        throw std::runtime_error(message);
}
bool near(float left, float right, float tolerance = .06f) {
    return std::fabs(left - right) <= tolerance;
}
bool sameRect(Rect left, Rect right, float tolerance = .06f) {
    return near(left.x, right.x, tolerance) && near(left.y, right.y, tolerance) &&
           near(left.w, right.w, tolerance) && near(left.h, right.h, tolerance);
}
bool sameColor(Color left, Color right) {
    return near(left.r, right.r, .001f) && near(left.g, right.g, .001f) &&
           near(left.b, right.b, .001f) && near(left.a, right.a, .001f);
}
bool hasHit(const Scene &scene, const std::string &id) {
    for (const auto &hit : scene.hits)
        if (hit.id == id)
            return true;
    return false;
}
const Node *textNode(const Scene &scene, const std::string &value) {
    for (const auto &node : scene.nodes)
        if (node.kind == Node::Kind::Text && node.value == value)
            return &node;
    return nullptr;
}
const Node *textAt(const Scene &scene, const std::string &value) {
    return textNode(scene, value);
}
size_t countKind(const Scene &scene, Node::Kind kind) {
    size_t count = 0;
    for (const auto &node : scene.nodes)
        if (node.kind == kind)
            ++count;
    return count;
}
const Node *shapeAt(const Scene &scene, Rect rect, float tolerance = .06f) {
    for (const auto &node : scene.nodes)
        if (node.kind == Node::Kind::Rectangle && sameRect(node.rect, rect, tolerance))
            return &node;
    return nullptr;
}
const Node *shapeWith(const Scene &scene, Rect rect, Color color) {
    for (const auto &node : scene.nodes)
        if (node.kind == Node::Kind::Rectangle && sameRect(node.rect, rect) &&
            sameColor(node.color, color))
            return &node;
    return nullptr;
}
const Hit *hitFor(const Scene &scene, const std::string &id) {
    for (const auto &hit : scene.hits)
        if (hit.id == id)
            return &hit;
    return nullptr;
}
struct Fixture {
    Scene scene;
    kit::LegacyGlyphs glyphs;
    kit::Paint paint() {
        return {scene, glyphs};
    }
};
struct NoopServices final : Services {
    unsigned read(const std::string &, Operation, const Json &) override {
        return 0;
    }
    unsigned write(const std::string &, Operation, const Json &) override {
        return 0;
    }
    void cancel(const std::string &) override {}
};

void tokens() {
    check(sameColor(kit::color::ink, kit::rgb(0x0C0B0E)) &&
              sameColor(kit::color::focusFill, kit::rgb(0xF1EEF4)) &&
              sameColor(kit::alpha::outline, kit::rgb(0xF1EEF4, .12f)),
          "Colour tokens come from tokens.json");
    // Themes: the names the screens read follow the palette in use, and the look values with it.
    check(std::string(kit::themeId()) == "n-google-tv" && kit::look::pictures && !kit::look::ringFocus &&
              kit::look::wall == 1 && kit::look::restBrightness == 1 && kit::look::discover &&
              kit::look::homeTop == kit::layout::rowsTop,
          "The default theme is n-google-tv, with its pictures, wash and filled pill");
    check(kit::useTheme("n-oled-care") && std::string(kit::themeId()) == "n-oled-care" &&
              sameColor(kit::color::ink, kit::rgb(0x000000)) &&
              sameColor(kit::color::accent, kit::rgb(0x27B45E)) &&
              sameColor(kit::alpha::outline, kit::rgb(0xD9D9D9, 0)) && !kit::look::pictures &&
              kit::look::ringFocus && kit::look::wall == 0 && near(kit::look::restBrightness, .62f, 1e-6f) &&
              !kit::look::discover && kit::look::homeTop == 196,
          "n-oled-care is black, green, outline-free, with no pictures and a ring for focus");
    check(!kit::useTheme("n-nope") && !kit::useTheme("") &&
              std::string(kit::themeId()) == "n-oled-care",
          "An unknown theme changes nothing");
    check(kit::useTheme("n-google-tv") && sameColor(kit::color::ink, kit::rgb(0x0C0B0E)) &&
              kit::look::pictures,
          "A theme can be switched back");
    // Calm: no hue in any role but the warning's, its wall painted by the wallpaper alone, no brand colours.
    {
        check(kit::useTheme("n-calm") && kit::look::neutral && kit::look::undimmed && !kit::look::brand && kit::look::wall == 0 &&
                  kit::look::pictures && !kit::look::ringFocus && kit::look::ringGap == 5,
              "n-calm keeps its pictures, without a wash, brand colours or a ring for focus");
        const auto grey = [](const Color &color) { return near(color.r, color.g, .021f) && near(color.g, color.b, .021f); };
        check(sameColor(kit::color::ink, kit::rgb(0x000000)) && sameColor(kit::color::accent, kit::rgb(0xFFFFFF)) &&
                  sameColor(kit::color::onAccent, kit::rgb(0x000000)) && grey(kit::color::surface1) &&
                  grey(kit::color::surface2) && grey(kit::color::surface3) && grey(kit::color::onSurface2) &&
                  grey(kit::color::onSurface3) && grey(kit::color::pillRest) && grey(kit::color::navButton),
              "n-calm is black, grey and white");
        check(kit::look::floating && kit::look::soft && kit::look::grouped && kit::look::glide && kit::look::columns == 9 &&
                  near(kit::look::homeTop + kit::look::appH + kit::layout::appNameGap + kit::type::labelM.line, 852, 16) &&
                  kit::layout::capsuleTop + kit::layout::capsuleH <= kit::canvas::height - 48,
              "n-calm floats its tabs, with Home's row and its names clear above them and the TV's edge below");
        check(kit::useTheme("n-google-tv") && !kit::look::neutral && !kit::look::undimmed && kit::look::brand,
              "Back on the default theme, the brand colours return");
        check(!kit::look::floating && !kit::look::soft && !kit::look::grouped && !kit::look::glide && !kit::look::columns,
              "... and so does the layout of the other themes");
    }
    // Apple TV: a centred glass bar, landscape app tiles and its own radii. What a theme sets does not
    // stick: back on the default, the left-aligned bar, the circles and the radii return.
    {
        const std::vector<float> widths = {60, 40, 60};
        const auto defaultTabs = kit::geometry::tabRects(widths);
        const float defaultAvatar = kit::geometry::avatar().w, defaultRadius = kit::radius::md;
        const bool defaults = near(defaultTabs.front().x, kit::geometry::tabsLeft(), 1e-3f) &&
                              defaultAvatar == 80 && kit::geometry::appCircle(0, 0).w == 112 &&
                              kit::geometry::appCircle(0, 0).h == 112 && defaultRadius == 12;
        check(kit::useTheme("n-apple-tv") && sameColor(kit::color::accent, kit::rgb(0x27B45E)) &&
                  kit::look::barCentred && kit::look::liftFocus && kit::look::pictures &&
                  kit::look::discover && kit::radius::md == 18 && kit::radius::lg == 26,
              "n-apple-tv is green, centred, lifts focus, keeps pictures and the feed, and rounds corners");
        const auto tabs = kit::geometry::tabRects(widths);
        check(near(tabs.front().x + tabs.back().x + tabs.back().w, kit::canvas::width, 1e-3f) &&
                  tabs.front().y == 46 && tabs.front().h == 68 && kit::geometry::avatar().w == 68,
              "On a centred bar the tabs sit in the middle of the screen, 46 px from the top");
        const auto tile = kit::geometry::appCircle(0, 0);
        check(tile.w == 260 && tile.h == 156 && kit::look::appRadius == 18 &&
                  kit::look::rowPitch == 300,
              "An app is a 260x156 tile on a 300 px row pitch");
        check(kit::look::dock && kit::look::heroTop == 150 && kit::geometry::heroSource(true).y == 150 &&
                  kit::geometry::dotSlot(0, kit::layout::dotSlots, true).y == 666 &&
                  kit::geometry::heroSource().y == 226 && kit::geometry::dotSlot(0).y == 488 &&
                  kit::geometry::dockItemsY(0) == 770 &&
                  kit::geometry::dockItemsY(1) == 770 + 300 &&
                  kit::geometry::dockLabelY(1) == 770 + 300 - kit::layout::rowLabelH - kit::layout::rowLabelGap &&
                  kit::geometry::dockCapsule().w == 1840 && kit::geometry::dockCapsule().h == 264 &&
                  kit::geometry::dockCapsule().y == 770 - 54,
              "A dock rests its first row at 770 px on a 1840x264 capsule, with 300 px between rows, and the hero at the top of its own page only");
        check(near(kit::geometry::dockStackTarget(0), 0, 1e-3f) &&
                  near(kit::geometry::dockStackTarget(1), -660, 1e-3f) &&
                  near(kit::geometry::dockStackTarget(3), -(660 + 2 * 300), 1e-3f),
              "The page rises 660 px from the dock to the grid, then one row pitch per row");
        check(kit::useTheme("n-google-tv") && defaults && kit::radius::md == defaultRadius &&
                  near(kit::geometry::tabRects(widths).front().x, defaultTabs.front().x, 1e-3f) &&
                  kit::geometry::avatar().w == defaultAvatar && kit::look::rowPitch == 252 &&
                  !kit::look::barCentred && !kit::look::liftFocus && kit::look::appRadius < 0,
              "Back on the default theme, the left-aligned bar, the circles and the radii return");
        check(!kit::look::dock && kit::geometry::heroSource().y == 226 && kit::geometry::dotSlot(0).y == 488 &&
                  kit::useTheme("n-oled-care") && !kit::look::dock && kit::useTheme("n-google-tv"),
              "Only Apple TV has a dock: the hero and its dots keep their places on the others");
    }
    {
        bool same = kit::themeCount == kThemeChoiceCount;
        for (int i = 0; same && i < kit::themeCount; ++i)
            same = std::string(kit::themes[i].id) == kThemeChoices[i].id &&
                   std::string(kit::themes[i].name) == kThemeChoices[i].name;
        check(same && std::string(kThemeChoices[0].id) == kDefaultTheme,
              "The server's theme list and the client's palettes name the same themes");
    }
    // The drift: whole pixels inside the radii, never more than 3 px between two minutes, and an
    // orbit that does not close within a day. No radii, no drift.
    {
        bool whole = true, inside = true, slow = true, still = true;
        std::set<std::pair<int, int>> positions;
        kit::geometry::Drift before = kit::geometry::driftAt(0, 8, 6);
        for (int minute = 0; minute < 1440; ++minute) {
            const kit::geometry::Drift now = kit::geometry::driftAt(minute, 8, 6);
            whole = whole && now.x == std::round(now.x) && now.y == std::round(now.y);
            inside = inside && std::fabs(now.x) <= 8 && std::fabs(now.y) <= 6;
            slow = slow && std::fabs(now.x - before.x) <= 3 && std::fabs(now.y - before.y) <= 3;
            positions.insert({static_cast<int>(now.x), static_cast<int>(now.y)});
            still = still && kit::geometry::driftAt(minute, 0, 0).x == 0 &&
                    kit::geometry::driftAt(minute, 0, 0).y == 0;
            before = now;
        }
        check(whole && inside && slow, "The drift moves in whole pixels, within its radii, at most 3 px a minute");
        check(positions.size() >= 90, "The drift visits at least 90 different positions in a day");
        check(still, "A theme without drift radii does not drift");
    }
    check(kit::type::display.px == 72 && kit::type::display.line == 88 &&
              kit::type::display.weight == 400 && near(kit::type::display.tracking, -.01f, 1e-6f) &&
              kit::type::key.px == 32,
          "Type tokens keep size, line, weight and tracking");
    check(kit::motion::ms::page == 420 && kit::motion::ms::focus == 170 &&
              kit::motion::spring::row.stiffness == 230 &&
              near(kit::motion::spring::row.dampingRatio, .96f, 1e-6f) &&
              kit::motion::stagger::heroText[2] == 240 && kit::motion::ms::idleAfter == 30000 &&
              near(kit::motion::scale::card, 1.1f, 1e-6f) &&
              near(kit::motion::ease::out.x1, .23f, 1e-6f) && kit::motion::ease::linear.x2 == 1,
          "Motion tokens keep durations, springs, scales and curves");
    check(kit::elevation::focusRingWidth == 3 && kit::look::shadowDy == 22 &&
              kit::look::shadowBlur == 56 &&
              near(kit::look::shadowAlpha, .62f),
          "Elevation tokens keep the ring and the focus shadow");
}

// Milliseconds a spring takes to come to rest after a 100 px move.
double settleMs(kit::SpringTuning tuning, double *overshoot = nullptr) {
    Spring spring(kit::springParams(tuning), 0);
    spring.retarget(100);
    double peak = 0, elapsed = 0;
    while (!spring.settled() && elapsed < 3000) {
        spring.advance(1000.0 / 240);
        elapsed += 1000.0 / 240;
        peak = std::max(peak, spring.position() - 100);
    }
    if (overshoot)
        *overshoot = peak;
    return elapsed;
}

void motionTokens() {
    double overshoot = 0;
    check(settleMs(kit::motion::spring::row, &overshoot) < 600 && overshoot < 1,
          "The row spring settles within 600 ms without visible overshoot");
    check(settleMs(kit::motion::spring::page, &overshoot) < 800 && overshoot < .01,
          "The page spring is critically damped and settles within 800 ms");
    check(settleMs(kit::motion::spring::pillLead) < 400 &&
              settleMs(kit::motion::spring::pillTrail) < 550,
          "Both pill edges settle within about half a second");
    Easing out = kit::easing(kit::motion::ease::out),
           linear = kit::easing(kit::motion::ease::linear);
    check(out(.5) > .85 && out(0) == 0 && near(static_cast<float>(out(1)), 1, 1e-4f) &&
              linear(.3) == .3 && kit::easing(kit::motion::ease::inOut)(.1) < .05 &&
              kit::easing(kit::motion::ease::inOut)(.9) > .95,
          "Easing tokens become the engine's curves: strong ease-out, slow-at-both-ends in-out, "
          "linear");
}

void focusMath() {
    namespace focus = kit::focus;
    check(focus::scaleAt(1.1f, 0) == 1 && near(focus::scaleAt(1.1f, 1), 1.1f, 1e-6f) &&
              near(focus::scaleAt(1.1f, .5f), 1.05f, 1e-6f) &&
              near(focus::scaleAt(1.1f, 3), 1.1f, 1e-6f) && focus::scaleAt(1.1f, -1) == 1,
          "Focus scale interpolates between rest and the token and clamps");

    Rect card = kit::geometry::card(0, 0);
    Rect lifted = focus::scaledAbout(card, 1.1f);
    check(near(lifted.w, 300 * 1.1f) && near(lifted.h, 169 * 1.1f) &&
              near(lifted.x + lifted.w / 2, card.x + card.w / 2) &&
              near(lifted.y + lifted.h / 2, card.y + card.h / 2),
          "A focused card grows 10% about its centre");
    Rect row = kit::geometry::settingsRow(0);
    Rect pushed = focus::scaledAbout(row, 1.02f, focus::leftCentre);
    check(near(pushed.x, row.x) && near(pushed.w, 840 * 1.02f) &&
              near(pushed.y + pushed.h / 2, row.y + row.h / 2),
          "A settings row grows 2% about its left-centre");

    focus::Look rest = focus::lookAt(card, kit::motion::scale::card, 0);
    check(sameRect(rest.rect, card) && rest.ringAlpha == 0 && rest.shadowAlpha == 0 &&
              rest.ringWidth == kit::elevation::focusRingWidth,
          "An unfocused card has no ring and no shadow");
    focus::Look half = focus::lookAt(card, kit::motion::scale::card, .5f);
    check(near(half.ringAlpha, .5f) && near(half.shadowAlpha, .31f) && half.shadowDy == 22 &&
              half.shadowBlur == 56 && near(half.scale, 1.05f, 1e-6f),
          "Ring and shadow fade with focus; their shape does not change");
    focus::Look full = focus::lookAt(card, kit::motion::scale::card, 1);
    check(near(full.shadowAlpha, .62f) && sameRect(full.rect, lifted),
          "Full focus is the 10% lift with the .62 shadow");

    check(sameColor(focus::inkAt(kit::color::onSurface2, kit::color::onFocus, 0),
                    kit::color::onSurface2) &&
              sameColor(focus::inkAt(kit::color::onSurface2, kit::color::onFocus, 1),
                        kit::color::onFocus),
          "Ink cross-fades from rest to focused");
    check(focus::labelRise(0) == -4 && focus::labelRise(1) == 0 &&
              near(focus::dimmedRowAlpha(1), .5f, 1e-6f) && focus::dimmedRowAlpha(0) == 1,
          "The app name rises 4 px; other rows dim to 50%");
    check(near(focus::keyScale(1, 0), 1.1f, 1e-6f) && near(focus::keyScale(1, 1), .94f, 1e-6f) &&
              near(focus::keyScale(0, 1), .94f, 1e-6f) && focus::keyScale(0, 0) == 1,
          "A key press dips to .94 from wherever focus left it");
}

void geometryAgainstMetrics() {
    namespace geometry = kit::geometry;
    namespace home = kit::metrics::home;
    check(sameRect(geometry::avatar(), home::avatar) &&
              sameRect(geometry::settingsButton(), home::gear) &&
              sameRect(geometry::clock(), home::clock),
          "The top bar's avatar, settings button and clock sit where the prototype put them");
    std::vector<Rect> tabs =
        geometry::tabRects({home::tabHome.w - 64, home::tabApps.w - 64, home::tabLive.w - 64});
    // The prototype's widths are rounded to 0.1 each, so positions drift by up to 0.1.
    check(sameRect(tabs[0], home::tabHome, .15f) && sameRect(tabs[1], home::tabApps, .15f) &&
              sameRect(tabs[2], home::tabLive, .15f),
          "Tabs touch, each its text plus 32 px on both sides");
    check(sameRect(geometry::pill(tabs[1].x, tabs[1].x + tabs[1].w), home::tabApps, .15f) &&
              sameRect(geometry::pill(tabs[0].x, tabs[2].x + tabs[2].w),
                       {home::tabHome.x, 60, home::tabHome.w + home::tabApps.w + home::tabLive.w, 72},
                       .15f),
          "The pill spans its two edges at the bar height");
    check(sameRect(geometry::heroSource(), home::heroMeta) &&
              sameRect(geometry::heroTitle(), home::heroTitle) &&
              sameRect(geometry::heroSubtitle(), home::heroSubtitle),
          "The hero text block stacks source, title and subtitle");
    check(sameRect(geometry::dotSlot(0), home::dotSlot1) &&
              near(geometry::dotSlot(5).x + geometry::dotSlot(5).w, 1840) &&
              sameRect({geometry::dotSlot(0).x, 488, 6 * 28, 20}, home::dots6Slots),
          "Six pagination slots end at the right margin");
    check(sameRect(geometry::rowLabel(0), home::row1Label) &&
              sameRect(geometry::rowLabel(1), home::row2Label) &&
              sameRect(geometry::rowLabel(2), home::row3Label),
          "Row labels sit 252 px apart");
    check(sameRect(geometry::card(0, 0), home::card1) &&
              sameRect(geometry::card(0, 1), home::card2) &&
              near(geometry::card(0, 1).x - geometry::card(0, 0).x, 324),
          "Poster cards are 300x169 at a 324 px pitch");
    check(sameRect(geometry::appCircle(1, 0), home::app1) &&
              sameRect(geometry::appCircle(1, 1), home::app2),
          "App circles are 112 px at a 140 px pitch");
    check(sameRect(geometry::inputTile(2, 0), home::input1), "Input tiles sit in the third row");

    namespace apps = kit::metrics::apps;
    check(sameRect(geometry::appTile(0), apps::tile1) &&
              sameRect(geometry::appTile(1), apps::tile2) &&
              sameRect(geometry::appTile(6), apps::tile7Row2) &&
              near(geometry::appTile(0).y, kit::layout::appsTop),
          "The Apps grid has no page head: six 156 px circles per row at a 293 x 240 pitch from y 160");

    namespace live = kit::metrics::live;
    check(sameRect(geometry::statCard(0), live::stat1) &&
              sameRect(geometry::statCard(1), live::stat2) &&
              sameRect(geometry::statCard(4), live::stat5Row2),
          "Live stat cards are 422x292 in four columns");

    namespace settings = kit::metrics::settings;
    check(sameRect(geometry::settingsViewport(), settings::listViewport) &&
              sameRect(geometry::settingsRow(0), settings::row1) &&
              sameRect(geometry::settingsRow(1), settings::row2) &&
              sameRect(geometry::detailPanel(), settings::detailPanel),
          "Settings rows are 840x84 at a 92 px pitch beside the detail panel");

    namespace setup = kit::metrics::setup;
    std::vector<std::string> digits(10, "1"), shiftRow = {"shift", "z", "delete"},
                                              lastRow = {"space", "done"};
    check(sameRect(geometry::keyRow(944, 340, 0, digits)[0], setup::key1) &&
              sameRect(geometry::keyRow(944, 340, 3, shiftRow)[0], setup::shiftKey) &&
              sameRect(geometry::keyRow(944, 340, 4, lastRow)[0], setup::spaceKey) &&
              sameRect(geometry::keyRow(944, 340, 4, lastRow)[1], setup::doneKey),
          "Keys are 80x74 with a 10 px gap; shift, space and done are wider");
}

void scrolling() {
    namespace geometry = kit::geometry;
    check(geometry::rowScrollTarget(0, 20, 224, 24) == 0 &&
              geometry::rowScrollTarget(3, 20, 224, 24) == 0 &&
              near(geometry::rowScrollTarget(4, 20, 224, 24), -248) &&
              near(geometry::rowScrollTarget(10, 20, 224, 24), -7 * 248),
          "A row holds still until focus passes the 4th item, then follows it");
    float lastEnd = 20 * 248 - 24 - 1760;
    check(near(geometry::rowScrollTarget(19, 20, 224, 24), -lastEnd) &&
              geometry::rowScrollTarget(5, 6, 224, 24) == 0,
          "A row stops at its end and a short row never scrolls");
    check(geometry::stackTarget(0) == 0 && geometry::stackTarget(-1) == 0 &&
              geometry::stackTarget(2) == -504,
          "The stack snaps one row pitch per content row");
    kit::geometry::HeroParallax none = geometry::heroParallax(0),
                                gone = geometry::heroParallax(-252),
                                mid = geometry::heroParallax(-126);
    check(none.textAlpha == 1 && none.scrimOpacity == 0 && near(gone.textY, -126) &&
              gone.textAlpha == 0 && near(gone.artY, -30.24f) && near(gone.scrimOpacity, .84f) &&
              near(mid.textAlpha, 1 - 126.0f / 150) && near(mid.scrimOpacity, .42f),
          "Hero parallax follows the stack offset");
    check(geometry::settingsScrollTarget(0, 12) == 0 &&
              geometry::settingsScrollTarget(3, 12) == 0 &&
              near(geometry::settingsScrollTarget(5, 12), -184) &&
              near(geometry::settingsScrollTarget(11, 12), -(12 * 92 + 16 - 756)) &&
              geometry::settingsScrollTarget(7, 4) == 0,
          "The settings list follows focus and stops at its end");
}

void cards() {
    Fixture rest;
    kit::PosterCard poster;
    poster.rest = kit::geometry::card(0, 0);
    poster.id = "card:0";
    poster.title = "Glass Season";
    poster.image = "image:one";
    kit::card(rest.paint(), poster);
    const Hit *hit = hitFor(rest.scene, "card:0");
    check(hit && sameRect(hit->rect, {80, 608, 300, 169}), "A card at rest is 300x169 at 1080p");
    const Node &base = rest.scene.nodes[0];
    check(base.kind == Node::Kind::Rectangle && base.radius == 12 &&
              sameColor(base.color, kit::color::surface2) && base.ring.outer == 0 &&
              base.shadow.color.a == 0 && base.group.identity(),
          "An unfocused card has no ring, shadow or scale");
    check(textAt(rest.scene, "Glass Season") &&
              sameRect(textAt(rest.scene, "Glass Season")->rect, {96, 727, 268, 40}),
          "The title sits 16 px in and 10 px above the bottom edge");

    Fixture lifted;
    poster.focus = 1;
    kit::card(lifted.paint(), poster);
    const Node &focused = lifted.scene.nodes[0];
    check(near(focused.group.sx, 1.1f, 1e-5f) && near(focused.group.sy, 1.1f, 1e-5f) &&
              sameRect(focused.group.apply(focused.rect), {65, 599.55f, 330, 185.9f}) &&
              near(focused.ring.outer, 3) && sameColor(focused.ring.color, kit::rgb(0xF1EEF4)) &&
              focused.shadow.dy == 22 && focused.shadow.blur == 56 &&
              near(focused.shadow.color.a, .62f) &&
              sameRect(hitFor(lifted.scene, "card:0")->rect, {65, 599.55f, 330, 185.9f}),
          "A focused card scales 1.1 about its centre and gains the ring and shadow");

    Fixture after;
    kit::card(after.paint(), poster);
    after.scene.shape({0, 0, 1, 1}, kit::color::ink);
    check(after.scene.nodes.back().group.identity() && after.scene.nodes.back().groupOpacity == 1,
          "A component leaves no transform or opacity pushed");

    Fixture entering;
    poster.focus = 0;
    poster.enter = {.5f, 28};
    kit::card(entering.paint(), poster);
    check(near(entering.scene.nodes[0].groupOpacity, .5f) && entering.scene.nodes[0].group.ty == 28,
          "An entering card carries its fade and rise");
    Fixture hidden, away;
    poster.enter = {0, 28};
    kit::card(hidden.paint(), poster);
    poster.enter = {};
    poster.rest.x = 4000;
    kit::card(away.paint(), poster);
    check(hidden.scene.nodes.empty() && hidden.scene.hits.empty() && away.scene.nodes.empty(),
          "A card that has not entered or is off the canvas draws nothing");

    // A row of 40 cards only draws the ones on the canvas.
    Fixture longRow;
    for (int i = 0; i < 40; ++i) {
        kit::PosterCard item;
        item.rest = kit::geometry::card(0, i);
        item.id = "card:" + std::to_string(i);
        kit::card(longRow.paint(), item);
    }
    check(longRow.scene.hits.size() == 7,
          "Seven 300 px cards fit the 1920 px canvas; the rest are culled");
}

void circlesAndTiles() {
    Fixture circle;
    kit::AppCircle app;
    app.rest = kit::geometry::appCircle(1, 0);
    app.id = "app:0";
    app.name = "Netflix";
    app.icon = "play";
    app.color = kit::rgb(0xE50914);
    kit::appCircle(circle.paint(), app);
    const Node &disc = circle.scene.nodes[0];
    check(sameRect(disc.rect, {80, 860, 112, 112}) && disc.radius == 56 &&
              disc.gradient.stops == 3 && disc.gradient.angle == 145 && disc.gradient.at[2] == 1 &&
              !textAt(circle.scene, "Netflix") && circle.scene.nodes.size() == 2,
          "An app circle is a 112 px disc with a 145 degree gradient and no name at rest");
    Fixture named;
    app.focus = 1;
    kit::appCircle(named.paint(), app);
    check(near(named.scene.nodes[0].group.sx, 1.1f, 1e-5f) && textAt(named.scene, "Netflix") &&
              sameRect(textAt(named.scene, "Netflix")->rect, {28, 984, 216, 32}),
          "A focused app circle grows 10% and shows its name 124 px below its top");
    Fixture half;
    app.focus = .5f;
    kit::appCircle(half.paint(), app);
    check(near(textAt(half.scene, "Netflix")->color.a, .5f) &&
              near(textAt(half.scene, "Netflix")->rect.y, 984 - 2),
          "The name fades in while rising 4 px");
    Fixture always;
    app.focus = 0;
    app.named = true;
    kit::appCircle(always.paint(), app);
    check(textAt(always.scene, "Netflix") && near(textAt(always.scene, "Netflix")->rect.y, 984) &&
              sameColor(textAt(always.scene, "Netflix")->color, kit::color::onSurface2),
          "A named circle keeps its name at rest, in the secondary ink");
    // With art, the fill is a backing for the picture that follows: pulled in by 1.5 px so the
    // picture's anti-aliased rim is not tinted by the app's colour, and hidden once an opaque
    // picture is on show. The focus ring and shadow stay with the circle, full size.
    Fixture art;
    app.image = "app:netflix";
    kit::appCircle(art.paint(), app);
    check(art.scene.nodes[0].backing && sameRect(art.scene.nodes[0].rect, {81.5f, 861.5f, 109, 109}) &&
              art.scene.nodes[0].radius == 54.5f && art.scene.nodes[1].kind == Node::Kind::Image &&
              art.scene.nodes[1].value == "app:netflix" &&
              sameRect(art.scene.nodes[1].rect, {80, 860, 112, 112}),
          "An app circle's fill is a backing that stops short of its picture's edge");
    Fixture artFocused;
    app.focus = 1;
    kit::appCircle(artFocused.paint(), app);
    check(!artFocused.scene.nodes[0].backing && artFocused.scene.nodes[0].ring.outer > 0 &&
              sameRect(artFocused.scene.nodes[0].rect, {80, 860, 112, 112}) &&
              artFocused.scene.nodes[1].backing,
          "The focus ring is on the full circle, under the backing");
    app.focus = 0;
    app.image.clear();

    Fixture input;
    kit::InputTile tile;
    tile.rest = kit::geometry::inputTile(2, 0);
    tile.id = "input:1";
    tile.name = "HDMI 1";
    tile.sub = "Game Console";
    tile.live = true;
    tile.unused = true;
    kit::inputTile(input.paint(), tile);
    check(sameRect(input.scene.nodes[0].rect, {80, 1112, 300, 169}) &&
              sameColor(input.scene.nodes[0].color, kit::color::surface2) &&
              near(input.scene.nodes[0].ring.inner, 1) &&
              near(input.scene.nodes[0].groupOpacity, .62f) && textAt(input.scene, "HDMI 1") &&
              textAt(input.scene, "Game Console") &&
              shapeAt(input.scene, {80 + 300 - 26, 1128, 10, 10}),
          "An unused input tile is 62% opaque with its outline, names and a live dot 16 px from "
          "the corner");

    Fixture appTile;
    kit::AppTile gridTile;
    gridTile.rest = kit::geometry::banner(7);
    gridTile.id = "tile:7";
    gridTile.name = "Plex";
    gridTile.icon = "play";
    kit::appTile(appTile.paint(), gridTile);
    check(sameRect(appTile.scene.nodes[0].rect, {376, 471, 272, 153}) &&
              appTile.scene.nodes[0].gradient.angle == 150 && textAt(appTile.scene, "Plex") &&
              sameRect(textAt(appTile.scene, "Plex")->rect, {396, 471 + 153 - 20 - 40, 232, 40}),
          "An app tile is 272x153 with a 150 degree gradient and its name at the bottom left");

    // A banner tile (the Apps tab) is one flat colour with no name on it and the glyph in the middle;
    // a light colour takes dark ink.
    Fixture banner;
    kit::AppTile bannerTile = gridTile;
    bannerTile.centred = true;
    bannerTile.color = kit::rgb(0xFFFFFF);
    kit::appTile(banner.paint(), bannerTile);
    check(banner.scene.nodes[0].gradient.stops == 0 && !textAt(banner.scene, "Plex") &&
              sameRect(banner.scene.nodes[0].rect, {376, 471, 272, 153}) &&
              hitFor(banner.scene, "tile:7"),
          "A banner tile is one flat colour with no name on it");
}

void barAndHero() {
    Fixture bar;
    kit::TopBar top;
    top.avatarInitial = "I";
    top.tabs = {"Home", "Apps", "Live"};
    top.selected = 0;
    top.clock = "10:11";
    std::vector<Rect> tabs = kit::tabRects(bar.glyphs, top.tabs);
    top.pillLeft = tabs[0].x;
    top.pillRight = tabs[0].x + tabs[0].w;
    kit::topBar(bar.paint(), top);
    check(hitFor(bar.scene, "nav:avatar") && hitFor(bar.scene, "nav:tab:0") &&
              hitFor(bar.scene, "nav:tab:2") && hitFor(bar.scene, "nav:settings") &&
              sameRect(hitFor(bar.scene, "nav:settings")->rect, kit::metrics::home::gear) &&
              sameRect(hitFor(bar.scene, "nav:avatar")->rect, kit::metrics::home::avatar),
          "The top bar offers the avatar, each tab and the settings button");
    const Node *pill = &bar.scene.nodes[0];
    check(sameRect(pill->rect, {tabs[0].x, 60, tabs[0].w, 72}) && pill->radius == 36 &&
              sameColor(pill->color, kit::color::focusFill),
          "The pill is the light focus fill on the selected tab");
    check(textAt(bar.scene, "10:11") &&
              sameRect(textAt(bar.scene, "10:11")->rect, kit::metrics::home::clock) &&
              textAt(bar.scene, "10:11")->align == Node::Align::Right &&
              textAt(bar.scene, "Native Tv") &&
              sameRect(textAt(bar.scene, "Native Tv")->rect, kit::metrics::home::brand) &&
              sameColor(textAt(bar.scene, "Home")->color, kit::color::onFocus) &&
              sameColor(textAt(bar.scene, "Apps")->color, kit::color::onSurface2),
          "The clock is right-aligned before the brand name at the margin; the selected tab reads dark on the pill");
    Fixture hot;
    top.avatarFocus = 1;
    kit::topBar(hot.paint(), top);
    check(near(hot.scene.nodes[1].group.sx, 1.12f, 1e-5f), "A focused round button grows 12%");
    Fixture gone;
    top.pillAlpha = 0;
    kit::topBar(gone.paint(), top);
    check(!shapeAt(gone.scene, {tabs[0].x, 60, tabs[0].w, 72}),
          "The pill is not drawn while Settings owns the page");

    Fixture settingsOn;
    kit::TopBar onSettings;
    onSettings.tabs = {"Home"};
    onSettings.selected = -1;
    onSettings.settingsSelected = true;
    kit::topBar(settingsOn.paint(), onSettings);
    check(shapeAt(settingsOn.scene, kit::metrics::home::gear) &&
              sameColor(shapeAt(settingsOn.scene, kit::metrics::home::gear)->color,
                        kit::alpha::accentDim),
          "The settings button takes the accent fill when it is the page");

    Fixture wall;
    kit::Hero hero;
    hero.slot[0].image = "art:1";
    hero.slot[0].opacity = 1;
    hero.slot[0].kenBurns = 1;
    hero.source = "Harbor Originals";
    hero.title = "Harbor Lights";
    hero.facts = "2021 · 7.2 · 98 min";
    hero.description = "A ferry pilot and a lighthouse keeper";
    kit::hero(wall.paint(), hero);
    const Node *title = textAt(wall.scene, "Harbor Lights");
    check(title && sameRect(title->rect, kit::metrics::home::heroTitle) &&
              sameRect(textAt(wall.scene, "Harbor Originals")->rect, {124, 226, 1356, 40}) &&
              textAt(wall.scene, "2021 · 7.2 · 98 min") &&
              near(textAt(wall.scene, "2021 · 7.2 · 98 min")->rect.x, 80) &&
              near(textAt(wall.scene, "2021 · 7.2 · 98 min")->rect.y, 370) &&
              near(textAt(wall.scene, "A ferry pilot and a lighthouse keeper")->rect.y, 422) &&
              shapeAt(wall.scene, {80, 226 + 4, 32, 32}),
          "The hero text block sits where the design puts it: source, title, facts, description");
    namespace home = kit::metrics::home;
    check(near(kit::geometry::heroSubtitle().y + kit::geometry::heroSubtitle().h -
                   kit::geometry::heroSource().y,
               home::heroSubtitle.y + home::heroSubtitle.h - home::heroMeta.y) &&
              near(home::heroSubtitle.y + home::heroSubtitle.h - home::heroMeta.y, 184),
          "The hero text block is 184 px tall, from the source row to the facts");
    const Node *art = nullptr;
    for (const auto &node : wall.scene.nodes)
        if (node.kind == Node::Kind::Image && node.value == "art:1")
            art = &node;
    check(art && art->value == "art:1" && sameRect(art->rect, {0, 0, 1920, 1080}) &&
              near(art->group.sx, 1.09f, 1e-5f) &&
              near(art->group.tx, 1344 * (1 - 1.09f) - 18, .01f) &&
              near(art->group.ty, 540 * (1 - 1.09f) - 6, .01f) && art->clipped,
          "The art covers the canvas and pushes in 9% about (70%, 50%), clipped to the screen");
    size_t gradients = 0;
    for (const auto &node : wall.scene.nodes)
        if (node.gradient.stops == 4)
            ++gradients;
    check(gradients == 1, "The bottom scrim has four stops (.97, .78, .30, 0)");

    Fixture scrolled;
    hero.stackY = -252;
    kit::hero(scrolled.paint(), hero);
    check(!textAt(scrolled.scene, "Harbor Lights") &&
              near(scrolled.scene.nodes.back().color.a, .86f * .84f, .001f),
          "Scrolled a full row the hero text is gone and the veil is up");
    Fixture mid;
    hero.stackY = -75;
    kit::heroText(mid.paint(), hero);
    check(near(textAt(mid.scene, "Harbor Lights")->group.ty, -37.5f) &&
              near(textAt(mid.scene, "Harbor Lights")->groupOpacity, .5f),
          "Halfway through the 150 px fade the title has moved by half the offset");

    Fixture dots;
    kit::Pagination pager;
    pager.count = 6;
    pager.current = {1, 0, 0, 0, 0, 0};
    pager.progress = .5f;
    kit::pagination(dots.paint(), pager);
    check(dots.scene.nodes.size() == 5 + 2 && shapeAt(dots.scene, {1672, 494, 28, 8}) &&
              shapeAt(dots.scene, {1672, 494, 14, 8}) &&
              shapeAt(dots.scene, {1700 + 10, 494, 8, 8}) &&
              near(shapeAt(dots.scene, {1700 + 10, 494, 8, 8})->color.a, .38f),
          "Pagination draws a 28 px track filled to half and five 8 px dots at 38%");
    check(kit::heroProgress(0) == 0 && near(kit::heroProgress(4500), .5f) &&
              kit::heroProgress(20000) == 1,
          "Hero progress runs over the 9 s slide");
}

void rows() {
    Fixture dimmed;
    kit::Row row;
    row.index = 1;
    row.label = "Your apps";
    row.dim = 1;
    kit::row(dimmed.paint(), row);
    check(sameRect(textAt(dimmed.scene, "Your apps")->rect, kit::metrics::home::row2Label) &&
              near(textAt(dimmed.scene, "Your apps")->color.a, .5f),
          "A row label sits 252 px per row down and dims to 50% when focus is elsewhere");
    row.scrollX = -324;
    Rect third = kit::rowItem(row, 3, 300, 24);
    check(near(third.x, 80 + 3 * 324 - 324) && near(third.y, 860),
          "Row items follow the row's scroll offset");
}

void statsAndSettings() {
    Fixture stat;
    kit::StatCard card;
    card.rest = kit::geometry::statCard(1);
    card.id = "stat:1";
    card.icon = "memory";
    card.label = "Memory";
    card.value = "1.7";
    card.unit = "of 2.9 GB";
    card.caption = "Swap off";
    card.bar = .5f;
    kit::statCard(stat.paint(), card);
    check(sameRect(stat.scene.nodes[0].rect, kit::metrics::live::stat2) &&
              stat.scene.nodes[0].radius == 20 && near(stat.scene.nodes[0].ring.inner, 1) &&
              sameRect(textAt(stat.scene, "1.7")->rect, {554, 412, 366, 72}) &&
              sameRect(textAt(stat.scene, "Swap off")->rect, kit::metrics::live::caption) &&
              textAt(stat.scene, "of 2.9 GB") && textAt(stat.scene, "Memory"),
          "A stat card is 422x292 with its value, caption and unit at the measured offsets");
    check(
        shapeAt(stat.scene, kit::metrics::live::bar) &&
            sameColor(shapeAt(stat.scene, kit::metrics::live::bar)->color, kit::color::surface3) &&
            shapeWith(stat.scene, {554, 576, 183, 8}, kit::color::accent),
        "The bar is an 8 px track with an accent fill to the fraction");
    check(shapeWith(stat.scene, {554, 346, 44, 44}, kit::color::surface3),
          "The icon well is 44 px at (28, 26)");
    Fixture hot;
    card.warn = true;
    card.bar = 1;
    kit::statCard(hot.paint(), card);
    check(sameColor(shapeAt(hot.scene, kit::metrics::live::bar)->color, kit::color::surface3) &&
              shapeWith(hot.scene, {554, 576, 366, 8}, kit::color::warn),
          "A warm bar turns the warn colour");
    Fixture days;
    card.bar = -1;
    card.days.assign(14, true);
    card.days[6] = false;
    kit::statCard(days.paint(), card);
    int grey = 0, up = 0;
    for (const auto &node : days.scene.nodes) {
        if (node.rect.h == 36 && node.radius == 4)
            ++(sameColor(node.color, kit::color::surface3) ? grey : up);
    }
    check(grey == 1 && up == 13, "The uptime strip has 14 days with one grey gap");
    Fixture spark;
    card.days.clear();
    for (int i = 0; i < 30; ++i)
        card.spark.push_back(.5f + .4f * std::sin(i * .5f));
    kit::statCard(spark.paint(), card);
    size_t columns = 0;
    for (const auto &node : spark.scene.nodes)
        if (node.rect.w == 6 && node.radius == 1.5f)
            ++columns;
    check(columns == 61, "The sparkline is drawn as 61 six-pixel columns");

    Fixture row;
    kit::SettingsRow setting;
    setting.rest = kit::geometry::settingsRow(1);
    setting.id = "setting:1";
    setting.icon = "display";
    setting.title = "Picture mode";
    setting.value = "Cinema";
    kit::settingsRow(row.paint(), setting);
    check(sameRect(row.scene.nodes[0].rect, kit::metrics::settings::row2) &&
              sameColor(row.scene.nodes[0].color, kit::color::surface1) &&
              shapeAt(row.scene, {98, 388 + 18, 48, 48}) &&
              sameRect(textAt(row.scene, "Picture mode")->rect, {166, 410, 420, 40}) &&
              textAt(row.scene, "Cinema")->align == Node::Align::Right &&
              near(textAt(row.scene, "Cinema")->rect.x + textAt(row.scene, "Cinema")->rect.w, 892),
          "A settings row is 840x84 with its well, title and right-aligned value");
    Fixture focused;
    setting.focus = 1;
    kit::settingsRow(focused.paint(), setting);
    check(near(focused.scene.nodes[0].group.sx, 1.02f, 1e-5f) &&
              near(focused.scene.nodes[0].group.tx, 80 - 80 * 1.02f, .01f) &&
              sameColor(textAt(focused.scene, "Picture mode")->color, kit::color::onFocus) &&
              sameColor(focused.scene.nodes[1].color, kit::color::focusFill),
          "A focused row grows 2% from its left edge and turns to the focus fill");
    Fixture toggled;
    setting.focus = 0;
    setting.toggle = true;
    setting.on = 1;
    kit::settingsRow(toggled.paint(), setting);
    check(shapeWith(toggled.scene, {824, 411, 68, 38}, kit::color::accent) &&
              shapeAt(toggled.scene, kit::focus::scaledAbout({824 + 36, 411 + 6, 26, 26}, 1.18f)) &&
              !textAt(toggled.scene, "Cinema"),
          "A toggle row shows the 68x38 switch with its knob at +36 grown 18%");
    Fixture off;
    kit::toggle(off.paint(), {824, 595, 68, 38}, 0);
    check(near(off.scene.nodes[0].ring.inner, 3) &&
              sameColor(off.scene.nodes[0].ring.color, kit::color::onSurface3) &&
              shapeAt(off.scene, {830, 601, 26, 26}) && off.scene.nodes.size() == 2,
          "An off toggle is a 3 px ring with the knob at +6");

    Fixture panel;
    kit::DetailPanel detail;
    detail.icon = "display";
    detail.title = "Picture mode";
    detail.body = "Choose how the screen looks.";
    detail.action = "Change";
    detail.chips = {"Cinema", "Game"};
    kit::detailPanel(panel.paint(), detail);
    check(sameRect(panel.scene.nodes[0].rect, kit::metrics::settings::detailPanel) &&
              panel.scene.nodes[0].radius == 28 &&
              shapeAt(panel.scene, kit::metrics::settings::panelIcon) &&
              sameRect(textAt(panel.scene, "Picture mode")->rect,
                       kit::metrics::settings::panelTitle) &&
              near(textAt(panel.scene, "Choose how the screen looks.")->rect.y,
                   kit::metrics::settings::panelText.y) &&
              textAt(panel.scene, "Cinema") && textAt(panel.scene, "Change") &&
              textAt(panel.scene, "OK"),
          "The detail panel lays out well, title, body, chips and hint like the prototype");
}

void loading() {
    // The loading indicator is a few dozen dots and a label, centred in its area and turning.
    kit::Loading loading;
    loading.area = {640, 288, 1200, 740};
    loading.label = "Loading...";
    Fixture start, turned, hidden;
    kit::loadingIndicator(start.paint(), loading);
    loading.phase = .25f;
    kit::loadingIndicator(turned.paint(), loading);
    loading.enter = {0, 0};
    kit::loadingIndicator(hidden.paint(), loading);
    size_t dots = countKind(start.scene, Node::Kind::Rectangle);
    check(dots >= 16 && dots <= 40 && start.scene.nodes.size() <= 41 &&
              turned.scene.nodes.size() == start.scene.nodes.size(),
          "The loading indicator is under forty nodes and needs no layer");
    float centreX = 0, centreY = 0, farthest = 0;
    for (const auto &node : start.scene.nodes)
        if (node.kind == Node::Kind::Rectangle) {
            centreX += node.rect.x + node.rect.w / 2;
            centreY += node.rect.y + node.rect.h / 2;
        }
    centreX /= static_cast<float>(dots);
    centreY /= static_cast<float>(dots);
    for (const auto &node : start.scene.nodes)
        if (node.kind == Node::Kind::Rectangle)
            farthest = std::max(farthest, std::fabs(node.rect.x + node.rect.w / 2 - 1240) +
                                              std::fabs(node.rect.y + node.rect.h / 2 - 636));
    check(textNode(start.scene, "Loading...") &&
              textNode(start.scene, "Loading...")->rect.y > 636 && farthest < 80 &&
              std::fabs(centreX - 1240) < 40 && std::fabs(centreY - 636) < 40,
          "The loading indicator sits in the middle of its area with the label under it");
    bool moved = false;
    for (size_t i = 0; i < start.scene.nodes.size() && i < turned.scene.nodes.size(); ++i)
        if (start.scene.nodes[i].kind == Node::Kind::Rectangle &&
            !near(start.scene.nodes[i].rect.x, turned.scene.nodes[i].rect.x, .5f))
            moved = true;
    check(moved, "The loading indicator's arc moves with the phase");
    check(hidden.scene.nodes.empty(), "A loading indicator that has not entered draws nothing");
}

void galleries() {
    // Every designed screen emits a bounded number of nodes, stays balanced and is reachable
    // from `--screen kit:<name>`.
    NoopServices services;
    for (const char *name : {"home", "apps", "live", "settings", "setup"}) {
        Scene scene;
        check(kit::designGallery(scene, name) && scene.nodes.size() > 30 &&
                  scene.nodes.size() < 700 && !scene.hits.empty(),
              "Each designed screen has a bounded frame of nodes");
        scene.shape({0, 0, 1, 1}, kit::color::ink);
        check(scene.nodes.back().group.identity() && scene.nodes.back().groupOpacity == 1 &&
                  !scene.nodes.back().clipped,
              "A designed screen leaves no group state pushed");
        Application app(services, std::string("kit:") + name);
        check(app.screenName() == std::string("kit:") + name && app.scene().nodes.size() > 30,
              "The application shows a designed screen by name");
        std::printf("kit:%s %zu nodes, %zu hits\n", name, scene.nodes.size() - 1,
                    scene.hits.size());
    }
    Scene unknown;
    check(!kit::designGallery(unknown, "nothing") && unknown.nodes.empty(),
          "An unknown screen name draws nothing");
}

void realGlyphs() {
    // The same components over the real atlas: text becomes glyph runs, icons atlas masks,
    // and measured tab widths land within a pixel or two of the prototype's DOM.
    std::string assets = NATIVETV_ASSETS;
    GlyphAtlas atlas(nullptr, assets + "/fonts");
    check(atlas.ok(), "The Google Sans Flex cuts load");
    TextRuns runs(atlas);
    IconAtlas icons(nullptr, assets + "/icons");
    kit::RunGlyphs glyphs(runs, atlas, icons);
    namespace home = kit::metrics::home;
    std::vector<Rect> tabs = kit::tabRects(glyphs, {"Home", "Apps", "Live"});
    check(sameRect(tabs[0], home::tabHome, 2) && sameRect(tabs[1], home::tabApps, 3) &&
              sameRect(tabs[2], home::tabLive, 4),
          "Google Sans Flex tab widths match the prototype's measured tabs");

    runs.beginFrame();
    Scene scene;
    kit::Paint paint{scene, glyphs};
    kit::PosterCard poster;
    poster.rest = kit::geometry::card(0, 0);
    poster.id = "card:0";
    poster.title = "Glass Season";
    kit::card(paint, poster);
    kit::AppCircle circle;
    circle.rest = kit::geometry::appCircle(1, 0);
    circle.icon = "play";
    kit::appCircle(paint, circle);
    check(countKind(scene, Node::Kind::Run) == 1 && countKind(scene, Node::Kind::Mask) == 1 &&
              countKind(scene, Node::Kind::Text) == 0,
          "Text and icons become glyph runs and atlas masks");
    const Node *run = nullptr;
    for (const auto &node : scene.nodes)
        if (node.kind == Node::Kind::Run)
            run = &node;
    check(run && run->run != 0 && sameRect(run->rect, {96, 727, 268, 40}),
          "A run starts at the text box's top-left");
    float width = glyphs.measure("Glass Season", kit::type::cardTitle);
    check(width > 110 && width < 240, "The poster title measures as a line of 28 px text");
}

void keys() {
    Fixture plain;
    kit::KeyCap key;
    key.rest = kit::geometry::keyRow(944, 340, 0, {"1"})[0];
    key.id = "key:0:0";
    key.label = "1";
    kit::keyCap(plain.paint(), key);
    check(sameRect(plain.scene.nodes[0].rect, kit::metrics::setup::key1) &&
              plain.scene.nodes[0].radius == 18 &&
              sameColor(plain.scene.nodes[0].color, kit::color::surface2) &&
              plain.scene.nodes[0].group.identity(),
          "A key is 80x74 with an 18 px radius on the raised surface");
    Fixture lit;
    key.focus = 1;
    kit::keyCap(lit.paint(), key);
    check(near(lit.scene.nodes[0].group.sx, 1.1f, 1e-5f) &&
              sameColor(lit.scene.nodes[1].color, kit::color::focusFill) &&
              sameColor(textAt(lit.scene, "1")->color, kit::color::onFocus),
          "A focused key grows 10% and turns light");
    Fixture pressed;
    key.press = 1;
    kit::keyCap(pressed.paint(), key);
    check(near(pressed.scene.nodes[0].group.sx, .94f, 1e-5f), "A pressed key dips to .94");
    Fixture done;
    kit::KeyCap finish;
    finish.rest = kit::metrics::setup::doneKey;
    finish.id = "key:4:1";
    finish.label = "Done";
    finish.icon = "check";
    finish.accent = true;
    kit::keyCap(done.paint(), finish);
    check(sameColor(done.scene.nodes[0].color, kit::color::accent) &&
              sameColor(textAt(done.scene, "Done")->color, kit::color::onAccent) &&
              countKind(done.scene, Node::Kind::Image) == 1,
          "The Done key is accent-filled with a check and its label");
}
} // namespace

int main() {
    // The checks hold the scene as drawn without the fork's atmosphere (a focused item's glow and
    // the extra zoom).
    kit::setMotionLevel(kit::MotionLevel::Off);
    try {
        tokens();
        motionTokens();
        focusMath();
        geometryAgainstMetrics();
        scrolling();
        cards();
        circlesAndTiles();
        barAndHero();
        rows();
        statsAndSettings();
        loading();
        keys();
        galleries();
        realGlyphs();

        Scene buttonPreview;
        kit::gallery(buttonPreview, "button");
        check(textNode(buttonPreview, "Default") && textNode(buttonPreview, "Focused") &&
                  textNode(buttonPreview, "Disabled") && hasHit(buttonPreview, "button:default") &&
                  hasHit(buttonPreview, "button:focused") &&
                  !hasHit(buttonPreview, "button:disabled"),
              "The kit button preview renders default, focused and disabled states");
        Scene drawerPreview;
        kit::gallery(drawerPreview, "drawer");
        check(textNode(drawerPreview, "Selected") && textNode(drawerPreview, "Focused") &&
                  textNode(drawerPreview, "Disabled") && hasHit(drawerPreview, "menu:0") &&
                  hasHit(drawerPreview, "menu:1") && hasHit(drawerPreview, "menu:2") &&
                  !hasHit(drawerPreview, "menu:3"),
              "The kit drawer preview demonstrates row states and disables pointer input");

        NoopServices services;
        Application buttonApp(services, "kit:button");
        buttonApp.click(1080, 260);
        check(buttonApp.screenName() == "kit:button",
              "The application controller ignores the disabled button preview");
        Application drawerApp(services, "kit:drawer");
        drawerApp.click(1552, 480);
        check(drawerApp.screenName() == "kit:drawer",
              "The application controller ignores the disabled drawer-row preview");

        std::puts("Native kit checks passed");
        return 0;
    } catch (const std::exception &error) {
        std::fprintf(stderr, "FAIL: %s\n", error.what());
        return 1;
    }
}
