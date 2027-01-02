#pragma once
#include "core/json.hpp"
#include "core/operations.hpp"
#include <string>
#include <utility>
#include <vector>

namespace nativetv {
struct Command {
    Operation operation = Operation::None;
    std::string route;
    Json body;
    bool confirm = false;
    bool empty() const {
        return operation == Operation::None && route.empty();
    }
};
Command post(Operation operation, const Json &body, bool confirm = false);
Command control(const std::string &action, const Json &value = Json(), bool confirm = false);
Command navigate(const std::string &route);
Json fields(std::initializer_list<std::pair<std::string, Json>> values);
struct MenuRow {
    std::string label, value, hint, image;
    Command command;
    bool heading = false;
    // What OK does, in a few words, where "Turn off" or "Change" would not say it.
    std::string action = std::string();
    // 1 or 0 for a switch whose value is not On or Off (a timer, a tile), -1 for anything else.
    int state = -1;
    // A row that steps through values: each value it can read, with the command that sets it, in
    // the order OK steps through them. Empty for a row that is not a stepper.
    std::vector<std::pair<std::string, Command>> choices =
        std::vector<std::pair<std::string, Command>>();
    // A switch's way back: the command that sets the other state, where it is not `command` with
    // its flag turned over (which is what the Settings screen uses when this is empty).
    Command reverse = Command();
    // On a heading with no label: the title of the subsection that starts here, for the Settings
    // screen's tabs. Rows keep their order, so a model with no subsections is one list.
    std::string page = std::string();
};
struct Card {
    std::string id, kind, title, subtitle, image, backdrop;
    Json data;
    Command command;
    bool hidden = false; // an app hidden from Home, listed (dimmed, last) only while Home's apps are edited
};
struct CardRow {
    std::string key, title;
    std::string group; // the kind of the apps in an "app" row, while the apps are sorted by kind
    bool posters = false;
    bool appsPage = false; // the apps of the Apps page's list, which hides its own apps, not Home's
    std::vector<Card> cards;
};
struct Tab {
    std::string key, title;
    Operation operation = Operation::None;
};
// The rows of apps by kind cut into rows of `columns`: a kind's first row keeps its name, the ones it continues
// on have none. joinKindRows puts them together again; `focused`, a row's index, follows its row.
std::vector<CardRow> wrapKindRows(const std::vector<CardRow> &rows, size_t columns);
void joinKindRows(std::vector<CardRow> &rows, size_t &focused);
// `oneScroll`: Home itself holds the apps and the inputs (a theme with a dock), so they have no tab.
std::vector<Tab> homeTabs(const Json &catalogue, bool oneScroll = false);
std::vector<CardRow> homeRows(const std::string &tab, const Json &catalogue, const Json &discover,
                              const Json &guide);
// Home for a theme with no feed (no top picks, no hero): Your apps, the inputs, and the panel's
// figures as cards when `stats` carries them (an OLED TV's). Nothing here asks TMDB or YouTube.
std::vector<CardRow> compactHomeRows(const Json &catalogue, const Json &guide, const Json &stats);
// Home for a theme with a dock, as one scroll. The dock is Home's first apps with Search (when
// `search`) and Settings in the last of its six places; under it come the Apps page's rows, a kind
// each, then the top picks, the inputs and the rest of the feed. An app that only Home shows and the
// dock has no room for is on a row of its own, so none is out of reach.
std::vector<CardRow> dockRows(const Json &catalogue, const Json &discover, const Json &guide, bool search);
// The ids hidden from a list of the layout: "app" (Home's apps), "dev", "ch", or "appsTab" (the Apps
// tab's own apps; a catalogue from before it had a list hides there what Home hides).
Json hiddenIds(const Json &catalogue, const std::string &list);
// The apps as one row, in the kinds' order when they are sorted by kind: Home's "Your apps" (`list`
// "app", the apps hidden on Home) or the Apps tab's (`list` "appsTab", its own hidden apps). With
// `withHidden` the apps hidden from that list follow, flagged, so that editing can show them again.
CardRow appsRow(const Json &catalogue, const Json &guide, bool withHidden,
                const std::string &list = "app");
// The kind an app card is grouped under (LG Home is "tv").
std::string kindOf(const Card &card);
// The order to save for the apps after the visible cards were moved: `shown` is the ids on screen
// in their new order; ids the row does not show (hidden ones) keep their places in `order`.
std::vector<std::string> orderAfterMove(const Json &order, const std::vector<std::string> &shown);
std::string artwork(const Json &item, bool hero = false);
std::string titleFacts(const Json &item, bool withKind = true);
std::string pictureLabel(const Json &picture);
std::vector<Tab> dashboardTabs();
std::vector<MenuRow> dashboardRows(const std::string &tab, const Json &data, const Json &caps,
                                   const std::string &sub = "");
std::vector<MenuRow> setupRows(const std::string &step, const Json &state);
std::string setupTitle(const std::string &step);
} // namespace nativetv
