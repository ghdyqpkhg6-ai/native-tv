#include "ui/application.hpp"
#include "ui/controller_helpers.hpp"
#include "ui/home_layout.hpp"
#include <algorithm>

namespace nativetv {
namespace {
// Fork: how soon Home asks again for a first catalogue nobody answered, and how long it does so
// before it says that Native Tv is not answering.
constexpr uint32_t kAskAgainMs = 500;
constexpr int32_t kSilentAfterMs = 6000;
} // namespace

void Application::rebuildHome() {
    // The cards being moved are the person's own order until it is saved.
    if (state_.home.editing)
        return;
    auto &home = state_.home;
    // Tabs come and go (Live, Inputs, a theme that keeps the apps on Home): the open one, the one on its
    // way in and the focused one are followed by their keys, and Home opens when the open one is gone.
    const std::vector<Tab> before = home.tabs;
    home.tabs = homeTabs(state_.catalogue, kit::look::dock);
    auto follow = [&](size_t tab) { // tabs.size() when it is gone
        size_t to = 0;
        while (to < home.tabs.size() && (tab >= before.size() || home.tabs[to].key != before[tab].key))
            ++to;
        return to;
    };
    const size_t tab = follow(home.tab), shown = follow(flow_.shown),
                 pending = flow_.pendingTab < 0 ? 0 : follow(static_cast<size_t>(flow_.pendingTab));
    // The bar's buttons are numbered after the tabs.
    const size_t nav = home.nav >= before.size() ? home.nav - before.size() + home.tabs.size() : follow(home.nav);
    if (std::max(std::max(tab, shown), pending) >= home.tabs.size()) {
        home.tab = home.nav = home.row = home.column = 0;
        homeStart();
    } else {
        home.tab = tab;
        flow_.shown = shown;
        if (flow_.pendingTab >= 0)
            flow_.pendingTab = static_cast<int>(pending);
        home.nav = home.nav < before.size() && nav >= home.tabs.size() ? tab : nav;
    }
    CardRow oldRow;
    if (home.row < home.rows.size())
        oldRow = home.rows[home.row];
    std::string oldId;
    if (home.row < home.rows.size() && home.column < home.rows[home.row].cards.size())
        oldId = home.rows[home.row].cards[home.column].id;
    home.rows = homeRowsFor(home.tabs[home.tab].key);
    home.picksTaken = false; // homeData() takes the spotlight out of the whole top picks row
    home.arranging = false; // the rows are the server's again
    // One scroll gains and loses rows above the focused one: the focus stays on its own row.
    const bool dock = home::onDock(home.tabs[home.tab].key);
    if (dock)
        for (size_t r = 0; r < home.rows.size(); ++r)
            if (home.rows[r].key == oldRow.key && home.rows[r].group == oldRow.group &&
                home.rows[r].appsPage == oldRow.appsPage && home.rows[r].title == oldRow.title)
                home.row = r;
    home.row = clampIndex(home.row, home.rows.size());
    if (home.row < home.rows.size()) {
        const auto &cards = home.rows[home.row].cards;
        home.column = clampIndex(home.column, cards.size());
        for (size_t i = 0; i < cards.size(); ++i)
            if (cards[i].id == oldId)
                home.column = i;
    }
<<<<<<< HEAD
    // A dock's apps run six to a row, and a kind's look::columns, so an edit or a feed that adds Search can
    // move the focused app to another of its rows: the focus follows it.
    if (!oldId.empty() && (home::onDock(home.tabs[home.tab].key) ||
                           (kit::look::columns > 0 && home.tabs[home.tab].key == "apps"))) {
||||||| 2d47fb8
    // A dock's apps run six to a row, so an edit or a feed that adds Search can move the focused app to
    // another of its rows: the focus follows it.
    if (!oldId.empty() && home::onDock(home.tabs[home.tab].key)) {
=======
    // An edit or a feed that adds Search can move one of Home's apps between the dock and the row under
    // it: the focus follows it. The same app in the Apps page's rows is another card.
    if (!oldId.empty() && dock && home::isApps(oldRow) && !oldRow.appsPage) {
>>>>>>> v0.129.0
        bool held = false;
        if (home.row < home.rows.size())
            for (const Card &card : home.rows[home.row].cards)
                held = held || card.id == oldId;
        for (size_t r = 0; !held && r < home.rows.size(); ++r)
            if (home::isApps(home.rows[r]) && !home.rows[r].appsPage)
                for (size_t c = 0; !held && c < home.rows[r].cards.size(); ++c)
                    if (home.rows[r].cards[c].id == oldId) {
                        home.row = r;
                        home.column = c;
                        held = true;
                    }
    }
    auto stops = navigationStops(state_);
    if (std::find(stops.begin(), stops.end(), home.nav) == stops.end())
        home.nav = home.tab;
    homeData();
    dirty_ = true;
}
std::vector<CardRow> Application::homeRowsFor(const std::string &tab) const {
    if (tab == "home" && !kit::look::discover)
        return compactHomeRows(state_.catalogue, state_.guide, state_.stats);
    if (tab == "home" && kit::look::dock)
<<<<<<< HEAD
        rows = dockRows(std::move(rows), state_.titleSearch());
    if (tab == "apps" && kit::look::columns > 0)
        rows = wrapKindRows(rows, static_cast<size_t>(kit::look::columns));
    return rows;
||||||| 2d47fb8
        rows = dockRows(std::move(rows), state_.titleSearch());
    return rows;
=======
        return dockRows(state_.catalogue, state_.discover, state_.guide, state_.titleSearch());
    return homeRows(tab, state_.catalogue, state_.discover, state_.guide);
>>>>>>> v0.129.0
}
void Application::themeChanged() {
    // The theme the client started in has nothing to redo, unless Home's data was already asked for under
    // another one: a server that names the theme before the first frame.
    const bool first = shownTheme_ == nullptr && (refreshedTheme_ == nullptr || refreshedTheme_ == kit::themeId());
    shownTheme_ = kit::themeId();
    // The wash the Home art falls back to is the theme's.
    state_.home.art.wallTint = neutralWash();
    state_.home.art.tint[0] = state_.home.art.tint[1] = neutralWash();
    if (first)
        return;
    if (!state_.home.arranging && !state_.home.editing && state_.catalogue.valid())
        rebuildHome();
    if (kit::look::discover || state_.screen != Screen::Home)
        refresh(); // back to a theme with a feed: ask for it
    else
        services_.read("stats", Operation::Metrics);
    dirty_ = true;
}
void Application::followTheme(const Json &data) {
    const std::string server = data["tvTheme"].string();
    if (!server.empty()) {
        const char *before = kit::themeId();
        // A theme the person has just chosen shows until the server has it, not the one it still has.
        if (kit::useTheme(optimistic_.text("tvTheme", server)) && kit::themeId() != before)
            dirty_ = true;
    }
    // Offered on Home only, so never over setup, and once a run: the server keeps sending the offer
    // until it is answered.
    if (data["suggestTvTheme"].boolean() && !themeOffered_ && !screen_ && state_.screen == Screen::Home) {
        themeOffered_ = true;
        route("tvtheme:suggest");
    }
}
void Application::refresh() {
    if (!active_)
        return;
    if (state_.screen == Screen::Dashboard)
        services_.read("menu", dashboardTabs()[state_.menu.tab].operation);
    else if (state_.screen == Screen::Setup)
        services_.read("setup", Operation::Setup);
    else if (state_.screen == Screen::Quick) {
        if (state_.menu.level == "recents")
            state_.recents.revision = services_.read("recents", Operation::Recents);
    } else if (state_.screen == Screen::Catalog) {
        services_.read("catalog", Operation::AppCatalog);
        services_.read("install", Operation::InstallStatus);
    } else {
        services_.read("catalogue", Operation::HomeCatalogue);
        if (state_.screen == Screen::Qr && addressWaiting_)
            services_.read("caps", Operation::Capabilities);
        if (state_.screen == Screen::Home) {
            refreshedTheme_ = kit::themeId();
            // A theme without a feed asks neither TMDB nor YouTube for one; it asks for the panel.
            if (kit::look::discover) {
                services_.read("discover", Operation::HomeDiscover);
                if (state_.catalogue["layout"]["showLive"].boolean())
                    services_.read("guide", Operation::HomeGuide);
            } else
                services_.read("stats", Operation::Metrics);
        }
    }
    refreshAt_ = now_ + (state_.screen == Screen::Catalog ||
                                 (state_.screen == Screen::Setup && state_.menu.level == "handoff")
                             ? 2000
                             : 10000);
}
void Application::response(const Response &response) {
    if (response.channel == "beat") {
        homeBeat(&response);
        return;
    }
    askAdminPin(response);
    // The replies to writes are the layer's; reads pass through it and on.
    if (optimistic_.response(response)) {
        dirty_ = true;
        return;
    }
    if (screen_)
        screen_->response(*this, response);
    if (response.channel == "recents" &&
        (state_.screen != Screen::Quick || state_.menu.level != "recents" ||
         !state_.recents.revision || response.generation != state_.recents.revision))
        return;
    if (response.channel == "home-now" || response.channel == "home-picture") {
        pictureResponse(response);
        return;
    }
    if (response.channel == "open") {
        homeOpened(response);
        return;
    }
    Json data = response.json();
    dirty_ = true;
    if (response.channel == "action") {
        state_.busy = false;
        const bool toastShown = saveToastShown_;
        saveToastShown_ = false;
        if (!response.ok() || !data.valid() || (data.has("ok") && !data["ok"].boolean())) {
            toast(data["error"].string("That did not work. Try again."));
            refresh();
            return;
        }
        if (pending_.operation == Operation::Setup) {
            std::string action = pending_.body["action"].string();
            if (action == "handoff") {
                state_.qr = data["url"].string();
            } else if (state_.screen == Screen::Setup && action == "network") {
                if (data["demo"].boolean())
                    state_.setup.set("network", pending_.body["open"]);
                route("setup:ha");
            } else if (state_.screen == Screen::Setup && action == "alwaysReady")
                route("setup:summary");
            else if (action == "done")
                route("dashboard:system");
        } else if ((pending_.operation == Operation::FetchPackage ||
                    pending_.operation == Operation::ConfirmPackage ||
                    pending_.operation == Operation::CancelPackage)) {
            if (data["install"].valid())
                state_.install = data["install"];
            services_.read("install", Operation::InstallStatus);
            rebuildMenu();
        } else if (pending_.operation == Operation::YouTubeUse) {
            toast("Showing " + data["account"]["name"].string("the next account") + "'s subscriptions");
        } else if (pending_.operation != Operation::OpenHomeItem &&
                   pending_.operation != Operation::Recents && !toastShown)
            toast("Saved");
        if (pending_.operation == Operation::Recents && state_.screen == Screen::Quick &&
            state_.menu.level == "recents") {
            if (pending_.body["action"].string() == "open" ||
                pending_.body["action"].string() == "closeAll")
                route("home");
            else
                recentResponse(data);
        }
        refresh();
        return;
    }
    if (!response.ok() || !data.valid() || (data.has("ok") && !data["ok"].boolean())) {
        if (response.channel == "catalogue") {
            clearPicture();
            // Nothing to show yet and nobody answering: say so rather than a blank page. Fork: only
            // after a while, asking again quickly meanwhile. When the TV starts from cold, Home is up
            // a second or two before the server, and the message then stood for the ten seconds to the
            // next refresh.
            if (!state_.catalogue.valid()) {
                if (!flow_.unansweredAt)
                    flow_.unansweredAt = std::max<uint32_t>(now_, 1);
                refreshAt_ = now_ + kAskAgainMs;
                if (!state_.serverSilent &&
                    static_cast<int32_t>(now_ - flow_.unansweredAt) >= kSilentAfterMs) {
                    state_.serverSilent = true;
                    motion_.tween("fault", 1, kit::motion::ms::fast, Easing::out());
                }
            }
        }
        else if (response.channel == "recents" && state_.screen == Screen::Quick &&
                 state_.menu.level == "recents")
            state_.recents.status = "Could not load recent apps. Press OK to retry.";
        else if (response.channel == "menu") {
            state_.menuData =
                fields({{"ok", Json::flag(false)},
                        {"error", Json::text("The server did not answer. Press OK to retry.")}});
            rebuildMenu();
        } else if (response.channel == "caps" && state_.screen == Screen::Qr && addressWaiting_) {
            // The caps already held still name the address; without them, OK (or the next
            // refresh) asks again.
            if (state_.caps.valid())
                showAddress();
            else {
                state_.menu = MenuState();
                state_.menu.rows.push_back(option("Could not read the address",
                                                  navigate("qr:address"), "",
                                                  "The server did not answer. Press OK to retry."));
            }
        }
        return;
    }
    if (response.channel == "caps") {
        state_.caps = data;
        capsAnswered_ = true;
        followTheme(data);
        if (state_.screen == Screen::Qr)
            showAddress();
        // The rule of the old dashboard page: a server that says setup is needed opens setup first,
        // whichever screen the client was asked for. A setup screen already open (Settings'
        // phone link, or setup itself) stays: it is where the person was sent.
        if (data["setupNeeded"].boolean() &&
            !(screen_ && screen_->name().compare(0, 6, "setup:") == 0))
            route("setup:welcome");
    } else if (response.channel == "catalogue") {
        // Read before the save on its way: it would put back what was just hidden or moved. The save's
        // answer, or its refusal, asks for the catalogue again.
        if (state_.busy && pending_.operation == Operation::SetHomeLayout && state_.catalogue.valid())
            return;
        state_.catalogue = data;
        flow_.unansweredAt = 0;
        followTheme(data);
        if (state_.serverSilent) {
            state_.serverSilent = false;
            motion_.tween("fault", 0, kit::motion::ms::fast, Easing::out());
        }
        // The ten-second refresh must not drop a lifted row: the answer is stored, and Back or
        // the save rebuilds from it.
        if (!state_.home.arranging)
            rebuildHome();
        syncWallpaper();
        if (state_.screen == Screen::Home && active_ && data["layout"]["picture"].boolean())
            state_.home.sourceGeneration = services_.read("home-now", Operation::HomeNow);
        else
            clearPicture();
    } else if (response.channel == "discover") {
        state_.discover = data;
        if (!state_.home.arranging)
            rebuildHome();
    } else if (response.channel == "guide") {
        state_.guide = data["guide"];
        if (!state_.home.arranging)
            rebuildHome();
    } else if (response.channel == "stats") {
        state_.stats = data;
        if (!kit::look::discover && state_.screen == Screen::Home && !state_.home.arranging)
            rebuildHome();
    } else if (response.channel == "menu" && state_.screen == Screen::Dashboard) {
        state_.menuData = data;
        rebuildMenu();
    } else if (response.channel == "setup") {
        state_.setup = data;
        if (state_.screen == Screen::Setup) {
            if (state_.menu.level == "handoff" &&
                data["homeAssistant"]["state"].string() == "connected")
                route(data.has("alwaysReady") ? "setup:standby" : "setup:summary");
            else
                rebuildMenu();
        }
    } else if (response.channel == "catalog") {
        state_.catalog = data;
        if (state_.screen == Screen::Catalog)
            rebuildMenu();
    } else if (response.channel == "install") {
        if (data["jobId"].dump() != state_.install["jobId"].dump())
            state_.installRoot = state_.installReplace = false;
        state_.install = data;
        if (state_.screen == Screen::Catalog)
            rebuildMenu();
    } else if (response.channel == "recents" && state_.screen == Screen::Quick &&
               state_.menu.level == "recents" && response.generation == state_.recents.revision) {
        recentResponse(data);
    }
}
} // namespace nativetv
