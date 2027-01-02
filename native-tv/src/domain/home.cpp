#include "domain/models.hpp"
#include "domain/say.hpp"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <map>
#include <sstream>

namespace nativetv {
namespace {
// The words of a video's title that the TV client's Latin fonts can write; empty when none of them
// is a word, so that a title in another script leaves the picture alone instead of stray signs.
std::string latinWords(const std::string &text) {
    std::istringstream words(text);
    std::string word, result;
    bool anyLetter = false;
    size_t end = 0; // of the last word that is more than a sign
    while (words >> word) {
        bool written = true, letter = false;
        for (size_t i = 0; i < word.size(); ++i) {
            const unsigned char lead = static_cast<unsigned char>(word[i]);
            letter = letter || (lead < 0x80 ? std::isalpha(lead) != 0 : lead >= 0xc3 && lead < 0xca);
            // U+0370 to U+1FFF and from U+2600 on: other scripts, and emoji.
            const unsigned char next = i + 1 < word.size() ? static_cast<unsigned char>(word[i + 1]) : 0;
            written = written && !(lead == 0xcd && next >= 0xb0) && !(lead >= 0xce && lead < 0xe2) &&
                      !(lead == 0xe2 && next >= 0x98) && lead < 0xe3;
        }
        if (!written)
            continue;
        const bool sign = word.find_first_not_of("-|:,;/+&~*_.") == std::string::npos;
        if (sign && result.empty())
            continue; // a sign between two parts of a title, of which only one is left
        anyLetter = anyLetter || letter;
        result += (result.empty() ? "" : " ") + word;
        if (!sign)
            end = result.size();
    }
    return anyLetter ? result.substr(0, end) : "";
}
} // namespace
Json fields(std::initializer_list<std::pair<std::string, Json>> values) {
    Json result = Json::object();
    for (const auto &pair : values)
        result.set(pair.first, pair.second);
    return result;
}
Command post(Operation operation, const Json &body, bool confirm) {
    Command c;
    c.operation = operation;
    c.body = body;
    c.confirm = confirm;
    return c;
}
Command control(const std::string &action, const Json &value, bool confirm) {
    return post(Operation::Control, fields({{"action", Json::text(action)}, {"value", value}}),
                confirm);
}
Command navigate(const std::string &route) {
    Command c;
    c.route = route;
    return c;
}
std::string artwork(const Json &item, bool hero) {
    std::string path = item[hero ? "backdrop" : "poster"].string();
    if (!hero && !item["backdrop"].string().empty())
        path = item["backdrop"].string();
    if (path.empty())
        return "";
    std::string size = hero ? "w1280" : item["backdrop"].string().empty() ? "w342" : "w500";
    return "tmdb:" + size + ":" + path;
}
// "Film  ·  2026  ·  ★ 6.4": the kit draws the star as an icon (the face has none). The details
// page names the kind on its source line, so it asks for the facts without it.
std::string titleFacts(const Json &item, bool withKind) {
    std::vector<std::string> parts;
    if (withKind && item["type"].string() == "movie")
        parts.push_back("Film");
    else if (withKind && item["type"].string() == "tv")
        parts.push_back("Series");
    if (!item["year"].string().empty())
        parts.push_back(item["year"].string());
    if (item["rating"].number() > 0)
        parts.push_back("★ " + compactNumber(item["rating"].number(), 1));
    if (item["runtime"].number() > 0)
        parts.push_back(compactNumber(item["runtime"].number()) + " min");
    if (item["seasons"].number() > 0)
        parts.push_back(compactNumber(item["seasons"].number()) + " seasons");
    for (const auto &genre : item["genres"].items())
        parts.push_back(genre.string());
    std::string text;
    for (const auto &part : parts) {
        if (!text.empty())
            text += "  ·  ";
        text += part;
    }
    return text;
}
std::string pictureLabel(const Json &picture) {
    if (!picture["ok"].boolean())
        return "";
    std::vector<std::string> parts;
    Json signal = picture["signal"];
    if (signal["width"].number() > 0 && signal["height"].number() > 0) {
        std::string dimensions = signal["width"].string() + " × " + signal["height"].string();
        if (signal["hz"].number() > 0) {
            std::string hz = compactNumber(signal["hz"].number(), 2);
            while (!hz.empty() && hz.back() == '0')
                hz.pop_back();
            if (!hz.empty() && hz.back() == '.')
                hz.pop_back();
            dimensions += " at " + hz + " Hz";
        }
        parts.push_back(dimensions);
        std::string hdr = signal["hdr"].string();
        if (hdr == "hdr10")
            parts.push_back("HDR10");
        if (hdr == "hlg")
            parts.push_back("HLG");
        if (hdr == "dolby_vision")
            parts.push_back("Dolby Vision");
    }
    if (!picture["mode"]["display"].string().empty())
        parts.push_back(picture["mode"]["display"].string());
    std::string text;
    for (const auto &part : parts) {
        if (!text.empty())
            text += "  ·  ";
        text += part;
    }
    return text;
}
std::vector<Tab> homeTabs(const Json &catalogue, bool oneScroll) {
    std::vector<Tab> tabs = {{"home", "Home", Operation::None}};
    // The tab needs channels: the TV's count when it gave one, else the channels added to Home. A count
    // that did not come (null) is not a count of zero channels, nor a promise of any.
    if (catalogue["layout"]["showLive"].boolean() &&
        (catalogue["sources"]["channels"].number(0) > 0 || catalogue["channels"].size() > 0))
        tabs.push_back({"live", "Live", Operation::None});
    if (oneScroll)
        return tabs;
    tabs.push_back({"apps", "Apps", Operation::None});
    if (catalogue["layout"]["showInputs"].boolean(true) && catalogue["devices"].size())
        tabs.push_back({"inputs", "Inputs", Operation::None});
    return tabs;
}
// The ids hidden from `list`: "app", "dev" or "ch" are Home's rows, "appsTab" is the Apps tab's own
// apps. A catalogue from before the Apps tab had a list hides there what Home hides.
Json hiddenIds(const Json &catalogue, const std::string &list) {
    Json hidden = catalogue["layout"]["hidden"];
    return list == "appsTab" && !hidden["appsTab"].isArray() ? hidden["app"] : hidden[list];
}
namespace {
const char *const kClientApp = "com.tvweb.dashboard";
// On a Homebrew Channel install the client has no tile; the package's tile opens it.
const char *const kPackageApp = "io.github.ihtisham1211.nativetv";
bool contains(const Json &values, const std::string &id) {
    for (const auto &value : values.items())
        if (value.string() == id)
            return true;
    return false;
}
// `withHidden`: the hidden apps (never LG Home) follow the others, flagged. `list`: the hidden list
// that applies, the row's own unless given.
CardRow catalogueRow(const std::string &kind, const Json &catalogue, const Json &guide,
                     bool withHidden = false, const std::string &list = std::string()) {
    const Json hiddenList = hiddenIds(catalogue, list.empty() ? kind : list);
    CardRow row;
    row.key = kind;
    row.title = kind == "app" ? "Apps" : kind == "dev" ? "Inputs" : "Channels";
    std::map<std::string, Json> index;
    for (const auto &item : catalogue[kind == "app"   ? "apps"
                                      : kind == "dev" ? "devices"
                                                      : "channels"]
                                .items())
        index[item["id"].string()] = item;
    std::vector<Card> hiddenCards;
    for (const auto &value : catalogue["order"][kind].items()) {
        std::string id = value.string();
        const bool hidden = contains(hiddenList, id);
        if (hidden && !withHidden)
            continue;
        if (id == "lg-home" && !catalogue["layout"]["showLgHome"].boolean(true))
            continue;
        if (!index.count(id) && id != "lg-home")
            continue;
        Json item = index[id];
        Card card;
        card.id = id;
        card.kind = kind;
        card.hidden = hidden;
        card.data = item;
        card.title = id == "lg-home" ? "LG Home" : item["title"].string(item["name"].string(id));
        const std::string style = catalogue["layout"]["iconStyle"].string("colour");
        if (kind == "app" && (id != "lg-home" || style != "colour")) {
            card.image = "app:" + id + (style == "colour" ? "" : "@" + style);
        }
        // LG Home is not an app, so only the quiet sets have a picture of it; until that has loaded its
        // colour makes it match: the grey at the top of the other tiles (design/app-icons.json).
        if (id == "lg-home" && style != "colour")
            card.data = fields({{"color", Json::text("#38383B")}});
        // A device with no port is the tuner (Live TV), which has nothing to say under its name.
        if (kind == "dev")
            card.subtitle = item["unused"].boolean()        ? "Nothing connected"
                            : item["port"].string().empty() ? ""
                                                            : "HDMI " + item["port"].string();
        if (kind == "ch") {
            card.subtitle = item["number"].string();
            Json programme = guide[id][static_cast<size_t>(0)];
            if (programme.valid())
                card.subtitle += "  " + programme["title"].string();
        }
        // The Native Tv tile is this client: it is already in front while Home shows it, so a
        // launch would change nothing. It opens the settings the tile opens from LG's launcher.
        card.command = kind == "app" && (id == kClientApp || id == kPackageApp)
                           ? navigate("dashboard")
                           : post(Operation::OpenHomeItem,
                                  fields({{"kind", Json::text(id == "lg-home" ? "lg" : kind)},
                                          {"id", Json::text(id)}}));
        (hidden ? hiddenCards : row.cards).push_back(card);
    }
    row.cards.insert(row.cards.end(), hiddenCards.begin(), hiddenCards.end());
    return row;
}
// The apps as one row per kind, in the owner's order of the kinds.
// `list` names the hidden apps that are left out: Home's ("app") or the Apps tab's ("appsTab").
std::vector<CardRow> appRows(const Json &catalogue, const Json &guide, const std::string &list) {
    CardRow all = catalogueRow("app", catalogue, guide, false, list);
    std::vector<CardRow> rows;
    for (const auto &kind : catalogue["kinds"].items()) {
        CardRow row;
        row.key = "app";
        row.group = kind["key"].string();
        row.title = kind["label"].string(row.group);
        for (const Card &card : all.cards)
            if (kindOf(card) == row.group)
                row.cards.push_back(card);
        if (!row.cards.empty())
            rows.push_back(row);
    }
    // A catalogue with no kinds (an older daemon's) shows the apps as one row.
    if (rows.empty())
        rows.push_back(all);
    for (CardRow &row : rows)
        row.appsPage = list == "appsTab";
    return rows;
}
} // namespace
std::string kindOf(const Card &card) {
    return card.id == "lg-home" ? "tv" : card.data["kind"].string("other");
}
CardRow appsRow(const Json &catalogue, const Json &guide, bool withHidden, const std::string &list) {
    CardRow apps;
    apps.key = "app";
    apps.title = list == "appsTab" ? "Apps" : "Your apps";
    for (const CardRow &row : appRows(catalogue, guide, list))
        apps.cards.insert(apps.cards.end(), row.cards.begin(), row.cards.end());
    if (withHidden)
        for (const Card &card : catalogueRow("app", catalogue, guide, true, list).cards)
            if (card.hidden)
                apps.cards.push_back(card);
    return apps;
}
std::vector<CardRow> wrapKindRows(const std::vector<CardRow> &rows, size_t columns) {
    std::vector<CardRow> result;
    for (const CardRow &row : rows) {
        if (row.key != "app" || !columns || row.cards.size() <= columns) {
            result.push_back(row);
            continue;
        }
        for (size_t start = 0; start < row.cards.size(); start += columns) {
            CardRow part;
            part.key = row.key;
            part.group = row.group;
            part.appsPage = row.appsPage;
            part.title = start ? "" : row.title;
            part.cards.assign(row.cards.begin() + static_cast<std::ptrdiff_t>(start),
                              row.cards.begin() + static_cast<std::ptrdiff_t>(std::min(row.cards.size(), start + columns)));
            result.push_back(part);
        }
    }
    return result;
}
void joinKindRows(std::vector<CardRow> &rows, size_t &focused) {
    std::vector<CardRow> whole;
    size_t follows = focused;
    for (size_t i = 0; i < rows.size(); ++i) {
        const bool continues = !whole.empty() && rows[i].key == "app" && rows[i].title.empty() &&
                               rows[i].group == whole.back().group;
        if (continues)
            whole.back().cards.insert(whole.back().cards.end(), rows[i].cards.begin(), rows[i].cards.end());
        else
            whole.push_back(rows[i]);
        if (i == focused)
            follows = whole.size() - 1;
    }
    rows = whole;
    focused = follows;
}
std::vector<std::string> orderAfterMove(const Json &order, const std::vector<std::string> &shown) {
    std::vector<std::string> result;
    size_t next = 0;
    for (const auto &value : order.items()) {
        const std::string id = value.string();
        const bool onScreen = std::find(shown.begin(), shown.end(), id) != shown.end();
        // A card on screen takes the next place held by a card on screen; the rest keep theirs.
        if (onScreen && next < shown.size())
            result.push_back(shown[next++]);
        else
            result.push_back(id);
    }
    // Cards the order did not list (an app installed since) follow.
    for (; next < shown.size(); ++next)
        if (std::find(result.begin(), result.end(), shown[next]) == result.end())
            result.push_back(shown[next]);
    return result;
}
std::vector<CardRow> homeRows(const std::string &tab, const Json &catalogue, const Json &discover,
                              const Json &guide) {
    std::vector<CardRow> result;
    if (tab == "apps") {
        for (const CardRow &row : appRows(catalogue, guide, "appsTab"))
            if (!row.cards.empty())
                result.push_back(row);
        return result;
    }
    if (tab == "inputs" || tab == "live") {
        CardRow row = catalogueRow(tab == "inputs" ? "dev" : "ch", catalogue, guide);
        if (!row.cards.empty())
            result.push_back(row);
        return result;
    }
    const std::map<std::string, std::string> names = {{"trending", "Top picks for you"},
                                                      {"movies", "Trending films this week"},
                                                      {"series", "Trending series this week"},
                                                      {"netflix", "Available on Netflix"},
                                                      {"youtube", "Trending on YouTube"},
                                                      {"subs", "Latest from your subscriptions"}};
    std::map<std::string, Json> feedRows;
    for (const auto &source : discover["rows"].items())
        feedRows[source["key"].string()] = source;
    // Fork: every row is built, then shown in the layout's order less the ones switched off
    // ("feedOrder", "feedHidden"). The default order is v0.118.0's: the apps lead, as on Google TV,
    // and the top picks follow; the hero is drawn from the top picks wherever they are.
    std::map<std::string, CardRow> built;
    CardRow apps = appsRow(catalogue, guide, false);
    if (!apps.cards.empty())
        built["apps"] = apps;
    for (const auto &key : {"trending", "movies", "series", "netflix", "youtube", "subs"}) {
        if (!feedRows.count(key))
            continue;
        Json source = feedRows[key];
        CardRow row;
        row.key = source["key"].string();
        const bool videos = row.key == "youtube" || row.key == "subs";
        row.posters = row.key != "trending" && !videos;
        auto name = names.find(row.key);
        row.title = name == names.end() ? source["title"].string(row.key) : name->second;
        for (const auto &item : source["items"].items()) {
            Card card;
            card.id = item["id"].string();
            card.kind = videos ? "youtube" : row.key == "netflix" ? "netflix" : "title";
            card.data = item;
            card.title = item["title"].string();
            card.subtitle = titleFacts(item);
            if (videos) {
                // "Channel  ·  12:34": the channel always, the length where YouTube gave one.
                // A title the TV cannot write gives its place to the channel.
                card.title = latinWords(card.title);
                card.subtitle = latinWords(item["channel"].string(item["overview"].string()));
                if (card.title.empty())
                    card.title.swap(card.subtitle);
                if (!item["duration"].string().empty())
                    card.subtitle += (card.subtitle.empty() ? "" : "  ·  ") + item["duration"].string();
            }
            // Every card is landscape, so the backdrop is preferred over the portrait poster.
            card.image = artwork(item);
            card.backdrop = artwork(item, true);
            if (card.kind == "netflix") {
                // OK opens the title in Netflix itself, as a YouTube card opens YouTube.
                card.command = post(Operation::OpenHomeItem,
                                    fields({{"kind", Json::text("netflix")}, {"id", item["id"]},
                                            {"type", item["type"]}}));
            } else if (card.kind == "youtube") {
                card.image = "youtube:" + card.id;
                card.command = post(Operation::OpenHomeItem,
                                    fields({{"kind", Json::text("youtube")}, {"id", item["id"]}}));
            } else
                card.command = navigate("details");
            row.cards.push_back(card);
        }
        if (row.key == "subs" && !source["accountId"].string().empty()) {
            // Fork: the row opens on its account, and OK there switches this Home profile to the
            // next account signed in (or, with only one, opens the page that adds another).
            const std::vector<Json> accounts = source["accounts"].items();
            Card picker;
            picker.id = "yt-account";
            picker.kind = "ytaccount";
            picker.title = source["account"].string("YouTube account");
            picker.data = source["accounts"];
            if (accounts.size() > 1) {
                std::string next;
                for (size_t i = 0; i < accounts.size(); ++i)
                    if (accounts[i]["active"].boolean())
                        next = accounts[(i + 1) % accounts.size()]["name"].string();
                picker.subtitle = next.empty() ? "Switch account" : "Switch to " + next;
                picker.command = post(Operation::YouTubeUse, Json::object());
            } else {
                picker.subtitle = "Add another account";
                picker.command = navigate("youtube-account");
            }
            row.cards.insert(row.cards.begin(), picker);
        }
        if (!row.cards.empty())
            built[row.key] = row;
    }
    std::vector<std::string> order;
    for (const auto &key : catalogue["layout"]["feedOrder"].items())
        order.push_back(key.string());
    for (const char *key : {"apps", "trending", "movies", "series", "netflix", "youtube", "subs"})
        if (std::find(order.begin(), order.end(), key) == order.end())
            order.push_back(key);
    std::vector<std::string> hidden;
    for (const auto &key : catalogue["layout"]["feedHidden"].items())
        hidden.push_back(key.string());
    for (const std::string &key : order) {
        auto row = built.find(key);
        if (row == built.end() || std::find(hidden.begin(), hidden.end(), key) != hidden.end())
            continue;
        result.push_back(row->second);
        built.erase(row); // a key listed twice is shown once
    }
    return result;
}
std::vector<CardRow> dockRows(const Json &catalogue, const Json &discover, const Json &guide, bool search) {
    constexpr size_t columns = 6;
    std::vector<CardRow> feed = homeRows("home", catalogue, discover, guide), rows;
    CardRow dock, rest;
    dock.key = rest.key = "app";
    dock.title = "Your apps";
    rest.title = "Also on Home";
    std::vector<Card> apps;
    if (!feed.empty() && feed[0].key == "app") {
        apps = feed[0].cards;
        feed.erase(feed.begin());
    }
    std::vector<CardRow> kinds = homeRows("apps", catalogue, discover, guide);
    // Search and Settings stand among the apps, as Settings does on Apple TV, and open what the
    // bar's buttons do.
    auto tool = [](const char *id, const char *title, const char *route) {
        Card card;
        card.id = id;
        card.kind = "app";
        card.title = title;
        card.command = navigate(route);
        return card;
    };
    const size_t places = columns - (search ? 2 : 1);
    for (size_t i = 0; i < apps.size(); ++i) {
        bool listed = false;
        for (const CardRow &kind : kinds)
            for (const Card &card : kind.cards)
                listed = listed || card.id == apps[i].id;
        if (i < places)
            dock.cards.push_back(apps[i]);
        else if (!listed)
            rest.cards.push_back(apps[i]);
    }
    if (search)
        dock.cards.push_back(tool("tool:search", "Search", "search"));
    dock.cards.push_back(tool("tool:settings", "Settings", "quick"));
    // With no catalogue yet there is nothing to show, not a dock of tools alone.
    if (!apps.empty() || !kinds.empty())
        rows.push_back(dock);
    if (!rest.cards.empty())
        rows.push_back(rest);
    rows.insert(rows.end(), kinds.begin(), kinds.end());
    if (!feed.empty() && feed[0].key == "trending") {
        rows.push_back(feed[0]);
        feed.erase(feed.begin());
    }
    if (catalogue["layout"]["showInputs"].boolean(true))
        for (CardRow &inputs : homeRows("inputs", catalogue, discover, guide)) {
            inputs.title = "Inputs";
            rows.push_back(inputs);
        }
    rows.insert(rows.end(), feed.begin(), feed.end());
    return rows;
}
} // namespace nativetv

namespace nativetv {
namespace {
std::string grouped(long value) {
    const std::string digits = std::to_string(value < 0 ? -value : value);
    std::string text;
    for (size_t i = 0; i < digits.size(); ++i) {
        if (i && (digits.size() - i) % 3 == 0)
            text += ',';
        text += digits[i];
    }
    return (value < 0 ? "-" : "") + text;
}
// One of the panel's cards: `value` and `unit` are the big figure, `bar` 0..1 or -1 for none.
Card panelCard(const std::string &id, const std::string &title, const std::string &value,
               const std::string &unit, const std::string &caption, double bar) {
    Card card;
    card.id = id;
    card.kind = "oled";
    card.title = title;
    card.subtitle = caption;
    card.data = fields(
        {{"value", Json::text(value)}, {"unit", Json::text(unit)}, {"bar", Json::numeric(bar)}});
    card.command = navigate("dashboard:oled");
    return card;
}
} // namespace

std::vector<CardRow> compactHomeRows(const Json &catalogue, const Json &guide, const Json &stats) {
    std::vector<CardRow> rows;
    CardRow apps = appsRow(catalogue, guide, false);
    if (!apps.cards.empty())
        rows.push_back(apps);
    if (catalogue["layout"]["showInputs"].boolean(true)) {
        CardRow inputs = catalogueRow("dev", catalogue, guide);
        if (!inputs.cards.empty())
            rows.push_back(inputs);
    }
    const Json oled = stats["oled"];
    if (!oled["panel_hours"].valid())
        return rows;
    CardRow panel;
    panel.key = "oled";
    panel.title = say::msg("tv.home.oledCare", "OLED Care");
    // The panel's hours, with how far the compensation cycle has run.
    const double interval = oled["comp_interval_hours"].number(0),
                 since = oled["hours_since_comp"].number(-1);
    const bool cycle = interval > 0 && since >= 0;
    const double done = cycle ? std::min(1.0, since / interval) : -1;
    Json percent = Json::object();
    percent.set("pct", Json::text(std::to_string(static_cast<int>(done * 100 + .5))));
    panel.cards.push_back(panelCard(
        "oled:hours", say::msg("tv.home.panelHours", "Panel hours"),
        grouped(std::lround(oled["panel_hours"].number())), "h",
        cycle ? say::msg("tv.home.compCycle", "Compensation cycle {pct}%", percent) : std::string(),
        done));
    // The Pixel Refresher: the hours until it runs, and how far on its schedule the panel is.
    if (oled["hours_until_refresher"].valid()) {
        const double every = oled["refresher_interval_hours"].number(0),
                     last = oled["hours_since_refresher"].number(-1);
        const long cycles = std::lround(oled["refresher_cycles"].number(0));
        Json count = Json::object();
        count.set("n", Json::text(std::to_string(cycles)));
        panel.cards.push_back(panelCard(
            "oled:refresher", say::msg("tv.home.refresher", "Pixel Refresher"),
            grouped(std::lround(oled["hours_until_refresher"].number())), "h",
            cycles == 1 ? say::msg("tv.home.refresherOne", "1 cycle done")
                        : say::msg("tv.home.refresherCycles", "{n} cycles done", count),
            every > 0 && last >= 0 ? std::min(1.0, last / every) : -1));
    }
    rows.push_back(panel);
    return rows;
}
} // namespace nativetv
