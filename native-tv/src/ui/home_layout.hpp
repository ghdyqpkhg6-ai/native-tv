#pragma once
#include "domain/models.hpp"
#include "ui/kit/geometry.hpp"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <string>

// What Home's controller and view agree on: how wide a row's items are and the ids of the
// animated values. Ids stay under 16 characters so building one allocates nothing.
namespace nativetv {
namespace home {
constexpr size_t kSpotlightMax = 6;

// Hue in degrees, saturation and lightness in 0..1.
inline Color hsl(float hue, float saturation, float lightness) {
    float chroma = (1 - std::fabs(2 * lightness - 1)) * saturation, h = hue / 60;
    float x = chroma * (1 - std::fabs(std::fmod(h, 2.0f) - 1)), m = lightness - chroma / 2;
    float r = 0, g = 0, b = 0;
    if (h < 1) {
        r = chroma;
        g = x;
    } else if (h < 2) {
        r = x;
        g = chroma;
    } else if (h < 3) {
        g = chroma;
        b = x;
    } else if (h < 4) {
        g = x;
        b = chroma;
    } else if (h < 5) {
        r = x;
        b = chroma;
    } else {
        r = chroma;
        b = x;
    }
    return {r + m, g + m, b + m, 1};
}
inline unsigned hashOf(const std::string &text) {
    unsigned hash = 2166136261u;
    for (unsigned char c : text)
        hash = (hash ^ c) * 16777619u;
    return hash;
}
inline bool isApps(const CardRow &row) {
    return row.key == "app";
}
// Fork: whether the page on show is the Apps page, where the fork's layouts (styles, tiles, app bars)
// never apply. Kept apart from the `named` arguments, which say whether app names are shown (on the
// Apps page always, on Home while the layout's App names switch is on). The application sets it
// whenever the page can change: each update and frame, on a new tab and on a rebuild.
inline bool &appsPageSlot() {
    static bool apps = false;
    return apps;
}
inline bool appsPage() {
    return appsPageSlot();
}
inline void setAppsPage(bool apps) {
    appsPageSlot() = apps;
}

// Fork: Home's style, chosen in Home settings > Appearance ("style" in the Home layout). Google is
// v0.118.0's look; Classic and Liquid Glass draw Home's apps as landscape tiles on a tray, and
// Ribbon as one strip of tiles along the bottom over the wallpaper, Home's only row. The Apps page
// keeps its circles in every style. Set once per frame by the application, before Home's layout
// and motion read it.
// The layouts after Classic, Glass and Ribbon (Ambient to Minimal) are drawn by home_styles.cpp over
// the same rows, focus and motion values: Ambient is the wallpaper with a large clock and the app bar
// as its dock; Spotlight one row of large app tiles over the focused app's colour; Side Rail Home's
// rows beside a menu of them; Dashboard Tiles the apps as a grid of tiles beside the clock and the
// TV's state; Poster Carousel one row at a time, centred on its focus; Minimal Type the apps as a
// list of names on black.
enum class Style { Google, Classic, Glass, Ribbon, Ambient, Spotlight, Rail, Tiles, Carousel, Minimal };
inline Style &styleSlot() {
    static Style current = Style::Google;
    return current;
}
inline Style style() {
    return styleSlot();
}
inline void setStyle(Style value) {
    styleSlot() = value;
}
inline Style styleOf(const std::string &name) {
    return name == "classic"     ? Style::Classic
           : name == "glass"     ? Style::Glass
           : name == "ribbon"    ? Style::Ribbon
           : name == "ambient"   ? Style::Ambient
           : name == "spotlight" ? Style::Spotlight
           : name == "rail"      ? Style::Rail
           : name == "tiles"     ? Style::Tiles
           : name == "carousel"  ? Style::Carousel
           : name == "minimal"   ? Style::Minimal
                                 : Style::Google;
}
// Fork: a style shown for a look before it is chosen (Home settings > Appearance, where focus on a
// style lays Home out in it behind the panel); empty when none is. Nothing is saved until OK.
inline std::string &previewSlot() {
    static std::string previewed;
    return previewed;
}
inline const std::string &previewStyle() {
    return previewSlot();
}
inline void setPreviewStyle(const std::string &name) {
    previewSlot() = name;
}
// The layouts home_styles.cpp draws.
inline bool styled() {
    return style() >= Style::Ambient;
}
// Layouts whose Home is its apps alone: no feed rows and no row of videos.
inline bool appsOnly() {
    const Style s = style();
    return s == Style::Ambient || s == Style::Spotlight || s == Style::Tiles || s == Style::Minimal;
}
// Fork: the active profile's live wallpaper ("liveWallpaper" in the Home layout) as the catalogue
// lists it in "videos" ({id, title, credit}). A USB drive's video whose drive is unplugged gives
// way to the first of the TV's own videos until the drive is back (service/home_videos.hpp, which
// the server's choice matches); invalid Json when there is none of either: the still wallpaper.
inline Json liveWallpaper(const Json &catalogue) {
    const std::string id = catalogue["layout"]["liveWallpaper"].string();
    if (id.empty())
        return Json();
    for (const Json &video : catalogue["videos"].items())
        if (video["id"].string() == id)
            return video;
    if (id.compare(0, 4, "usb/") == 0)
        for (const Json &video : catalogue["videos"].items())
            if (video["id"].string().compare(0, 4, "usb/") != 0)
                return video;
    return Json();
}
// Fork: Home's app bar (Home settings > Appearance > App bar style, "appBar" in the Home layout):
// nine layouts of Home's apps over the wallpaper or live wallpaper, after the owner's reference
// sheet. With one chosen, Home's page is the bar alone (the Glass Pill Tabs add a row of
// categories above it); the Apps page keeps its circles. Set once per frame by the application
// from the layout, with its options, before Home's layout, motion and drawing read it.
enum class Bar { Off, Aurora, Horizon, Cards, Neon, Circles, Vertical, Halo, Fade, Pills };
struct BarConfig {
    Bar design = Bar::Off;
    float size = 1;         // "barSize": .8, 1, 1.25 or 1.5
    float spacing = 1;      // "barSpacing": .5, 1 or 1.6 times the design's own gap
    float opacity = .5f;    // "barOpacity": the container's strength, 0 to 1
    float glow = 1;         // "barGlow": 0, .5, 1 or 1.6
    Color accent = {.66f, .78f, .98f, 1}; // "barAccent"
    bool names = true;      // "barNames": the focused app's name
    bool fade = true;       // "barFade": a soft shade from the bar into the wallpaper
    bool alternate = false; // "barPosition": top instead of bottom, left instead of right
    int focusMs = 260;      // "barSpeed": 0 (instant), 110, 260 or 520
    int hideMs = 0;         // "barHide": 0 (never) or the idle time before the bar fades away
    bool operator==(const BarConfig &other) const {
        return design == other.design && size == other.size && spacing == other.spacing &&
               opacity == other.opacity && glow == other.glow && accent.r == other.accent.r &&
               accent.g == other.accent.g && accent.b == other.accent.b && names == other.names &&
               fade == other.fade && alternate == other.alternate && focusMs == other.focusMs &&
               hideMs == other.hideMs;
    }
    bool operator!=(const BarConfig &other) const {
        return !(*this == other);
    }
};
inline BarConfig &barSlot() {
    static BarConfig current;
    return current;
}
inline const BarConfig &bar() {
    return barSlot();
}
inline void setBar(const BarConfig &value) {
    barSlot() = value;
}
inline bool barMode() {
    return bar().design != Bar::Off;
}
inline Bar barOf(const std::string &name) {
    static const char *const names[] = {"off",     "aurora",   "horizon", "cards", "neon",
                                        "circles", "vertical", "halo",    "fade",  "pills"};
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); ++i)
        if (name == names[i])
            return static_cast<Bar>(i);
    return Bar::Off;
}
inline Color barAccentOf(const std::string &name) {
    if (name == "magenta")
        return {1, .31f, .85f, 1};
    if (name == "cyan")
        return {.24f, .9f, 1, 1};
    if (name == "amber")
        return {1, .7f, .28f, 1};
    if (name == "green")
        return {.49f, 1, .54f, 1};
    if (name == "red")
        return {1, .36f, .36f, 1};
    if (name == "white")
        return {1, 1, 1, 1};
    if (name == "violet")
        return {.66f, .5f, 1, 1};
    return {.66f, .78f, .98f, 1}; // "blue", the kit's accent
}
// Each design's own defaults stand where the owner kept "auto": the Neon Edge glows magenta, the
// Halo Carousel violet, and the Minimal Fade Bar hides after eight seconds.
inline BarConfig barConfigOf(const Json &layout) {
    BarConfig config;
    config.design = barOf(layout["appBar"].string());
    const std::string size = layout["barSize"].string("m");
    config.size = size == "s" ? .8f : size == "l" ? 1.25f : size == "xl" ? 1.5f : 1;
    const std::string spacing = layout["barSpacing"].string("normal");
    config.spacing = spacing == "tight" ? .5f : spacing == "wide" ? 1.6f : 1;
    config.opacity = static_cast<float>(std::atoi(layout["barOpacity"].string("50").c_str())) / 100;
    const std::string glow = layout["barGlow"].string("medium");
    config.glow = glow == "off" ? 0 : glow == "low" ? .5f : glow == "high" ? 1.6f : 1;
    std::string accent = layout["barAccent"].string("auto");
    if (accent == "auto")
        accent = config.design == Bar::Neon ? "magenta" : config.design == Bar::Halo ? "violet" : "blue";
    config.accent = barAccentOf(accent);
    config.names = layout["barNames"].boolean(true);
    config.fade = layout["barFade"].boolean(true);
    config.alternate = layout["barPosition"].string("default") == "alternate";
    const std::string speed = layout["barSpeed"].string("smooth");
    config.focusMs = speed == "instant" ? 0 : speed == "fast" ? 110 : speed == "cinematic" ? 520 : 260;
    const std::string hide = layout["barHide"].string("auto");
    config.hideMs = hide == "auto" ? (config.design == Bar::Fade ? 8000 : 0) : std::atoi(hide.c_str()) * 1000;
    return config;
}
// Home's row of apps drawn as the app bar (never the Apps page's circles: appsPage()).
inline bool barRow(const CardRow &row, bool /*named*/ = false) {
    return isApps(row) && !appsPage() && barMode();
}
inline bool barVertical() {
    return bar().design == Bar::Vertical;
}
// The bar's icon side and gap at the chosen size and spacing.
inline float barIcon() {
    float base = 104;
    switch (bar().design) {
    case Bar::Horizon:
        base = 84;
        break;
    case Bar::Cards:
    case Bar::Halo:
        base = 150;
        break;
    case Bar::Neon:
        base = 116;
        break;
    case Bar::Vertical:
        base = 84;
        break;
    case Bar::Fade:
        base = 72;
        break;
    default:
        break;
    }
    return std::round(base * 1.25f * bar().size); // a quarter larger than the reference's proportions: read from the sofa
}
inline float barGap() {
    float base = 22;
    switch (bar().design) {
    case Bar::Horizon:
    case Bar::Fade:
        base = 60;
        break;
    case Bar::Cards:
    case Bar::Circles:
        base = 30;
        break;
    case Bar::Neon:
        base = 14;
        break;
    case Bar::Vertical:
        base = 18;
        break;
    case Bar::Halo:
        base = 44;
        break;
    default:
        break;
    }
    return std::round(base * bar().spacing);
}
// Where a horizontal bar's icons stand: clear of the screen's foot, or under the top bar.
inline float barTop() {
    if (bar().alternate)
        return bar().design == Bar::Pills ? 250 : 176;
    float margin = 96;
    switch (bar().design) {
    case Bar::Horizon:
        margin = 52;
        break;
    case Bar::Cards:
        margin = 130;
        break;
    case Bar::Halo:
        margin = 170;
        break;
    case Bar::Fade:
        margin = 76;
        break;
    default:
        break;
    }
    return kit::canvas::height - margin - barIcon();
}
// The bar's item `column`, before the row's scroll ("rx", along the bar's own axis).
inline Rect barItem(const CardRow &row, size_t column) {
    const float side = barIcon(), pitch = side + barGap();
    const float count = static_cast<float>(row.cards.size());
    if (barVertical()) {
        const float content = count * pitch - barGap();
        const float top = std::max(176.0f, (kit::canvas::height - content) / 2);
        const float x = bar().alternate ? 64 : kit::canvas::width - 64 - side;
        return {x, top + static_cast<float>(column) * pitch, side, side};
    }
    float left;
    if (bar().design == Bar::Halo) {
        left = kit::canvas::width / 2 - side / 2; // the focus is brought to the middle
    } else {
        const float content = count * pitch - barGap();
        const float room = kit::canvas::width - 2 * kit::canvas::safeX;
        left = content <= room ? (kit::canvas::width - content) / 2 : kit::canvas::safeX;
    }
    return {left + static_cast<float>(column) * pitch, barTop(), side, side};
}
// The bar's scroll target with focus on `column`: the carousel keeps the focus in the middle, the
// stack scrolls when it is taller than the screen, and a bar wider than the screen follows the
// focus as Home's rows do.
inline float barScrollTarget(const CardRow &row, size_t column) {
    const float side = barIcon(), pitch = side + barGap();
    const size_t count = row.cards.size();
    if (bar().design == Bar::Halo)
        return -static_cast<float>(column) * pitch;
    const float content = static_cast<float>(count) * pitch - barGap();
    if (barVertical()) {
        const float room = std::max(0.0f, content - (kit::canvas::height - 236));
        const float keep = static_cast<float>(std::min<size_t>(column, 3));
        return -std::min(std::max(0.0f, (static_cast<float>(column) - keep) * pitch), room);
    }
    if (content <= kit::canvas::width - 2 * kit::canvas::safeX)
        return 0;
    return kit::geometry::rowScrollTarget(static_cast<int>(column), static_cast<int>(count), side, barGap());
}
// Home's row of apps drawn as tiles: Classic, Liquid Glass and Ribbon, never the Apps page (`named`),
// and never under an app bar.
inline bool tiles(const CardRow &row, bool /*named*/ = false) {
    const Style s = style();
    return isApps(row) && !appsPage() && (s == Style::Classic || s == Style::Glass || s == Style::Ribbon) && !barMode();
}
// The Ribbon strip: tiles edge to edge on a band that stands clear of the screen's foot.
constexpr float kRibbonTop = 800, kRibbonTileW = 200, kRibbonTileH = 200;

// Fork: Home as a strip of apps (the Ribbon, or an app bar) keeps one row of videos besides them:
// the owner's YouTube subscriptions, or YouTube's trending ones without an account.
inline bool strip() {
    return style() == Style::Ribbon || barMode();
}
inline bool videoRow(const CardRow &row) {
    return row.key == "subs" || row.key == "youtube";
}
// The video row's name, standing clear above the bar (and the Glass Pill Tabs' categories, and a
// focused app's name over it), or above the Ribbon's strip. A bar at the top or down the side
// leaves the screen's foot to the videos.
inline float videoRowLabelY() {
    constexpr float kRowHeight = kit::layout::rowLabelH + kit::layout::rowLabelGap + kit::layout::cardH;
    float above = kRibbonTop;
    if (barMode()) {
        if (barVertical() || bar().alternate)
            return kit::canvas::height - 96 - kRowHeight;
        above = barTop() - (bar().design == Bar::Pills                                ? 116
                            : bar().design == Bar::Horizon || bar().design == Bar::Fade ? 72
                            : bar().design == Bar::Cards || bar().design == Bar::Halo   ? 60
                                                                                        : 24);
    }
    return above - 28 - kRowHeight;
}
// How far the video row is drawn from where Home's row `rowIndex` would stand.
inline float videoRowShift(size_t rowIndex) {
    return videoRowLabelY() - kit::geometry::rowLabelY(static_cast<int>(rowIndex));
}

// ---- Fork: the geometry of home_styles.cpp's layouts ------------------------------------------
// Spotlight: one row of large app tiles along the screen's foot.
constexpr float kSpotSide = 232, kSpotGap = 40, kSpotTop = 1080 - 112 - kSpotSide;
// Minimal Type: the apps' names down the left, one a line; the list follows the focus once it
// passes the third line.
constexpr float kMinimalLeft = 150, kMinimalTop = 176, kMinimalPitch = 112, kMinimalWidth = 1040;
constexpr float kMinimalBottom = 1000;
constexpr size_t kMinimalKeep = 2;
// Side Rail: the menu's width, and where Home's rows start beside it and under the top bar.
constexpr float kRailWidth = 360, kRailContent = 432, kRailTop = 150;
constexpr size_t kRailRowsShown = 3;
// Dashboard Tiles: four columns left of the clock's column; the first app takes two by two.
constexpr float kTilesLeft = 80, kTilesRight = 1456, kTilesTop = 150, kTilesGap = 24, kTilesBottom = 1032;
constexpr float kTileW = (kTilesRight - kTilesLeft - 3 * kTilesGap) / 4, kTileH = 196;
// Poster Carousel: the focused row across the middle, its focus at the centre.
constexpr float kCarouselTitleW = 560, kCarouselTitleH = 315, kCarouselAppSide = 260, kCarouselGap = 44;
constexpr float kCarouselTop = 300;

// Dashboard Tiles' tile `index`, before the scroll: the first app two by two at the top left, the
// next four beside it, then four a line.
inline Rect tileRect(size_t index) {
    if (index == 0)
        return {kTilesLeft, kTilesTop, 2 * kTileW + kTilesGap, 2 * kTileH + kTilesGap};
    size_t k = index - 1, column, line;
    if (k < 4) {
        column = 2 + k % 2;
        line = k / 2;
    } else {
        k -= 4;
        column = k % 4;
        line = 2 + k / 4;
    }
    return {kTilesLeft + static_cast<float>(column) * (kTileW + kTilesGap),
            kTilesTop + static_cast<float>(line) * (kTileH + kTilesGap), kTileW, kTileH};
}
// The tile an arrow (dx, dy) reaches from tile `from` of `count`: of the tiles wholly past that edge,
// the nearest that shares its line (or column), else the nearest at all; `count` when there is none.
// Edges rather than centres decide, so Up from the large tile, whose centre sits below the small
// tiles beside it, finds nothing above it and reaches the top bar.
inline size_t tilesStep(size_t from, size_t count, int dx, int dy) {
    const Rect a = tileRect(from);
    const float ax = a.x + a.w / 2, ay = a.y + a.h / 2;
    size_t best = count;
    float bestScore = 0;
    for (size_t i = 0; i < count; ++i) {
        if (i == from)
            continue;
        const Rect b = tileRect(i);
        const float bx = b.x + b.w / 2, by = b.y + b.h / 2;
        const float along = dx > 0   ? b.x - (a.x + a.w)
                            : dx < 0 ? a.x - (b.x + b.w)
                            : dy > 0 ? b.y - (a.y + a.h)
                                     : a.y - (b.y + b.h);
        if (along < -1)
            continue;
        const float across = dx ? std::fabs(by - ay) : std::fabs(bx - ax);
        const bool shares = dx ? (b.y < a.y + a.h - 1 && b.y + b.h > a.y + 1) : (b.x < a.x + a.w - 1 && b.x + b.w > a.x + 1);
        const float score = along + across / 2 + (shares ? 0 : 100000);
        if (best == count || score < bestScore) {
            best = i;
            bestScore = score;
        }
    }
    return best;
}

// The panel's cards (OLED Care's Home) carry a figure and a bar, so they are wider and taller.
constexpr float kPanelCardW = 420, kPanelCardH = 200;
inline bool isPanel(const CardRow &row) {
    return row.key == "oled";
}
inline float itemWidth(const CardRow &row, bool named = false) {
    if (!appsPage() && styled()) {
        switch (style()) {
        case Style::Spotlight:
            if (isApps(row))
                return kSpotSide;
            break;
        case Style::Minimal:
            if (isApps(row))
                return kMinimalPitch;
            break;
        case Style::Tiles:
            if (isApps(row))
                return kTileW;
            break;
        case Style::Carousel:
            return isApps(row) ? kCarouselAppSide : kCarouselTitleW;
        default:
            break;
        }
    }
    if (barRow(row, named))
        return barIcon();
    if (tiles(row, named))
        return style() == Style::Ribbon ? kRibbonTileW : kit::layout::cardH; // square: the icon whole
    return isApps(row) ? kit::look::appW : isPanel(row) ? kPanelCardW : kit::layout::cardW;
}
// A theme with a dock (look::dock) lays its Home tab out on it: the apps six to a row, the first row
// on a glass capsule with no names, and the feed's rows under them. Other tabs are laid out as ever.
constexpr size_t kDockColumns = 6;
inline bool onDock(const std::string &tabKey) {
    return kit::look::dock && tabKey == "home";
}
// Whether every app circle on the page carries its name: always on the Apps page, and on Home
// while the layout's App names switch is on (its default).
inline bool namesShown(const std::string &tabKey, const Json &layout) {
    return tabKey == "apps" || layout["appNames"].boolean(true);
}
// `named`: a row of apps that carries every name (the Apps page), so the circles stand wider; the
// dock's tiles stand as wide.
inline float itemGap(const CardRow &row, bool named = false) {
    if (!appsPage() && styled()) {
        switch (style()) {
        case Style::Spotlight:
            if (isApps(row))
                return kSpotGap;
            break;
        case Style::Minimal:
            if (isApps(row))
                return 0;
            break;
        case Style::Tiles:
            if (isApps(row))
                return kTilesGap;
            break;
        case Style::Carousel:
            return kCarouselGap;
        default:
            break;
        }
    }
    if (barRow(row, named))
        return barGap();
    if (tiles(row, named))
        return style() == Style::Ribbon ? 0 : kit::layout::cardGap;
    return named && isApps(row) ? kit::look::appGapNamed : kit::layout::cardGap;
}
// Fork: an item's place in one of home_styles.cpp's layouts, before the row's scroll; false where
// the layout keeps Home's own place for it.
inline bool styledItem(const CardRow &row, size_t rowIndex, size_t column, Rect &out) {
    const float c = static_cast<float>(column);
    switch (style()) {
    case Style::Spotlight:
        if (!isApps(row))
            return false;
        out = {kit::canvas::safeX + c * (kSpotSide + kSpotGap), kSpotTop, kSpotSide, kSpotSide};
        return true;
    case Style::Minimal:
        if (!isApps(row))
            return false;
        out = {kMinimalLeft, kMinimalTop + c * kMinimalPitch, kMinimalWidth, kMinimalPitch};
        return true;
    case Style::Tiles:
        if (!isApps(row))
            return false;
        out = tileRect(column);
        return true;
    case Style::Carousel: {
        const float w = itemWidth(row), h = isApps(row) ? kCarouselAppSide : kCarouselTitleH;
        out = {kit::canvas::width / 2 - w / 2 + c * (w + kCarouselGap), kCarouselTop + (kCarouselTitleH - h) / 2, w, h};
        return true;
    }
    case Style::Rail: {
        const float w = itemWidth(row), gap = itemGap(row);
        out = {kRailContent + c * (w + gap),
               kit::geometry::rowItemsY(static_cast<int>(rowIndex)) - kit::layout::rowsTop + kRailTop, w,
               isApps(row) ? kit::look::appH : kit::layout::cardH};
        return true;
    }
    default:
        return false;
    }
}
// Fork: how far past its drawn side an app's icon is decoded (pictures.hpp): to the largest focus
// scale of the layout on show, so the focused icon is never stretched. The app bars grow an icon up
// to 1.3 (Floating Cards), the layouts in home_styles.cpp up to 1.16 (Spotlight), the kit's circles
// and tiles a tenth.
inline float iconHeadroom() {
    return barMode() ? 1.32f : styled() ? 1.2f : 1.1f;
}
// Fork: the side an app's icon is drawn at, before any focus scale: what the view draws and what
// Home asks for ahead of its entrance (home_motion.cpp), so each icon is decoded once.
constexpr float kTileIconShare = .52f, kMinimalPreviewSide = 240;
inline float appIconSide(const CardRow &row, size_t column, bool /*named*/) {
    if (!appsPage()) {
        if (barRow(row))
            return barIcon();
        switch (style()) {
        case Style::Spotlight:
            return kSpotSide;
        case Style::Carousel:
            return kCarouselAppSide;
        case Style::Tiles:
            return std::round(tileRect(column).h * kTileIconShare);
        case Style::Minimal:
            return kMinimalPreviewSide;
        default:
            break;
        }
        if (tiles(row))
            return style() == Style::Ribbon ? kRibbonTileW : kit::layout::cardH;
    }
    return kit::look::appW;
}
// Fork: the row's scroll target ("rx") with focus on `column` in one of those layouts; false where
// Home's own applies. Minimal Type and Dashboard Tiles scroll down rather than along.
inline bool styledScroll(const CardRow &row, size_t column, float &out) {
    const size_t count = row.cards.size();
    switch (style()) {
    case Style::Minimal: {
        if (!isApps(row))
            return false;
        const float room = std::max(0.0f, static_cast<float>(count) * kMinimalPitch - (kMinimalBottom - kMinimalTop));
        const float keep = static_cast<float>(std::min(column, kMinimalKeep));
        out = -std::min(std::max(0.0f, (static_cast<float>(column) - keep) * kMinimalPitch), room);
        return true;
    }
    case Style::Tiles: {
        if (!isApps(row))
            return false;
        const Rect r = tileRect(column);
        out = -std::max(0.0f, r.y + r.h - kTilesBottom);
        return true;
    }
    case Style::Carousel:
        out = -static_cast<float>(column) * (itemWidth(row) + kCarouselGap);
        return true;
    case Style::Rail: {
        const float pitch = itemWidth(row) + itemGap(row);
        const float content = static_cast<float>(count) * pitch - itemGap(row);
        const float room = std::max(0.0f, content - (kit::canvas::width - kit::canvas::safeX - kRailContent));
        const float keep = static_cast<float>(std::min<size_t>(column, 2));
        out = -std::min(std::max(0.0f, (static_cast<float>(column) - keep) * pitch), room);
        return true;
    }
    default:
        return false;
    }
}
// Fork: the stack's target ("sy") in those layouts: the Side Rail's rows rise once focus passes the
// second, until the last is in view; the others hold still. False for Home's own layouts.
inline bool styledStack(size_t row, size_t rows, float &out) {
    if (!styled())
        return false;
    if (style() != Style::Rail) {
        out = 0;
        return true;
    }
    const size_t last = rows > kRailRowsShown ? rows - kRailRowsShown : 0;
    const size_t first = row > 1 ? row - 1 : 0;
    out = -kit::look::rowPitch * static_cast<float>(std::min(first, last));
    return true;
}
inline std::string id(const char *name, size_t row, size_t column) {
    return std::string(name) + ":" + std::to_string(row) + "." + std::to_string(column);
}
inline std::string id(const char *name, size_t index) {
    return std::string(name) + ":" + std::to_string(index);
}
// The pointer's id for an item: "card:<row>:<column>".
inline std::string hit(size_t row, size_t column) {
    return "card:" + std::to_string(row) + ":" + std::to_string(column);
}
// Row n's items on the shared canvas, before the row's own scroll and the stack's offset.
inline Rect item(const CardRow &row, size_t rowIndex, size_t column, bool named = false,
                  bool dock = false) {
    if (barRow(row, named))
        return barItem(row, column);
    Rect styledRect;
    if (!appsPage() && styledItem(row, rowIndex, column, styledRect))
        return styledRect;
    float width = itemWidth(row, named), gap = itemGap(row, named || dock);
    float x = kit::canvas::safeX + static_cast<float>(column) * (width + gap);
    if (tiles(row, named) && style() == Style::Ribbon)
        return {x, kRibbonTop, width, kRibbonTileH};
    if (videoRow(row) && strip())
        return {x, videoRowLabelY() + kit::layout::rowLabelH + kit::layout::rowLabelGap, width, kit::layout::cardH};
    return {x,
            dock ? kit::geometry::dockItemsY(static_cast<int>(rowIndex))
                 : kit::geometry::rowItemsY(static_cast<int>(rowIndex)),
            width,
            isApps(row) && !tiles(row, named) ? kit::look::appH
            : isPanel(row)                    ? kPanelCardH
                                              : kit::layout::cardH};
}
// The Apps page by kind starts at layout::appsTop and holds this many rows whole.
inline size_t kindRowsVisible() {
    return static_cast<size_t>((kit::canvas::height - kit::layout::appsTop) / kit::look::rowPitch);
}
// Its scroll target while focus is on kind row `row` of `rows`: the rows keep their place until
// focus passes the second, then the page follows so the next row stays in view, and the last rows
// end flush with the screen.
inline float kindStackTarget(size_t row, size_t rows) {
    size_t last = rows > kindRowsVisible() ? rows - kindRowsVisible() : 0;
    size_t first = row > 1 ? row - 1 : 0;
    return -kit::look::rowPitch * static_cast<float>(std::min(first, last));
}
} // namespace home
} // namespace nativetv
