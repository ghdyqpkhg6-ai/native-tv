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
// Fork: the rows of YouTube videos: the owner's subscriptions, or YouTube's trending ones without an
// account.
inline bool videoRow(const CardRow &row) {
    return row.key == "subs" || row.key == "youtube";
}

// The panel's cards (OLED Care's Home) carry a figure and a bar, so they are wider and taller.
constexpr float kPanelCardW = 420, kPanelCardH = 200;
inline bool isPanel(const CardRow &row) {
    return row.key == "oled";
}
inline float itemWidth(const CardRow &row, bool named = false) {
    (void)named;
    return isApps(row)              ? kit::look::appW
           : isPanel(row)           ? kPanelCardW
           : kit::look::floating    ? kit::layout::wideCardW
                                    : kit::layout::cardW;
}
inline float itemHeight(const CardRow &row) {
    return isApps(row)              ? kit::look::appH
           : isPanel(row)           ? kPanelCardH
           : kit::look::floating    ? kit::layout::wideCardH
                                    : kit::layout::cardH;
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
    if (kit::look::floating) // whole items fill the width, with or without names
        return isApps(row) ? kit::look::appGapNamed : isPanel(row) ? kit::layout::cardGap : kit::layout::wideCardGap;
    return named && isApps(row) ? kit::look::appGapNamed : kit::layout::cardGap;
}
// How far past its drawn side an app's icon is decoded (pictures.hpp): to the focus scale, so the
// focused icon is never stretched.
inline float iconHeadroom() {
    return 1.1f;
}
// The side an app's icon is drawn at, before any focus scale: what the view draws and what Home
// asks for ahead of its entrance (home_motion.cpp), so each icon is decoded once.
inline float appIconSide(const CardRow &, size_t, bool) {
    return kit::look::appW;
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
    float width = itemWidth(row, named), gap = itemGap(row, named || dock);
    float x = kit::canvas::safeX + static_cast<float>(column) * (width + gap);
    return {x,
            dock ? kit::geometry::dockItemsY(static_cast<int>(rowIndex))
                 : kit::geometry::rowItemsY(static_cast<int>(rowIndex)),
            width, itemHeight(row)};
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

// The recent apps' cards at rest. In a floating theme four of them fill the page's width.
constexpr float kRecentW = 320, kRecentGap = 24, kRecentTop = 340;
constexpr float kWideRecentW = 410, kWideRecentGap = 40, kWideRecentTop = 300;
inline Rect recentCard(size_t index) {
    const bool wide = kit::look::floating;
    const float width = wide ? kWideRecentW : kRecentW, gap = wide ? kWideRecentGap : kRecentGap;
    return {kit::canvas::safeX + static_cast<float>(index) * (width + gap), wide ? kWideRecentTop : kRecentTop, width,
            std::round(width * 9 / 16)};
}

// ---- A floating theme's pages (look::floating) --------------------------------------------------
//
// Home rests its row of apps low on the wallpaper, over the tabs' capsule, with a second row above it when
// there is one. The other pages start under their name. On the Apps page a kind with more apps than
// look::columns continues on the next row, which has no name and so sits closer.

// How far row `index` stands above its place on the even pitch.
inline float rowsUp(const std::vector<CardRow> &rows, size_t index) {
    if (!kit::look::floating)
        return 0;
    size_t continued = 0;
    for (size_t r = 1; r <= index && r < rows.size(); ++r)
        continued += isApps(rows[r]) && rows[r].title.empty() ? 1 : 0;
    return static_cast<float>(continued) * (kit::layout::rowLabelH + kit::look::labelGap);
}
// What a page adds to its rows' own places: `hero` when a title's lines stand over Home's first row.
inline float pageTop(const std::string &tabKey, size_t rows, bool hero) {
    if (!kit::look::floating)
        return tabKey == "apps" ? kit::layout::appsTop - kit::look::homeTop : 0;
    if (tabKey != "home")
        return kit::look::kindsTop - kit::look::homeTop;
    return hero || rows < 2 ? 0 : -kit::look::rowPitch;
}
// The top of row `index`'s name, before the page's scroll, and the foot of its items' names.
inline float rowTop(const std::vector<CardRow> &rows, size_t index, float top) {
    return kit::geometry::rowLabelY(static_cast<int>(index)) - rowsUp(rows, index) + top;
}
inline float rowFoot(const std::vector<CardRow> &rows, size_t index, float top) {
    return rowTop(rows, index, top) + kit::layout::rowLabelH + kit::look::labelGap + itemHeight(rows[index]) +
           (isApps(rows[index]) ? kit::layout::appNameGap + kit::type::labelM.line : 0);
}
// The scroll target while focus is on `row`: the next row stays in view over the capsule, and the page never
// scrolls further than brings the focused row to its top.
inline float floatingStackTarget(const std::vector<CardRow> &rows, size_t row, float top) {
    if (row >= rows.size())
        return 0;
    const float foot = rowFoot(rows, std::min(row + 1, rows.size() - 1), top);
    const float over = std::max(0.0f, foot - (kit::layout::capsuleTop - kit::space::x16));
    return -std::min(over, rowTop(rows, row, top) - rowTop(rows, 0, top));
}
// Rows are not cut by the page's name or the capsule: they fade before they reach either.
inline float rowFade(const std::vector<CardRow> &rows, size_t index, float top, float stack) {
    if (!kit::look::floating)
        return 1;
    const float at = rowTop(rows, index, top) + stack, first = rowTop(rows, 0, top);
    const float items = at + kit::layout::rowLabelH + kit::look::labelGap;
    const float above = (at - (first - kit::space::x64)) / kit::space::x48;
    const float below = (kit::layout::capsuleTop + kit::space::x24 - items) / 120;
    return kit::focus::clamp01(std::min(above, below));
}
// An item past the safe margins fades with the part of it that is outside.
inline float edgeFade(const Rect &item) {
    if (!kit::look::floating)
        return 1;
    const float outside = std::max(kit::canvas::safeX - item.x,
                                   item.x + item.w - (kit::canvas::width - kit::canvas::safeX));
    return 1 - kit::focus::clamp01((outside - 2) / (item.w * .5f));
}
// The focused size of a row's items and their corner, for the one frame that glides between them.
inline float focusScale(const CardRow &row) {
    return isPanel(row) ? 1 : isApps(row) ? kit::motion::scale::app : kit::motion::scale::card;
}
inline float itemRadius(const CardRow &row) {
    return isApps(row)    ? (kit::look::appRadius < 0 ? kit::look::appH / 2 : kit::look::appRadius)
           : isPanel(row) ? kit::radius::lg
                          : kit::radius::md;
}
} // namespace home
} // namespace nativetv
