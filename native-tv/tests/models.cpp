#include "domain/models.hpp"
#include "ui/keyboard.hpp"
#include <algorithm>
#include <cstdio>
#include <stdexcept>

using namespace nativetv;
namespace {
int checks = 0;
void check(bool condition, const char *message) {
    ++checks;
    if (!condition)
        throw std::runtime_error(message);
}
const MenuRow &find(const std::vector<MenuRow> &rows, const std::string &label) {
    for (const auto &row : rows)
        if (row.label == label)
            return row;
    throw std::runtime_error("Missing row: " + label);
}
} // namespace
int main() {
    try {
        Json parsed = Json::parse("{\"title\":\"Café 🌿\",\"items\":[1,true,null]}");
        check(parsed["title"].string() == "Café 🌿", "JSON preserves Unicode");
        // Strict mode, with text json-c 0.18 mistakes for control characters: every length of UTF-8
        // sequence, an escaped quote and backslash before it, and an escape already there.
        Json mixed = Json::parse("{\"a\":\"\\\"é\\\\ € 𝄞 \\u0041\",\"é\":2}");
        check(mixed["a"].string() == "\"é\\ € 𝄞 A" && mixed["é"].number() == 2,
              "Non-ASCII text parses whether it is in a string or a key, beside escapes");
        check(!Json::parse("{\"a\":\"é\",}").isObject() && !Json::parse("{\"a\":\"é\"}/**/").isObject(),
              "Strict mode still refuses a trailing comma and a comment beside non-ASCII text");
        check(parsed["items"].size() == 3, "JSON arrays remain bounded and indexable");
        check(!Json::parse("{broken").valid(), "Malformed JSON is rejected");
        auto videoTitle = [](const std::string &title) {
            Json item = Json::object(), row = Json::object(), items = Json::array(), rows = Json::array(),
                 discover = Json::object();
            item.set("id", Json::text("v1"));
            item.set("title", Json::text(title));
            items.add(item);
            row.set("key", Json::text("subs"));
            row.set("items", items);
            rows.add(row);
            discover.set("rows", rows);
            return homeRows("home", Json::object(), discover, Json::object()).at(0).cards.at(0).title;
        };
        check(videoTitle("Caf\xc3\xa9 \xe2\x80\x93 it\xe2\x80\x99s open 24/7") ==
                      "Caf\xc3\xa9 \xe2\x80\x93 it\xe2\x80\x99s open 24/7" &&
                  videoTitle("\xd8\xaf\xd8\xb1\xd8\xb3 | 34").empty() &&
                  videoTitle("\xd8\xaf\xd8\xb1\xd8\xb3 | Street food - \xf0\x9f\x8e\xb5") == "Street food",
              "A video's title keeps the words the TV can write, and is left out without any");
        check(Json::numeric(1).string() == "1" && Json::parse("{\"port\":3.0}")["port"].string() == "3" &&
                  Json::numeric(-2.5).string() == "-2.5",
              "A whole number reads without a decimal point");
        check(Json::parse("[\"a\\nb\",\"\\u00e9\",\"\\ud83c\\udf3f\"]")[0].string() == "a\nb" &&
                  Json::parse("[\"\\u00e9\"]")[0].string() == "\xc3\xa9",
              "Escapes parse, \\n and \\u00e9 included");
        for (const char *loose : {"[1,]", "{\"a\":1,}", "['a']", "[1] // note", "[NaN]", "[01]",
                                  "[\"a\tb\"]", "[\"\\x\"]", "[1e999]", "[-9223372036854775809]",
                                  "[18446744073709551616]", "[1] [2]", "{a:1}", "[TRUE]"})
            check(!Json::parse(loose).valid(), "Strict JSON rejects what RFC 8259 does not allow");
        check(Json::parse(" [18446744073709551615, -9223372036854775808, 1.5e3] \n").valid(),
              "Numbers at json-c's range limits and surrounding spaces are accepted");
        check(!Json::parse(std::string(8 * 1024 * 1024 + 1, 'x')).valid(),
              "Oversized JSON is rejected");
        Json copy = parsed;
        parsed = Json();
        check(copy["title"].valid(), "JSON ownership survives independent copies");
        check(encode("a b&/é") == "a%20b%26%2F%C3%A9",
              "Query encoding handles UTF-8 and delimiters");
        Keyboard keyboard;
        keyboard.reset("é🌿", 3);
        keyboard.press("left");
        check(keyboard.cursor() == 2, "Cursor moves across a complete UTF-8 code point");
        check(keyboard.erase() && keyboard.value() == "🌿",
              "Backspace removes a complete UTF-8 code point");
        check(keyboard.insert("a") && keyboard.value() == "a🌿", "Insertion respects the cursor");
        check(keyboard.insert("b") && !keyboard.insert("c"),
              "Character limits count Unicode characters");
        check(!keyboard.insert("\n"), "Input excludes control characters");
        keyboard.reset("", 20);
        keyboard.press("shift");
        keyboard.press("a");
        check(keyboard.value() == "A", "Shift changes letter input");
        keyboard.press("symbols");
        check(keyboard.rows()[1][0] == "!", "Symbol layer is available");
        Json catalogue = Json::parse(
            R"({"apps":[{"id":"a","title":"Alpha"},{"id":"b","title":"Beta"}],"devices":[{"id":"hdmi1","name":"Console","port":1}],"channels":[],"order":{"app":["b","a","lg-home"],"dev":["hdmi1"],"ch":[]},"layout":{"rows":["app","dev"],"hidden":{"app":["b"]},"showInputs":true,"showLive":false,"showLgHome":false},"sources":{"channels":0}})");
        auto tabs = homeTabs(catalogue);
        check(tabs.size() == 3 && tabs[2].key == "inputs",
              "Home tabs honor tuner availability and layout");
        auto rows = homeRows("home", catalogue, Json(), Json());
        check(rows.size() == 1 && rows[0].cards.size() == 1 && rows[0].cards[0].id == "a",
              "Hidden apps and LG Home remain hidden");
        // The LG Home tile has a picture in the quiet icon styles alone, and there the other tiles' grey.
        for (const char *style : {"colour", "white", "tinted", "ios"}) {
            Json styled = Json::parse(catalogue.dump()), layout = styled["layout"];
            layout.set("showLgHome", Json::flag(true));
            layout.set("iconStyle", Json::text(style));
            styled.set("layout", layout);
            bool grey = false;
            std::string picture;
            for (const auto &row : homeRows("home", styled, Json(), Json()))
                for (const auto &card : row.cards)
                    if (card.id == "lg-home") {
                        grey = card.data["color"].string() == "#38383B";
                        picture = card.image;
                    }
            check(picture == (std::string(style) == "colour" ? "" : "app:lg-home@" + std::string(style)),
                  "LG Home's tile asks for its picture from the quiet sets alone");
            check(grey == (std::string(style) != "colour"),
                  "LG Home's tile is grey with quiet icons and keeps its own colour otherwise");
        }
        auto inputs = homeRows("inputs", catalogue, Json(), Json());
        check(inputs[0].cards[0].command.body["kind"].string() == "dev",
              "Input launch uses the existing API contract");
        {
            Json withTuner = Json::parse(catalogue.dump());
            withTuner["devices"].add(Json::parse(R"({"id":"livetv","name":"Live TV","input":"livetv"})"));
            withTuner["order"]["dev"].add(Json::text("livetv"));
            auto tuner = homeRows("inputs", withTuner, Json(), Json())[0].cards;
            check(tuner.size() == 2 && tuner[0].subtitle == "HDMI 1" && tuner[1].id == "livetv" &&
                      tuner[1].title == "Live TV" && tuner[1].subtitle.empty() &&
                      tuner[1].command.body["id"].string() == "livetv",
                  "The tuner is an input card named Live TV, with no port under its name");
        }
        Json byKind = Json::parse(
            R"({"apps":[{"id":"a","title":"Alpha","kind":"video"},{"id":"b","title":"Beta","kind":"tools"},{"id":"c","title":"Gamma","kind":"video"}],"devices":[],"channels":[],"order":{"app":["a","b","c"],"dev":[],"ch":[]},"kinds":[{"key":"tools","label":"Tools"},{"key":"video","label":"Movies & TV"}],"layout":{"rows":["app"],"hidden":{"app":[]},"sort":{"app":"kind"},"showLgHome":false},"sources":{"channels":0}})");
        auto kinds = homeRows("apps", byKind, Json(), Json());
        check(kinds.size() == 2 && kinds[0].group == "tools" && kinds[0].title == "Tools" &&
                  kinds[0].cards.size() == 1 && kinds[1].cards.size() == 2 &&
                  kinds[1].cards[1].id == "c",
              "Apps sorted by kind come as one row per kind, in the owner's order");
        auto flat = homeRows("home", byKind, Json(), Json());
        check(flat.size() == 1 && flat[0].cards.size() == 3 && flat[0].cards[0].id == "b",
              "Home's apps row follows the kinds' order");
        // A theme with a dock: Search and Settings take the last places of the first six, and the apps
        // run six to a row.
        Json nine = Json::parse(
            R"({"apps":[{"id":"a1","title":"A1"},{"id":"a2","title":"A2"},{"id":"a3","title":"A3"},{"id":"a4","title":"A4"},{"id":"a5","title":"A5"},{"id":"a6","title":"A6"},{"id":"a7","title":"A7"},{"id":"a8","title":"A8"},{"id":"a9","title":"A9"}],"devices":[{"id":"hdmi1","name":"Console","port":1}],"channels":[],"order":{"app":["a1","a2","a3","a4","a5","a6","a7","a8","a9"],"dev":["hdmi1"],"ch":[]},"layout":{"rows":["app","dev"],"hidden":{"app":[]},"showLgHome":false},"sources":{"channels":0}})");
        auto docked = dockRows(nine, Json(), Json(), true);
        check(docked.size() == 3 && docked[0].key == "app" && docked[0].cards.size() == 6 &&
                  !docked[0].appsPage && docked[0].cards[3].id == "a4" &&
                  docked[0].cards[4].id == "tool:search" && docked[0].cards[5].id == "tool:settings" &&
                  docked[1].appsPage && docked[1].cards.size() == 9 && docked[1].cards[0].id == "a1" &&
                  docked[2].key == "dev" && docked[2].title == "Inputs",
              "One scroll is a dock of four apps, Search and Settings, then every app, then the inputs");
        check(docked[0].cards[4].kind == "app" && docked[0].cards[4].command.route == "search" &&
                  docked[0].cards[5].command.route == "quick",
              "Search and Settings open what the bar's buttons open, and are focused like apps");
        auto noSearch = dockRows(nine, Json(), Json(), false);
        check(noSearch[0].cards.size() == 6 && noSearch[0].cards[4].id == "a5" &&
                  noSearch[0].cards[5].id == "tool:settings",
              "Without title search the dock holds five apps and Settings");
        auto fewApps = dockRows(catalogue, Json(), Json(), true);
        check(fewApps[0].cards.size() == 3 && fewApps[0].cards[0].id == "a" &&
                  fewApps[0].cards[1].id == "tool:search",
              "With fewer apps than the dock holds, Search and Settings follow them");
        check(dockRows(Json(), Json(), Json(), true).empty(), "Without a catalogue there is no dock of tools alone");
        // a2 and a9 are hidden from the Apps page only: a2 is on the dock, a9 would be nowhere.
        Json onlyHome = Json::parse(
            R"({"apps":[{"id":"a1","kind":"video"},{"id":"a2","kind":"video"},{"id":"a3","kind":"tools"},{"id":"a4","kind":"video"},{"id":"a5","kind":"video"},{"id":"a9","kind":"video"}],"kinds":[{"key":"tools","label":"Tools"},{"key":"video","label":"Movies & TV"}],"devices":[{"id":"hdmi1","name":"Console","port":1}],"channels":[],"order":{"app":["a1","a2","a3","a4","a5","a9"],"dev":["hdmi1"],"ch":[]},"layout":{"hidden":{"app":["a1"],"appsTab":["a2","a9"]},"showInputs":false,"showLgHome":false}})");
        Json picks = Json::parse(
            R"({"rows":[{"key":"trending","items":[{"id":1,"title":"One"}]},{"key":"movies","items":[{"id":2,"title":"Two"}]}]})");
        auto split = dockRows(onlyHome, picks, Json(), true);
        check(split.size() == 6 && split[0].cards.size() == 6 && split[0].cards[0].id == "a3" &&
                  split[1].title == "Also on Home" && split[1].cards.size() == 1 && split[1].cards[0].id == "a9" &&
                  !split[1].appsPage && split[2].group == "tools" && split[3].group == "video" &&
                  split[3].cards[0].id == "a1" && split[4].key == "trending" && split[5].key == "movies",
              "Each list hides its own apps, one only Home shows keeps a row, and hidden inputs stay out");
        onlyHome.set("layout", Json::object());
        auto withInputs = dockRows(onlyHome, picks, Json(), true);
        check(withInputs[withInputs.size() - 3].key == "trending" && withInputs[withInputs.size() - 2].key == "dev" &&
                  withInputs.back().key == "movies",
              "The inputs follow the top picks, before the rest of the feed");
        check(homeTabs(onlyHome).size() == 3 && homeTabs(onlyHome, true).size() == 1,
              "One scroll has no Apps or Inputs tab");
        // The Apps page and Home's row have their own hidden apps (`hidden.appsTab` and `hidden.app`):
        // a kind whose apps are all hidden on the page loses its row there, and nothing carries over.
        Json hiddenByKind = Json::parse(
            R"({"apps":[{"id":"a","title":"Alpha","kind":"video"},{"id":"b","title":"Beta","kind":"tools"},{"id":"c","title":"Gamma","kind":"video"}],"devices":[],"channels":[],"order":{"app":["a","b","c"],"dev":[],"ch":[]},"kinds":[{"key":"tools","label":"Tools"},{"key":"video","label":"Movies & TV"}],"layout":{"rows":["app"],"hidden":{"app":[],"appsTab":["b"]},"sort":{"app":"kind"},"showLgHome":false},"sources":{"channels":0}})");
        auto kindRows = homeRows("apps", hiddenByKind, Json(), Json());
        check(kindRows.size() == 1 && kindRows[0].group == "video" && kindRows[0].cards.size() == 2,
              "A kind whose apps are all hidden on the Apps page has no row there");
        auto homeApps = homeRows("home", hiddenByKind, Json(), Json());
        check(homeApps.size() == 1 && homeApps[0].cards.size() == 3,
              "An app hidden on the Apps page is still on Home's row");
        // Kinds longer than a row go on in rows without a name, and are put together again to be moved.
        {
            std::vector<CardRow> kinds(2);
            for (int i = 0; i < 11; ++i) {
                Card card;
                card.id = std::to_string(i);
                kinds[i < 8 ? 0 : 1].cards.push_back(card);
            }
            kinds[0].key = kinds[1].key = "app";
            kinds[0].group = "tools", kinds[0].title = "Tools";
            kinds[1].group = "video", kinds[1].title = "Movies & TV";
            kinds[0].appsPage = kinds[1].appsPage = true;
            auto wrapped = wrapKindRows(kinds, 3);
            check(wrapped.size() == 4 && wrapped[0].title == "Tools" && wrapped[1].title.empty() &&
                      wrapped[2].cards.size() == 2 && wrapped[2].group == "tools" && wrapped[3].title == "Movies & TV",
                  "A kind of eight wraps into rows of three, the first with its name");
            check(std::all_of(wrapped.begin(), wrapped.end(), [](const CardRow &row) { return row.appsPage; }),
                  "Every part of a wrapped kind is still the Apps page's own, which keeps its own hidden list");
            size_t focused = 3;
            joinKindRows(wrapped, focused);
            check(wrapped.size() == 2 && focused == 1 && wrapped[0].cards.size() == 8 && wrapped[0].cards[7].id == "7",
                  "Joined again, the rows are the kinds and the focus is on its own");
        }
        Json hiddenGrid = hiddenByKind;
        hiddenGrid.set("layout", Json::parse(
            R"({"rows":["app"],"hidden":{"app":["c"],"appsTab":["a"]},"showLgHome":false})"));
        auto gridRows = homeRows("apps", hiddenGrid, Json(), Json());
        check(gridRows.size() == 2 && gridRows[0].cards.size() == 1 && gridRows[1].cards.size() == 1 &&
                  gridRows[0].cards[0].id == "b" && gridRows[1].cards[0].id == "c",
              "The Apps page leaves out what it hides, and keeps what only Home hides");
        homeApps = homeRows("home", hiddenGrid, Json(), Json());
        check(homeApps[0].cards.size() == 2 && homeApps[0].cards[0].id == "b" &&
                  homeApps[0].cards[1].id == "a",
              "Home's row leaves out what Home hides, and keeps what only the Apps page hides");
        CardRow pageShown = appsRow(hiddenGrid, Json(), false, "appsTab"),
                pageListed = appsRow(hiddenGrid, Json(), true, "appsTab"),
                homeListed = appsRow(hiddenGrid, Json(), true);
        check(pageShown.cards.size() == 2 && pageListed.cards.size() == 3 &&
                  pageListed.cards[2].id == "a" && pageListed.cards[2].hidden &&
                  !pageListed.cards[0].hidden && homeListed.cards.size() == 3 &&
                  homeListed.cards[2].id == "c" && homeListed.cards[2].hidden,
              "Editing lists the apps hidden from that list last, flagged; otherwise they are left out");
        // A catalogue from before the Apps page had a list hides there what Home hides.
        Json oldCatalogue = hiddenByKind;
        oldCatalogue.set("layout", Json::parse(
            R"({"rows":["app"],"hidden":{"app":["b"]},"showLgHome":false})"));
        check(homeRows("apps", oldCatalogue, Json(), Json())[0].cards.size() == 2,
              "Without an Apps page list the page hides what Home hides");
        Json movedOrder = Json::parse(R"(["a","h","b","c"])");
        std::vector<std::string> moved = orderAfterMove(movedOrder, {"c", "b", "a"});
        check(moved == std::vector<std::string>({"c", "h", "b", "a"}),
              "A moved order keeps the hidden app where it was");
        moved = orderAfterMove(movedOrder, {"a", "b", "c", "n"});
        check(moved.size() == 5 && moved[4] == "n", "An app the order did not list follows it");
        Json feed = Json::parse(
            R"({"rows":[{"key":"netflix","items":[{"id":42,"type":"tv","title":"A title","year":"2026","rating":8.5,"backdrop":"/abc.jpg"}]}]})");
        rows = homeRows("home", catalogue, feed, Json());
        check(rows.size() == 2 && rows[1].key == "netflix" && rows[1].title == "Available on Netflix",
              "The Netflix row is consumed without a new data source");
        check(rows[1].cards[0].kind == "netflix" && rows[1].cards[0].command.body["kind"].string() == "netflix" &&
                  rows[1].cards[0].command.body["type"].string() == "tv",
              "OK on a Netflix card opens it in Netflix");
        check(rows[1].cards[0].image == "tmdb:w500:/abc.jpg",
              "Artwork remains proxied through the server");
        check(rows[1].cards[0].subtitle == "Series  ·  2026  ·  ★ 8.5",
              "A title's facts lead with its kind and star the rating");
        Json topPicks = Json::parse(
            R"({"rows":[{"key":"trending","items":[{"id":1,"type":"movie","title":"One","poster":"/p.jpg"}]}]})");
        rows = homeRows("home", catalogue, topPicks, Json());
        check(rows.size() == 2 && rows[0].key == "app" && rows[1].key == "trending" &&
                  rows[1].title == "Top picks for you",
              "The apps lead Home and the top picks follow them");
        check(rows[1].cards[0].image == "tmdb:w342:/p.jpg",
              "A title with no backdrop shows its poster on the landscape card");
        Json oled = Json::parse(
            R"({"ok":true,"isOled":true,"writable":true,"serviceControls":true,"gsr":true,"panelHours":123})");
        auto menu = dashboardRows("oled", oled, Json());
        check(find(menu, "Global sticky reduction").command.confirm,
              "Disabling OLED protection requires confirmation");
        check(
            find(menu, "Global sticky reduction").command.body["value"]["enabled"].boolean(true) ==
                false,
            "Protection commands retain typed booleans");
        Json apps = Json::parse(
            R"({"ok":true,"writable":true,"installed":[{"id":"org.test","title":"Test"}],"tileHidingEnabled":false,"tileHidingHeld":true,"systemTiles":[{"id":"stock"}]})");
        menu = dashboardRows("apps", apps, Json());
        check(find(menu, "Test").command.confirm, "Uninstall requires confirmation");
        check(find(menu, "System App Hiding").command.empty(),
              "Firmware-held controls remain unavailable");
        Json caps = fields({{"allowPower", Json::flag(false)}});
        menu = dashboardRows("options", Json::parse("{\"ok\":true}"), caps);
        bool power = false;
        for (const auto &item : menu)
            if (item.label == "Power off")
                power = true;
        check(!power, "Power actions honor server capabilities");
        caps.set("allowPower", Json::flag(true));
        menu = dashboardRows("options", Json::parse("{\"ok\":true}"), caps);
        check(find(menu, "Power off").command.confirm, "Power actions retain confirmation");
        for (const auto &tab : dashboardTabs())
            check(!dashboardRows(tab.key, Json::parse("{\"ok\":true}"), caps).empty(),
                  "Every dashboard tab has a defined empty state");
        auto setup = setupRows("network", Json());
        check(setup[0].command.body["open"].boolean(),
              "Network setup sends the server's open field");
        setup = setupRows("standby", Json());
        check(setup[0].command.body["on"].boolean(), "Standby setup sends the server's on field");
        setup = setupRows("summary", Json());
        check(setup.back().command.body["action"].string() == "done",
              "Setup completion uses the existing action");
        std::printf("%d native model checks passed\n", checks);
        return 0;
    } catch (const std::exception &error) {
        std::fprintf(stderr, "FAIL: %s\n", error.what());
        return 1;
    }
}
