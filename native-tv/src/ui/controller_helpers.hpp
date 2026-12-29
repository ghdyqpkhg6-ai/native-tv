#pragma once
#include "ui/application.hpp"
#include <algorithm>

namespace nativetv {
namespace {
inline size_t clampIndex(size_t value, size_t count) {
    return count ? std::min(value, count - 1) : 0;
}
// The bar's round buttons from left to right as a floating theme draws them: search, profile, settings.
inline std::vector<size_t> buttonStops(const ViewState &state) {
    std::vector<size_t> stops;
    if (state.titleSearch())
        stops.push_back(state.home.tabs.size() + 2);
    if (state.catalogue["profiles"].size())
        stops.push_back(state.home.tabs.size());
    stops.push_back(state.home.tabs.size() + 1);
    return stops;
}
inline std::vector<size_t> navigationStops(const ViewState &state) {
    std::vector<size_t> stops;
    for (size_t i = 0; i < state.home.tabs.size(); ++i)
        stops.push_back(i);
    // The avatar opens Who's watching?, where the one profile's name and colour are edited too.
    if (state.catalogue["profiles"].size())
        stops.insert(stops.begin(), state.home.tabs.size());
    // Search is drawn left of the gear (Quick settings), so the focus reaches it first.
    if (state.titleSearch())
        stops.push_back(state.home.tabs.size() + 2);
    stops.push_back(state.home.tabs.size() + 1);
    return stops;
}
// The stops Left and Right move between from `nav`: the whole bar, or in a floating theme the buttons at the
// top or the tabs at the foot, whichever holds the focus.
inline std::vector<size_t> barStops(const ViewState &state, size_t nav) {
    if (!kit::look::floating)
        return navigationStops(state);
    if (nav >= state.home.tabs.size())
        return buttonStops(state);
    std::vector<size_t> tabs;
    for (size_t i = 0; i < state.home.tabs.size(); ++i)
        tabs.push_back(i);
    return tabs;
}
inline MenuRow option(const std::string &label, const Command &command,
                      const std::string &value = "", const std::string &hint = "") {
    return {label, value, hint, "", command};
}
} // namespace
} // namespace nativetv
