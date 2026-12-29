#pragma once
#include "ui/kit/focus.hpp"
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

// Layout boxes at rest on the 1920x1080 canvas (spec section 3), as plain functions of the
// layout tokens. tests/kit.cpp checks them against design/metrics.json, the kit's record of the
// same boxes (measured from the CSS prototype at first, kept by hand since).
namespace nativetv {
namespace kit {
namespace geometry {
constexpr float clamp(float value, float low, float high) {
    return value < low ? low : value > high ? high : value;
}

// Where a theme with drift sits its whole scene, in whole pixels, at a minute of the day: an orbit
// of the given radii whose axes have periods of 20 and 13 minutes, so the path does not close and
// no edge rests on one pixel row for long. Whole pixels keep text sharp; the fastest axis moves
// at most 3 px between two minutes. Radii of 0 give no drift.
struct Drift {
    float x, y;
};
inline Drift driftAt(int minuteOfDay, float radiusX, float radiusY) {
    const double turn = 6.283185307179586;
    return {static_cast<float>(std::round(radiusX * std::sin(turn * minuteOfDay / 20.0))),
            static_cast<float>(std::round(radiusY * std::sin(turn * minuteOfDay / 13.0)))};
}

// A floating theme (look::floating) has no bar across the top: the clock or the page's name stands at the top
// left, the round buttons end at the top right, level with the name, and the tabs sit in a capsule at the
// foot of the screen.
inline Rect headTitle() {
    return {canvas::safeX, layout::headTop, 1200, type::headline.line};
}
// The place of a round button at the top right, counted from the edge.
inline Rect headButton(int fromRight) {
    return {canvas::width - canvas::safeX - look::barButton * static_cast<float>(fromRight + 1) -
                layout::headGap * static_cast<float>(fromRight),
            layout::headTop + (type::headline.line - look::barButton) / 2, look::barButton, look::barButton};
}
inline Rect clockLarge() {
    return {canvas::safeX, layout::clockLargeTop, 900, type::clockLarge.line};
}
inline Rect date() {
    return {canvas::safeX + 4, layout::clockLargeTop + type::clockLarge.line, 900, type::bodyL.line};
}
// The clock beside the buttons, on the pages whose name stands at the top left.
inline Rect headClock(int buttons) {
    const Rect last = headButton(buttons - 1);
    return {last.x - layout::clockGap - 200, layout::headTop + (type::headline.line - type::clock.line) / 2, 200,
            type::clock.line};
}
// The capsule around the tabs' boxes.
inline Rect capsule(const std::vector<Rect> &tabs) {
    return {tabs.front().x - layout::capsulePad, layout::capsuleTop,
            tabs.back().x + tabs.back().w - tabs.front().x + 2 * layout::capsulePad, layout::capsuleH};
}

// Top bar. A theme sets its height, top and the size of its round buttons; with look::barCentred
// the tabs sit in a capsule at the middle of the bar instead of after the avatar.
inline Rect avatar() {
    if (look::floating)
        return headButton(1);
    return {canvas::safeX, look::barTop + (look::barH - look::barButton) / 2, look::barButton,
            look::barButton};
}
inline float tabsLeft() {
    return canvas::safeX + look::barButton + layout::avatarGap;
}
constexpr float tabWidth(float textWidth) {
    return textWidth + 2 * layout::tabPad;
}
// Tabs touch; each is its text plus the pad on both sides. Centred, they are centred as a group.
inline std::vector<Rect> tabRects(const std::vector<float> &textWidths) {
    std::vector<Rect> rects;
    float x = tabsLeft();
    if (look::floating) {
        float total = 0;
        for (float width : textWidths)
            total += width + 2 * layout::capsuleTabPad;
        x = std::round((canvas::width - total) / 2);
        for (float width : textWidths) {
            rects.push_back({x, layout::capsuleTop + layout::capsulePad, width + 2 * layout::capsuleTabPad,
                             layout::capsuleH - 2 * layout::capsulePad});
            x += width + 2 * layout::capsuleTabPad;
        }
        return rects;
    }
    if (look::barCentred) {
        float total = 0;
        for (float width : textWidths)
            total += tabWidth(width);
        x = (canvas::width - total) / 2;
    }
    for (float width : textWidths) {
        rects.push_back({x, look::barTop, tabWidth(width), look::barH});
        x += tabWidth(width);
    }
    return rects;
}
// The pill spans two independently animated edges.
inline Rect pill(float left, float right) {
    if (look::floating)
        return {left, layout::capsuleTop + layout::capsulePad, right - left,
                layout::capsuleH - 2 * layout::capsulePad};
    return {left, look::barTop, right - left, look::barH};
}
inline Rect brand() {
    return {canvas::width - canvas::safeX - layout::brandW,
            look::barTop + (look::barH - type::labelL.line) / 2, layout::brandW, type::labelL.line};
}
// The clock ends where the name begins; in a theme that leaves the name out, at the margin.
inline Rect clock() {
    return {(look::brand ? brand().x - layout::brandGap : canvas::width - canvas::safeX) - layout::clockW,
            look::barTop + (look::barH - type::clock.line) / 2, layout::clockW, type::clock.line};
}
inline Rect settingsButton() {
    if (look::floating)
        return headButton(0);
    return {clock().x - layout::clockGap - look::barButton,
            look::barTop + (look::barH - look::barButton) / 2, look::barButton, look::barButton};
}

// Hero block, bottom-left of Home. A page laid out on a dock (`dock`, home::onDock) puts it at the
// theme's look::heroTop, near the top; the other pages of that theme keep it where it is.
inline Rect heroSource(bool dock = false) {
    return {canvas::safeX, dock ? look::heroTop : layout::heroSourceTop, layout::heroW,
            layout::heroSourceH};
}
inline Rect heroTitle(bool dock = false) {
    return {canvas::safeX, heroSource(dock).y + layout::heroSourceH + layout::heroTitleGap,
            layout::heroW, layout::heroTitleH};
}
inline Rect heroSubtitle(bool dock = false) {
    return {canvas::safeX, heroTitle(dock).y + layout::heroTitleH + layout::heroSubGap,
            layout::heroW, layout::heroSubH};
}
// Two lines of description, or an app's key hint, under the facts.
inline Rect heroDescription(bool dock = false) {
    return {canvas::safeX, heroSubtitle(dock).y + layout::heroSubH + layout::heroDescGap,
            layout::heroDescW, layout::heroDescH};
}
// Pagination slots end at the right margin.
inline Rect dotSlot(int index, int count = layout::dotSlots, bool dock = false) {
    return {canvas::width - canvas::safeX - count * layout::dotSlotW + index * layout::dotSlotW,
            dock ? look::dotsTop : layout::dotsTop, layout::dotSlotW, layout::dotSlotH};
}

// Home rows: label, then items look::labelGap below it, one look::rowPitch per row.
// The first row sits at the theme's look::homeTop: under the hero (layout::rowsTop) for a theme with
// a feed, near the top for one without.
inline float rowLabelY(int row) {
    return look::homeTop + look::rowPitch * row;
}
inline float rowItemsY(int row) {
    return rowLabelY(row) + layout::rowLabelH + look::labelGap;
}
inline Rect rowLabel(int row) {
    return {canvas::safeX, rowLabelY(row), canvas::width - canvas::safeX, layout::rowLabelH};
}
// A theme with a dock (look::dock) sits Home's rows on look::dockTop, one look::dockPitch apart. The
// first row, the dock itself, rests on a glass capsule; the rows after it carry no label unless they
// are the feed's.
inline float dockItemsY(int row) {
    return look::dockTop + look::dockPitch * row;
}
inline float dockLabelY(int row) {
    return dockItemsY(row) - layout::rowLabelH - look::labelGap;
}
inline Rect dockCapsule() {
    return {canvas::safeX / 2, look::dockTop - look::dockPad, canvas::width - canvas::safeX,
            look::appH + 2 * look::dockPad};
}
// The stack offset while focus is on `row`: the dock rests at 0; one row down the page rises by
// look::dockRise, so the dock is the top row of the grid, and then by a pitch per row.
inline float dockStackTarget(int row) {
    return row <= 0 ? 0 : -(look::dockRise + look::dockPitch * (row - 1));
}
inline Rect card(int row, int index) {
    return {canvas::safeX + index * (layout::cardW + layout::cardGap), rowItemsY(row),
            layout::cardW, layout::cardH};
}
inline Rect inputTile(int row, int index) {
    return card(row, index);
}
inline Rect appCircle(int row, int index) {
    return {canvas::safeX + index * (look::appW + layout::appGap), rowItemsY(row), look::appW,
            look::appH};
}
// Width of a row's content, without the trailing gap.
constexpr float rowContentWidth(int count, float itemWidth, float gap) {
    return count <= 0 ? 0 : count * (itemWidth + gap) - gap;
}
// Horizontal scroll target (<= 0): focus stays in the 4th slot once it passes it.
inline float rowScrollTarget(int focus, int count, float itemWidth, float gap) {
    float pitch = itemWidth + gap, keep = static_cast<float>(std::min(focus, layout::rowKeep));
    float room = std::max(0.0f, rowContentWidth(count, itemWidth, gap) -
                                    (canvas::width - 2 * canvas::safeX));
    return -clamp((focus - keep) * pitch, 0, room);
}
// Vertical snap: the whole stack moves one row pitch per content row; the bar keeps it at 0.
inline float stackTarget(int contentRow) {
    return contentRow <= 0 ? 0 : -look::rowPitch * contentRow;
}
// Everything the stack offset `y` (<= 0) drives while the rows scroll over the hero.
// scrimOpacity multiplies alpha::scrimStrong, so the veil tops out at .86 * .84.
struct HeroParallax {
    float textY, textAlpha, artY, scrimOpacity;
};
constexpr float scrimMaxOpacity = .84f;
inline HeroParallax heroParallax(float y) {
    return {y * .5f, 1 - focus::clamp01(-y / 150), y * .12f,
            focus::clamp01(-y / look::rowPitch) * scrimMaxOpacity};
}

// Page heads (Live, Settings, the catalogue). The Apps page has none: it starts at layout::appsTop.
constexpr Rect pageTitle(float textWidth) {
    return {canvas::safeX, layout::pageTitleTop, textWidth, type::headline.line};
}
constexpr Rect pageSubtitle(float textWidth) {
    return {canvas::safeX, layout::pageSubTop, textWidth, type::body.line};
}
constexpr Rect appTile(int index) {
    return {canvas::safeX + (index % layout::tileCols) * layout::tilePitchX,
            layout::appsTop + (index / layout::tileCols) * layout::tilePitchY, layout::tileW,
            layout::tileH};
}
// The Homebrew catalogue's banners: 16:9 tiles, six to a row, three rows above its strip.
inline float bannerTop() {
    return look::floating ? layout::groupTop + space::x24 : layout::bannerTop;
}
inline float gridTop() {
    return look::floating ? layout::groupTop + space::x24 : layout::gridTop;
}
inline Rect banner(int index) {
    return {canvas::safeX + (index % layout::tileCols) * (layout::bannerW + layout::bannerGapX),
            bannerTop() + (index / layout::tileCols) * (layout::bannerH + layout::bannerGapY),
            layout::bannerW, layout::bannerH};
}
inline Rect statCard(int index) {
    return {canvas::safeX + (index % layout::statCols) * (layout::statW + layout::statGapX),
            gridTop() + (index / layout::statCols) * (layout::statH + layout::statGapY),
            layout::statW, layout::statH};
}

// Settings: a clipped list and a detail panel.
constexpr Rect settingsViewport() {
    return {canvas::safeX, layout::listTop, layout::listW, layout::listH};
}
constexpr float settingsRowPitch() {
    return layout::srowH + layout::srowGap;
}
// List content starts 8 px inside the viewport.
constexpr Rect settingsRow(int index) {
    return {canvas::safeX, layout::listTop + layout::srowGap + index * settingsRowPitch(),
            layout::listW, layout::srowH};
}
// Scroll target (<= 0): the list follows once focus passes the 4th row.
inline float settingsScrollTarget(int focus, int count) {
    float content = count * settingsRowPitch() + 2 * layout::srowGap;
    float room = std::max(0.0f, content - (layout::listH + 2 * layout::srowGap));
    return -clamp((focus - 3) * settingsRowPitch(), 0, room);
}
inline Rect detailPanel() {
    if (look::floating)
        return {layout::panelX, layout::groupTop, layout::panelW, layout::panelH};
    return {layout::panelX, layout::panelY, layout::panelW, layout::panelH};
}

// Keyboard: key rows start at (originX, originY); key widths vary, the gap does not.
constexpr float keyRowPitch() {
    return layout::keyH + layout::keyGap;
}
inline float keyWidth(const std::string &key) {
    if (key == "shift" || key == "delete")
        return layout::keyWide;
    if (key == "space")
        return layout::keySpace;
    if (key == "done")
        return layout::keyDone;
    return layout::keyW;
}
inline std::vector<Rect> keyRow(float originX, float originY, int row,
                                const std::vector<std::string> &keys) {
    std::vector<Rect> rects;
    float x = originX, y = originY + row * keyRowPitch();
    for (const auto &key : keys) {
        rects.push_back({x, y, keyWidth(key), layout::keyH});
        x += keyWidth(key) + layout::keyGap;
    }
    return rects;
}
} // namespace geometry
} // namespace kit
} // namespace nativetv
