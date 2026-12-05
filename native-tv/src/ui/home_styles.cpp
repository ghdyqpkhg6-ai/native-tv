// Fork: Home in the six layouts after Ribbon (home_layout.hpp): Ambient, Spotlight, Side Rail,
// Dashboard Tiles, Poster Carousel and Minimal Type. Each is a way of drawing Home's own rows: the
// focus ("f:"), the rows' scroll ("rx") and dim ("rd"), the entrance ("EC", "ER", "pgx") and the
// stack ("sy") are the values home_motion.cpp animates for every layout, so the remote, editing the
// apps, the entrance and the springs behave as they do in the others, and nothing here asks for a
// frame of its own. Every layer laid over the wallpaper is translucent, so a live wallpaper's video
// stays in view; there is no blur pass, so depth comes from shades, scale and opacity.
#include "ui/application.hpp"
#include "ui/home_layout.hpp"
#include "ui/kit/ambience.hpp"
#include "ui/kit/widgets.hpp"
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace nativetv {
namespace {
namespace focus = kit::focus;
constexpr Color kClear = {0, 0, 0, 0};
constexpr Color kWhite = {1, 1, 1, 1};
constexpr Color kInk = {0, 0, 0, 1};
const Rect kScreen = {0, 0, kit::canvas::width, kit::canvas::height};

// Type larger than the kit's, for the layouts read from across the room.
constexpr kit::TypeStyle kAmbientClock = {176, 184, 300, -0.03f};
constexpr kit::TypeStyle kAmbientDate = {36, 48, 400, 0};
constexpr kit::TypeStyle kMinimalName = {76, 96, 500, -0.015f};
constexpr kit::TypeStyle kTileClock = {96, 104, 400, -0.02f};
constexpr kit::TypeStyle kCarouselTitle = {44, 56, 500, -0.01f};

Color alpha(Color color, float amount) {
    color.a *= amount;
    return color;
}
float clamp01(float value) {
    return value < 0 ? 0 : value > 1 ? 1 : value;
}
float focusOf(const Motion &motion, size_t row, size_t column) {
    return clamp01(static_cast<float>(motion.value(home::id("f", row, column))));
}
// 1 once the item has entered, 0 while it waits or the page leaves.
float enterOf(const Motion &motion, size_t row, size_t column) {
    return clamp01(1 - static_cast<float>(std::max(motion.value(home::id("EC", row, column)), motion.value("pgx"))));
}
float rowEnterOf(const Motion &motion, size_t row) {
    return clamp01(1 - static_cast<float>(std::max(motion.value(home::id("ER", row)), motion.value("pgx"))));
}
// How much row `row` is the focused one: 1 - its dim, which glides as focus moves between rows.
// On the top bar every row rests undimmed, so the row the focus left keeps the stage.
float rowOn(const Frame &frame, size_t row) {
    const HomeState &home = frame.state.home;
    if (home.navigation)
        return row == home.row ? 1.0f : 0.0f;
    return 1 - clamp01(static_cast<float>(frame.motion.value(home::id("rd", row))));
}
size_t appsRowOf(const HomeState &home) {
    for (size_t i = 0; i < home.rows.size(); ++i)
        if (home::isApps(home.rows[i]))
            return i;
    return home.rows.size();
}
bool offscreen(Rect r, float margin) {
    return r.x + r.w < -margin || r.x > kit::canvas::width + margin || r.y + r.h < -margin ||
           r.y > kit::canvas::height + margin;
}

// Drawn with a focus scale about the item's centre, a lift and an opacity; pops on leaving scope.
struct Scaled {
    Scene &scene;
    bool scaled, faded;
    Scaled(Scene &into, Rect area, float scale, float opacity, float lift = 0)
        : scene(into), scaled(scale != 1 || lift != 0), faded(opacity < 1) {
        if (faded)
            scene.pushOpacity(opacity);
        if (scaled)
            scene.pushTransform(Transform::scaleAbout(area.x + area.w / 2, area.y + area.h / 2, scale, scale, 0, lift));
    }
    ~Scaled() {
        if (scaled)
            scene.popTransform();
        if (faded)
            scene.popOpacity();
    }
};

// An app's icon, rounded by `radius`, over a placeholder in its colour that hides once the icon is on
// show; an app without one gets its glyph.
void drawAppIcon(kit::Paint paint, Rect area, const Card &card, float radius, bool shadow = true) {
    if (shadow) {
        Node &under = paint.scene.shape(area, kClear, radius);
        under.shadow = {0, area.h * .07f, area.h * .3f, 0, alpha(kInk, .5f)};
    }
    Node &base = paint.scene.shape(area, homeAppColor(card), radius);
    base.backing = !card.image.empty();
    if (!card.image.empty())
        paint.scene.picture(area, 0, radius).value = card.image;
    else
        paint.glyphs.icon(paint.scene, {area.x + area.w * .3f, area.y + area.h * .3f, area.w * .4f, area.h * .4f},
                          card.id == "lg-home" ? "home" : "apps", kWhite);
}
void ring(Scene &scene, Rect area, float radius, float amount, float width = 3) {
    if (amount <= .01f)
        return;
    Node &edge = scene.shape(area, kClear, radius);
    edge.ring = {0, width, alpha(kit::color::focusFill, amount)};
}
// A soft shade across the screen, `angle` as CSS's, from `from` at its start to clear at `until`.
void shade(Scene &scene, float angle, float from, float until, Color tint = kInk) {
    Node &layer = scene.shape(kScreen, kClear);
    layer.gradient.angle = angle;
    layer.gradient.stops = 2;
    layer.gradient.color[0] = alpha(tint, from);
    layer.gradient.at[0] = 0;
    layer.gradient.color[1] = alpha(tint, 0);
    layer.gradient.at[1] = until;
}

std::string dateText(const ViewState &state) {
    static const char *const days[] = {"Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday"};
    static const char *const months[] = {"January", "February", "March",     "April",   "May",      "June",
                                         "July",    "August",   "September", "October", "November", "December"};
    const int day = ((state.weekday % 7) + 7) % 7, month = ((state.month % 12) + 12) % 12;
    return std::string(days[day]) + " " + std::to_string(state.day) + " " + months[month];
}
// The picture on show: the live wallpaper's title, or the gallery picture's name ("wallpaper:<id>
// [-fit][@revision]"), tidied as the gallery shows it; empty for the time-of-day washes.
std::string wallpaperName(const ViewState &state) {
    const Json live = home::liveWallpaper(state.catalogue);
    if (live.valid())
        return live["title"].string();
    const std::string &asset = state.home.wallpaperShown;
    if (asset.compare(0, 10, "wallpaper:") != 0)
        return "";
    std::string id = asset.substr(10, asset.find('@', 10) == std::string::npos ? std::string::npos : asset.find('@', 10) - 10);
    if (id.size() > 4 && id.compare(id.size() - 4, 4, "-fit") == 0)
        id.erase(id.size() - 4);
    for (const Json &item : state.catalogue["wallpapers"]["gallery"].items()) {
        if (item["id"].string() != id)
            continue;
        std::string name = item["name"].string();
        const size_t tilde = name.find('~');
        if (tilde != std::string::npos)
            name.erase(tilde);
        std::replace(name.begin(), name.end(), '-', ' ');
        std::replace(name.begin(), name.end(), '_', ' ');
        return name;
    }
    return "";
}

// ---- Ambient -------------------------------------------------------------------------------------

// The wallpaper whole, a large clock with the date and the picture's name, and the app bar as a dock
// that fades away after a few idle seconds (application.cpp). The clock steps through nine places a
// pixel or two apart, one a minute, so an OLED panel never holds it still; it moves with the minute
// it shows, so it costs no frame of its own.
void drawAmbient(kit::Paint paint, const Frame &frame) {
    const ViewState &state = frame.state;
    Scene &scene = paint.scene;
    const int step = ((state.minute % 9) + 9) % 9;
    const float dx = static_cast<float>(step % 3 - 1) * 10, dy = static_cast<float>(step / 3 - 1) * 8;
    // Light enough to keep the picture, deep enough that white reads over a bright sky.
    Node &corner = scene.shape({0, 0, 1280, 620}, kClear);
    corner.gradient = Gradient::between(125, alpha(kInk, .5f), alpha(kInk, 0));
    const float x = kit::canvas::safeX + dx, y = 150 + dy;
    paint.glyphs.text(scene, {x, y, 1100, kAmbientClock.line}, homeClockText(state), kAmbientClock, kWhite);
    paint.glyphs.text(scene, {x + 8, y + kAmbientClock.line, 1100, kAmbientDate.line}, dateText(state), kAmbientDate,
                      alpha(kWhite, .88f));
    const std::string name = wallpaperName(state);
    if (!name.empty())
        paint.glyphs.text(scene, {x + 8, y + kAmbientClock.line + kAmbientDate.line + 14, 1100, kit::type::labelM.line},
                          name, kit::type::labelM, alpha(kWhite, .66f));
    drawAppBar(paint, frame);
}

// ---- Spotlight -----------------------------------------------------------------------------------

// One row of large app tiles at the foot; behind them the wallpaper washes in the focused app's own
// colour, which crossfades as focus moves (it follows the focus springs), and the focused app's name
// and description stand over it as Home's hero lines do.
void drawSpotlight(kit::Paint paint, const Frame &frame) {
    const HomeState &home = frame.state.home;
    const Motion &motion = frame.motion;
    Scene &scene = paint.scene;
    const size_t r = appsRowOf(home);
    if (r >= home.rows.size())
        return;
    const CardRow &row = home.rows[r];
    Color wash = {0, 0, 0, 0};
    float weight = 0;
    for (size_t c = 0; c < row.cards.size(); ++c) {
        const float f = focusOf(motion, r, c);
        if (f <= .001f)
            continue;
        const Color color = homeAppColor(row.cards[c]);
        wash.r += f * color.r;
        wash.g += f * color.g;
        wash.b += f * color.b;
        weight += f;
    }
    if (weight > .01f)
        wash = {wash.r / weight, wash.g / weight, wash.b / weight, 1};
    else
        wash = home.art.wallTint;
    // A picture behind (the live wallpaper or a still one) shows through: the app's colour only tints
    // it, and a soft ink at the left and the foot keeps the name, the description and the tiles
    // readable. With no picture the wash is the backdrop itself, as strong as before.
    const bool picture = home::liveWallpaper(frame.state.catalogue).valid() || !home.wallpaperShown.empty() ||
                         !home.wallpaperTarget.empty();
    const float strength = picture ? .45f : 1;
    Node &glow = scene.shape(kScreen, kClear);
    glow.gradient.angle = 90;
    glow.gradient.stops = 3;
    glow.gradient.color[0] = alpha(wash, .84f * strength);
    glow.gradient.at[0] = 0;
    glow.gradient.color[1] = alpha(wash, .42f * strength);
    glow.gradient.at[1] = .45f;
    glow.gradient.color[2] = alpha(wash, 0);
    glow.gradient.at[2] = .85f;
    if (picture)
        shade(scene, 90, .5f, .6f); // behind the name and description
    shade(scene, 0, picture ? .72f : .8f, .5f);
    kit::Hero hero = homeHeroOf(frame);
    hero.image.clear(); // the tile below is the icon
    kit::heroText(paint, hero);
    const float scroll = static_cast<float>(motion.value(home::id("rx", r)));
    for (size_t c = 0; c < row.cards.size(); ++c) {
        Rect rest = home::item(row, r, c);
        rest.x += scroll;
        if (offscreen(rest, 80))
            continue;
        const float f = focusOf(motion, r, c);
        float enter = enterOf(motion, r, c);
        if (row.cards[c].hidden)
            enter *= .4f;
        {
            Scaled group(scene, rest, 1 + .16f * f, enter * (.62f + .38f * f), -18 * f);
            kit::focusGlow(scene, rest, 44, homeAppColor(row.cards[c]), f);
            drawAppIcon(paint, rest, row.cards[c], 44);
            ring(scene, rest, 44, .9f * f);
        }
        scene.hits.push_back({rest, home::hit(r, c)});
    }
}

// ---- Side Rail -----------------------------------------------------------------------------------

// A card of any row, as Home's rows draw it.
void rowCard(kit::Paint paint, const CardRow &row, const Card &card, Rect rest, size_t r, size_t c, float f,
             kit::Enter enter) {
    const std::string id = home::hit(r, c);
    if (row.key == "app") {
        kit::AppCircle circle;
        circle.rest = rest;
        circle.id = id;
        circle.name = card.title;
        circle.icon = card.id == "lg-home" ? "home" : "apps";
        circle.image = card.image;
        circle.color = homeAppColor(card);
        circle.focus = f;
        circle.enter = enter;
        if (card.hidden)
            circle.enter.alpha *= .4f;
        kit::appCircle(paint, circle);
    } else if (row.key == "dev" || row.key == "ch") {
        kit::InputTile tile;
        tile.rest = rest;
        tile.id = id;
        const bool device = row.key == "dev";
        tile.name = device && !card.data["port"].string("").empty() ? "HDMI " + card.data["port"].string("") : card.title;
        tile.sub = device ? (card.data["unused"].boolean() ? "Not connected" : card.title) : card.subtitle;
        if (tile.sub == tile.name)
            tile.sub.clear();
        tile.icon = device ? "hdmi" : "tv";
        tile.unused = device && card.data["unused"].boolean();
        tile.focus = f;
        tile.enter = enter;
        kit::inputTile(paint, tile);
    } else {
        kit::PosterCard poster;
        poster.rest = rest;
        poster.id = id;
        poster.image = card.image;
        poster.title = card.title;
        poster.subtitle = card.subtitle;
        poster.focus = f;
        poster.enter = enter;
        kit::card(paint, poster);
    }
}

// Home's rows beside a menu of their names: the focused title's art fills the screen behind them
// (dimmed to a wallpaper behind an app), the rows rise one at a time as focus goes down, and the
// menu's light pill glides to the focused row with the rows' own dim.
void drawRail(kit::Paint paint, const Frame &frame) {
    const HomeState &home = frame.state.home;
    const Motion &motion = frame.motion;
    Scene &scene = paint.scene;
    kit::heroWall(paint, homeHeroOf(frame));
    const float stack = static_cast<float>(motion.value("sy"));
    scene.pushClip({home::kRailWidth, 128, kit::canvas::width - home::kRailWidth, kit::canvas::height - 128});
    for (size_t r = 0; r < home.rows.size(); ++r) {
        const CardRow &row = home.rows[r];
        const float labelY = home::kRailTop + kit::look::rowPitch * static_cast<float>(r) + stack;
        if (labelY > kit::canvas::height + 40 || labelY + 300 < 100)
            continue;
        const float dim = clamp01(static_cast<float>(motion.value(home::id("rd", r))));
        const float rowEnter = rowEnterOf(motion, r);
        paint.glyphs.text(scene, {home::kRailContent, labelY, 1300, kit::type::title.line}, row.title, kit::type::title,
                          alpha(kit::color::onSurface, rowEnter * focus::dimmedRowAlpha(dim)));
        const float scroll = static_cast<float>(motion.value(home::id("rx", r)));
        for (size_t c = 0; c < row.cards.size(); ++c) {
            Rect rest = home::item(row, r, c);
            rest.x += scroll;
            rest.y += stack;
            if (rest.x + rest.w < home::kRailWidth - 200 || offscreen(rest, 140))
                continue;
            kit::Enter enter = {enterOf(motion, r, c) * focus::dimmedRowAlpha(dim), 28 * (1 - enterOf(motion, r, c))};
            rowCard(paint, row, row.cards[c], rest, r, c, focusOf(motion, r, c), enter);
        }
    }
    scene.popClip();
    // The menu: dark glass down the left edge with a hairline, the row names, and a light pill.
    Node &panel = scene.shape({0, 0, home::kRailWidth, kit::canvas::height}, kClear);
    panel.gradient = Gradient::between(90, alpha(kInk, .9f), alpha(kInk, .62f));
    scene.shape({home::kRailWidth - 1, 150, 1, kit::canvas::height - 220}, kit::alpha::outline);
    const float pitch = 72, top = 176;
    for (size_t r = 0; r < home.rows.size(); ++r) {
        const float on = rowOn(frame, r) * (home.navigation ? .35f : 1);
        const Rect pill = {24, top + static_cast<float>(r) * pitch, home::kRailWidth - 48, 58};
        if (on > .01f)
            scene.shape(pill, alpha(kit::color::focusFill, .94f * on), 29);
        const Color ink = focus::mix(alpha(kit::color::onSurface2, .9f), kit::color::onFocus, on);
        paint.glyphs.text(scene, {pill.x + 26, pill.y + (pill.h - kit::type::labelL.line) / 2, pill.w - 52,
                                  kit::type::labelL.line},
                          home.rows[r].title, kit::type::labelL, alpha(ink, rowEnterOf(motion, r)));
    }
}

// ---- Dashboard Tiles -----------------------------------------------------------------------------

// The apps as a grid of tiles in their brand's colour, the first two by two, beside a column of the
// clock, the date, the picture mode and the wallpaper. A tile's colour continues its icon's own
// (Node::edgeFill), so icon and tile read as one; the grid scrolls down when the focus passes it.
void drawTiles(kit::Paint paint, const Frame &frame) {
    const ViewState &state = frame.state;
    const HomeState &home = state.home;
    const Motion &motion = frame.motion;
    Scene &scene = paint.scene;
    scene.shape(kScreen, alpha(kInk, .36f));
    shade(scene, 180, .6f, .3f);
    const size_t r = appsRowOf(home);
    if (r < home.rows.size()) {
        const CardRow &row = home.rows[r];
        const float scroll = static_cast<float>(motion.value(home::id("rx", r)));
        scene.pushClip({0, 128, home::kTilesRight + 40, kit::canvas::height - 128});
        for (size_t c = 0; c < row.cards.size(); ++c) {
            Rect rest = home::tileRect(c);
            rest.y += scroll;
            if (offscreen(rest, 60))
                continue;
            const Card &card = row.cards[c];
            const float f = focusOf(motion, r, c);
            float enter = enterOf(motion, r, c);
            if (card.hidden)
                enter *= .4f;
            const bool big = c == 0;
            const float radius = big ? 36 : 28;
            {
                Scaled group(scene, rest, 1 + .045f * f, enter, 0);
                Node &base = scene.shape(rest, homeAppColor(card), radius);
                base.shadow = {0, 10 + 8 * f, 30 + 14 * f, 0, alpha(kInk, .42f + .2f * f)};
                base.edgeFill = !card.image.empty();
                const float side = home::appIconSide(row, c, false);
                const Rect icon = {rest.x + rest.w / 2 - side / 2, rest.y + rest.h * (big ? .42f : .4f) - side / 2, side, side};
                if (!card.image.empty())
                    scene.picture(icon, 0, side * .22f).value = card.image;
                else
                    paint.glyphs.icon(scene, {icon.x + side * .25f, icon.y + side * .25f, side * .5f, side * .5f},
                                      card.id == "lg-home" ? "home" : "apps", kWhite);
                const kit::TypeStyle &type = big ? kit::type::title : kit::type::labelM;
                Node &foot = scene.shape({rest.x, rest.y + rest.h * .62f, rest.w, rest.h * .38f}, kClear,
                                         0);
                foot.corners = {0, 0, radius, radius};
                foot.gradient = Gradient::between(180, alpha(kInk, 0), alpha(kInk, .4f));
                paint.glyphs.text(scene, {rest.x + 22, rest.y + rest.h - type.line - 14, rest.w - 44, type.line},
                                  card.title, type, kWhite);
                ring(scene, rest, radius, f, 4);
            }
            scene.hits.push_back({rest, home::hit(r, c)});
        }
        scene.popClip();
    }
    // The column: the clock and date, the picture mode, the wallpaper.
    const float x = home::kTilesRight + 40, w = kit::canvas::width - kit::canvas::safeX - x;
    const Color panelFill = alpha(kit::color::surface1, .62f);
    Node &clockTile = scene.shape({x, 150, w, 236}, panelFill, 28);
    clockTile.ring = {1, 0, kit::alpha::outline};
    paint.glyphs.text(scene, {x + 28, 174, w - 56, kTileClock.line}, homeClockText(state), kTileClock, kWhite);
    paint.glyphs.text(scene, {x + 30, 174 + kTileClock.line + 6, w - 60, kit::type::labelL.line * 2}, dateText(state),
                      kit::type::labelL, kit::color::onSurface2, Node::Align::Left, 2);
    const std::string picture = home.picture.valid() ? pictureLabel(home.picture) : "";
    float y = 410;
    if (!picture.empty()) {
        Node &pictureTile = scene.shape({x, y, w, 128}, panelFill, 28);
        pictureTile.ring = {1, 0, kit::alpha::outline};
        paint.glyphs.text(scene, {x + 28, y + 22, w - 56, kit::type::labelS.line}, "PICTURE", kit::type::labelS,
                          kit::color::onSurface3);
        paint.glyphs.text(scene, {x + 28, y + 22 + kit::type::labelS.line + 6, w - 56, kit::type::title.line}, picture,
                          kit::type::title, kWhite);
        y += 152;
    }
    const std::string name = wallpaperName(state);
    const Rect wall = {x, y, w, 230};
    Node &wallTile = scene.shape(wall, panelFill, 28);
    wallTile.ring = {1, 0, kit::alpha::outline};
    if (!home.wallpaperShown.empty() && !home::liveWallpaper(state.catalogue).valid())
        scene.picture(wall, 0, 28).value = home.wallpaperShown;
    Node &veil = scene.shape(wall, kClear, 28);
    veil.gradient = Gradient::between(180, alpha(kInk, 0), alpha(kInk, .7f));
    paint.glyphs.text(scene, {x + 24, wall.y + wall.h - kit::type::labelM.line - 18, w - 48, kit::type::labelM.line},
                      name.empty() ? "Wallpaper" : name, kit::type::labelM, kWhite);
}

// ---- Poster Carousel -----------------------------------------------------------------------------

// One row at a time across the middle, its focus at the centre and the others shrinking and fading
// with their distance from it; the focused title's art fills the screen behind. The rows' names run
// along the top, the focused one in a light pill; moving to another row crossfades the two in place.
void drawCarousel(kit::Paint paint, const Frame &frame) {
    const HomeState &home = frame.state.home;
    const Motion &motion = frame.motion;
    Scene &scene = paint.scene;
    kit::heroWall(paint, homeHeroOf(frame));
    scene.shape(kScreen, alpha(kInk, .3f));
    // The rows' names.
    const kit::TypeStyle &chipType = kit::type::labelL;
    std::vector<float> widths;
    float total = 0;
    for (const CardRow &row : home.rows) {
        widths.push_back(paint.glyphs.measure(row.title, chipType) + 52);
        total += widths.back() + 12;
    }
    float chipX = std::max(kit::canvas::safeX, kit::canvas::width / 2 - (total - 12) / 2);
    const float chipH = 56, chipY = 150;
    for (size_t r = 0; r < home.rows.size(); ++r) {
        const float on = rowOn(frame, r);
        const Rect chip = {chipX, chipY, widths[r], chipH};
        scene.shape(chip, alpha(kWhite, .1f + .82f * on), chipH / 2);
        paint.glyphs.text(scene, {chip.x, chip.y + (chipH - chipType.line) / 2, chip.w, chipType.line},
                          home.rows[r].title, chipType, focus::mix(alpha(kWhite, .82f), kit::color::onFocus, on),
                          Node::Align::Center);
        chipX += widths[r] + 12;
    }
    // The rows, each at the centre while it is the focused one.
    for (size_t r = 0; r < home.rows.size(); ++r) {
        const float on = rowOn(frame, r) * rowEnterOf(motion, r);
        if (on <= .01f)
            continue;
        const CardRow &row = home.rows[r];
        const bool apps = home::isApps(row);
        const float scroll = static_cast<float>(motion.value(home::id("rx", r)));
        const float pitch = home::itemWidth(row) + home::itemGap(row);
        const float middle = pitch > 0 ? -scroll / pitch : 0;
        const float rise = (1 - rowOn(frame, r)) * 48 * (r < home.row ? -1.0f : 1.0f);
        std::vector<size_t> order;
        for (size_t c = 0; c < row.cards.size(); ++c)
            if (std::fabs(static_cast<float>(c) - middle) < 5)
                order.push_back(c);
        // The far ones first, so the centre stands in front.
        std::sort(order.begin(), order.end(), [middle](size_t a, size_t b) {
            return std::fabs(static_cast<float>(a) - middle) > std::fabs(static_cast<float>(b) - middle);
        });
        scene.pushOpacity(on);
        for (size_t c : order) {
            Rect rest = home::item(row, r, c);
            rest.x += scroll;
            rest.y += rise;
            if (offscreen(rest, 200))
                continue;
            const Card &card = row.cards[c];
            const float f = focusOf(motion, r, c);
            const float distance = std::fabs(static_cast<float>(c) - middle);
            const float scale = std::max(.7f, 1 - .14f * distance) * (1 + .05f * f);
            float opacity = std::max(.22f, 1 - .3f * distance) * enterOf(motion, r, c);
            if (card.hidden)
                opacity *= .4f;
            {
                Scaled group(scene, rest, scale, opacity);
                if (apps) {
                    kit::focusGlow(scene, rest, 48, homeAppColor(card), f);
                    drawAppIcon(paint, rest, card, 48);
                    ring(scene, rest, 48, f);
                } else {
                    Node &under = scene.shape(rest, kit::color::surface2, 20);
                    under.shadow = {0, 18, 48, 0, alpha(kInk, .55f)};
                    under.backing = !card.image.empty();
                    if (!card.image.empty())
                        scene.picture(rest, 0, 20).value = card.image;
                    ring(scene, rest, 20, f);
                }
            }
            if (on > .5f)
                scene.hits.push_back({rest, home::hit(r, c)});
        }
        scene.popOpacity();
    }
    // The focused card's name and facts under it.
    if (!home.navigation && home.row < home.rows.size() && home.column < home.rows[home.row].cards.size()) {
        const Card &card = home.rows[home.row].cards[home.column];
        const float f = focusOf(motion, home.row, home.column) * rowEnterOf(motion, home.row);
        const float y = home::kCarouselTop + home::kCarouselTitleH + 64;
        paint.glyphs.text(scene, {260, y, kit::canvas::width - 520, kCarouselTitle.line}, card.title, kCarouselTitle,
                          alpha(kWhite, f), Node::Align::Center);
        const std::string facts = home::isApps(home.rows[home.row]) ? card.data["description"].string() : card.subtitle;
        if (!facts.empty())
            paint.glyphs.text(scene, {360, y + kCarouselTitle.line + 6, kit::canvas::width - 720, kit::type::labelL.line},
                              facts, kit::type::labelL, alpha(kit::color::onSurface2, f), Node::Align::Center);
    }
}

// ---- Minimal Type --------------------------------------------------------------------------------

// The apps' names as a large list on near-black (the wallpaper or video a faint hint behind it, and
// most of the panel dark), the focused name in white with a dot beside it, and its icon large on the
// right, crossfading as focus moves.
void drawMinimal(kit::Paint paint, const Frame &frame) {
    const HomeState &home = frame.state.home;
    const Motion &motion = frame.motion;
    Scene &scene = paint.scene;
    scene.shape(kScreen, alpha(kInk, .86f));
    const size_t r = appsRowOf(home);
    if (r >= home.rows.size())
        return;
    const CardRow &row = home.rows[r];
    const float scroll = static_cast<float>(motion.value(home::id("rx", r)));
    scene.pushClip({0, 130, kit::canvas::width, home::kMinimalBottom + 50 - 130});
    for (size_t c = 0; c < row.cards.size(); ++c) {
        Rect rest = home::item(row, r, c);
        rest.y += scroll;
        if (rest.y + rest.h < 100 || rest.y > kit::canvas::height)
            continue;
        const float f = focusOf(motion, r, c);
        float enter = enterOf(motion, r, c);
        if (row.cards[c].hidden)
            enter *= .4f;
        const float shift = 40 * f;
        if (f > .01f)
            scene.shape({rest.x - 4, rest.y + rest.h / 2 - 9, 18, 18}, alpha(kit::color::accent, f * enter), 9);
        const Color ink = focus::mix({.3f, .3f, .32f, 1}, kWhite, f);
        paint.glyphs.text(scene, {rest.x + shift, rest.y + (rest.h - kMinimalName.line) / 2, rest.w, kMinimalName.line},
                          row.cards[c].title, kMinimalName, alpha(ink, enter));
        scene.hits.push_back({rest, home::hit(r, c)});
    }
    scene.popClip();
    // The focused app's icon and description on the right.
    const float side = home::kMinimalPreviewSide;
    const Rect icon = {kit::canvas::width - kit::canvas::safeX - side - 60, 300, side, side};
    for (size_t c = 0; c < row.cards.size(); ++c) {
        const float f = focusOf(motion, r, c) * enterOf(motion, r, c);
        if (f <= .01f)
            continue;
        scene.pushOpacity(f);
        drawAppIcon(paint, icon, row.cards[c], side * .22f);
        const std::string description = row.cards[c].data["description"].string();
        if (!description.empty())
            paint.glyphs.text(scene, {icon.x - 260, icon.y + side + 36, side + 260, kit::type::body.line * 3}, description,
                              kit::type::body, kit::color::onSurface2, Node::Align::Right, 3);
        scene.popOpacity();
    }
}
} // namespace

std::string homeDateText(const ViewState &state) {
    return dateText(state);
}

void drawStyledHome(kit::Paint paint, const Frame &frame) {
    switch (home::style()) {
    case home::Style::Ambient:
        drawAmbient(paint, frame);
        break;
    case home::Style::Spotlight:
        drawSpotlight(paint, frame);
        break;
    case home::Style::Rail:
        drawRail(paint, frame);
        break;
    case home::Style::Tiles:
        drawTiles(paint, frame);
        break;
    case home::Style::Carousel:
        drawCarousel(paint, frame);
        break;
    case home::Style::Minimal:
        drawMinimal(paint, frame);
        break;
    default:
        break;
    }
}
} // namespace nativetv
