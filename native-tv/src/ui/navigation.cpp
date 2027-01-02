#include "ui/application.hpp"
#include "ui/controller_helpers.hpp"
#include <algorithm>

namespace nativetv {
void Application::route(const std::string &path) {
    confirmId_.clear();
    services_.cancel("menu");
    state_.qr.clear();
    addressWaiting_ = false;
    clearPicture();
    bool fromRecents = isRecents();
    const std::string origin = screen_ ? currentRoute_ : state_.screen == Screen::Home ? "home" : "";
    // Fork: a full page (one that does not sit over Home like the Quick drawer) hands over with a
    // short rise from the ink, both ways (Application::playPageEnter).
    const bool fromPage = screen_ && !screen_->paintsWall();
    if (screen_) {
        screen_->leave(*this);
        screen_.reset();
        barFocus_ = false;
        // An overlay closing over Home hands the focus back to what opened it (the gear).
        if (path != "home:resume")
            state_.home.navigation = false;
    }
    if (path == "search" && !state_.titleSearch())
        return;
    if (path != "refresh" && path.compare(0, 8, "install-") != 0 && path != "theme" &&
        path.compare(0, 4, "sub:") != 0) {
        if (std::unique_ptr<ScreenView> screen = registry_.create(path)) {
            screen_ = std::move(screen);
            currentRoute_ = path;
            // Leaving a PIN screen keeps where the page before it came from.
            if (origin != "pin" && origin != "pin:set")
                cameFrom_ = origin;
            state_.screen = Screen::Kit; // no older view draws while a registered screen does
            state_.kitComponent = path;
            screen_->enter(*this);
            if (!screen_->paintsWall())
                playPageEnter();
            retargetSoft();
            homeFocus(true);
            refresh();
            dirty_ = true;
            return;
        }
    }
    if (path == "install-root" || path == "install-replace") {
        if (path == "install-root")
            state_.installRoot = !state_.installRoot;
        else
            state_.installReplace = !state_.installReplace;
        rebuildMenu();
        return;
    }
    if (path == "refresh") {
        refresh();
        return;
    }
    if (path == "theme") {
        state_.light = !state_.light;
        rebuildMenu();
        return;
    }
    if (path.compare(0, 4, "kit:") == 0) {
        state_.screen = Screen::Kit;
        state_.kitComponent = path.substr(4);
    } else if (path == "home" || path == "home:resume") {
        state_.screen = Screen::Home;
        if (fromPage || (fromRecents && kit::look::soft))
            playPageEnter();
        retargetSoft();
        // Coming back from the recents or an overlay keeps the page as it was; any other screen
        // starts it again (so does a Home whose entrance never played).
        if (!fromRecents && (path == "home" || !flow_.entered))
            homeStart();
        rebuildHome();
        if (fromRecents)
            recentsFocus(true);
    } else if (path.compare(0, 10, "dashboard:") == 0 || path == "dashboard") {
        state_.screen = Screen::Dashboard;
        state_.menu = MenuState();
        state_.menuData = Json();
        auto tabs = dashboardTabs();
        std::string key = path == "dashboard" ? "system" : path.substr(10);
        for (size_t i = 0; i < tabs.size(); ++i)
            if (tabs[i].key == key)
                state_.menu.tab = i;
    } else if (path.compare(0, 6, "setup:") == 0) {
        if (state_.screen == Screen::Setup && state_.menu.level == "handoff")
            services_.write("handoff-stop", Operation::Setup,
                            fields({{"action", Json::text("handoffStop")}}));
        state_.screen = Screen::Setup;
        state_.menu = MenuState();
        state_.menu.level = path.substr(6);
        if (state_.menu.level == "handoff")
            execute(post(Operation::Setup, fields({{"action", Json::text("handoff")}})));
    } else if (path.compare(0, 4, "sub:") == 0) {
        state_.menu.sub = path.substr(4);
        state_.menu.selected = 0;
    } else if (path == "catalog") {
        state_.screen = Screen::Catalog;
        state_.menu = MenuState();
    } else if (path == "recents") {
        state_.screen = Screen::Quick;
        state_.menu = MenuState();
        state_.menu.level = "recents";
        state_.recents = RecentState();
        state_.recents.status = "Loading recent apps…";
        motion_.erasePrefix("rf");
        motion_.set("rcx", 0);
        motion_.play("rec", Tween(0, 1, kit::motion::ms::fast, Easing::out()));
        retargetSoft();
    } else if (path == "qr:address") {
        // The address is asked for again: the caps read when the client opened can predate the
        // dashboard being opened to the network (setup or Settings) or the TV's network address
        // (a client opened at boot), and an origin missing from them made a code of just "/".
        state_.screen = Screen::Qr;
        state_.menu = MenuState();
        state_.menu.rows.push_back(option("Reading the address…", Command()));
        addressWaiting_ = true; // refresh() below sends the read
        retargetSoft();
    }
    rebuildMenu();
    refresh();
    dirty_ = true;
}
void Application::showAddress() {
    addressWaiting_ = false;
    state_.menu = MenuState();
    state_.qr.clear();
    // The server sends an origin only while the dashboard is open to the network and the TV has
    // an address; the key only to this TV.
    const std::string origin = state_.caps["origin"].string();
    if (!origin.empty()) {
        state_.qr = origin + "/";
        if (state_.caps.has("key"))
            state_.qr += "?k=" + encode(state_.caps["key"].string());
    } else
        state_.menu.rows.push_back(
            option("No address", Command(), "",
                   "The web dashboard is not open to the home network, or the TV has no network "
                   "address yet. Back returns to Settings."));
    dirty_ = true;
}
void Application::execute(const Command &command) {
    if (!command.route.empty()) {
        route(command.route);
        return;
    }
    if (command.operation == Operation::None || state_.busy)
        return;
    std::string id = std::to_string(static_cast<int>(command.operation)) + command.body.dump();
    if (command.confirm && (confirmId_ != id || static_cast<int32_t>(now_ - confirmUntil_) >= 0)) {
        confirmId_ = id;
        confirming_ = command;
        confirmUntil_ = now_ + 5000;
        toast("Press OK again to confirm. Back cancels.");
        return;
    }
    confirmId_.clear();
    pending_ = command;
    state_.busy = true;
    if (!services_.write("action", command.operation, command.body)) {
        state_.busy = false;
        toast("Too many pending requests. Try again.");
    }
    dirty_ = true;
}
// Any refusal for want of the admin PIN (403 with `pin: true`), whatever path made the request,
// opens the PIN prompt. It is not opened twice, nor over a screen that handles the PIN itself.
void Application::askAdminPin(const Response &response) {
    if (response.status != 403 || !response.json()["pin"].boolean())
        return;
    if (screen_ && (currentRoute_ == "pin" || !screen_->takesAdminPin()))
        return;
    route("pin");
}
// Title details are a registered screen; Home hands it the title by type and id.
void Application::openDetails(const Json &item) {
    route("details:" + item["type"].string() + ":" + item["id"].string());
}
void Application::back() {
    Screen previous = state_.screen;
    if (!confirmId_.empty()) {
        confirmId_.clear();
        toast("Cancelled");
        return;
    }
    if (state_.screen == Screen::Catalog)
        route("dashboard:apps");
    else if (state_.screen == Screen::Dashboard && !state_.menu.sub.empty()) {
        state_.menu.sub.clear();
        state_.menu.selected = 0;
        rebuildMenu();
    } else if (state_.screen == Screen::Qr)
        route("dashboard:settings");
    else if (state_.screen == Screen::Setup) {
        if (state_.menu.level == "handoff")
            services_.write("handoff-stop", Operation::Setup,
                            fields({{"action", Json::text("handoffStop")}}));
        route("dashboard:settings");
    } else if (state_.screen == Screen::Home) {
        flow_.tabPending = false;
        // A tap of Back only goes back: out of moving, to the first tab from any other, up the
        // first tab to its top row and its bar, where it stops. The recent apps are Back held.
        if (state_.home.arranging) {
            if (state_.home.carrying || state_.home.carryingKind) {
                state_.home.carrying = state_.home.carryingKind = false; // Back puts it down; another finishes
                homeFocus();
                dirty_ = true;
            } else
                homeArrangeDone();
        } else if (state_.home.appMenu)
            homeAppMenuClose(); // nothing changes
        else if (state_.home.editing)
            homeEditDone();
        else if (state_.home.tab != 0 || flow_.pendingTab > 0) {
            state_.home.navigation = false;
            state_.home.nav = 0;
            homeSelectTab(0);
        } else if (!state_.home.navigation) {
            if (state_.home.row) {
                state_.home.row = 0;
                state_.home.column = clampIndex(state_.home.column, state_.home.rows[0].cards.size());
            } else
                state_.home.navigation = true;
        }
        if (state_.screen == Screen::Home) {
            state_.home.nav = state_.home.navigation ? state_.home.tab : state_.home.nav;
            homeFocus();
        }
    } else
        route("home");
    if (previous != Screen::Home && state_.screen == Screen::Home)
        refresh();
    dirty_ = true;
}
// A floating theme gives a page the tabs only when it is one of them; any other has its name and Back.
bool Application::pageBar() const {
    return screen_ && screen_->hasBar() && (!kit::look::floating || screen_->barTab() >= 0);
}
// Keys for a registered screen: the page first, then the bar when the page lets Up go.
void Application::screenKey(Key key) {
    auto &home = state_.home;
    dirty_ = true;
    if (key == Key::Back) {
        if (barFocus_) {
            barFocus_ = home.navigation = false;
            screen_->focus(*this);
        } else if (!screen_->back(*this))
            route("home");
        homeFocus();
        return;
    }
    if (!barFocus_) {
        const bool used = screen_->key(*this, key);
        const bool down = key == Key::Down && kit::look::floating; // to the tabs at the foot
        if (!used && (key == Key::Up || down) && screen_ && pageBar()) {
            barFocus_ = home.navigation = true;
            int tab = screen_->barTab();
            home.nav = tab >= 0 && (down || !kit::look::floating) ? static_cast<size_t>(tab) : home.tabs.size() + 1;
            homeFocus();
        }
        return;
    }
    homeBarKey(key);
    const bool onCapsule = kit::look::floating && home.nav < home.tabs.size();
    if (key == (onCapsule ? Key::Up : Key::Down)) {
        barFocus_ = home.navigation = false;
        screen_->focus(*this);
    } else if (key == Key::Ok) {
        barFocus_ = home.navigation = false;
        if (home.nav < home.tabs.size()) {
            size_t tab = home.nav;
            std::string name = home.tabs[tab].key;
            if (registry_.create("tab:" + name)) {
                route("tab:" + name);
                return;
            }
            route("home");
            home.tab = tab;
            rebuildHome();
            homeStart();
            homeData();
        } else
            route(home.nav == home.tabs.size()       ? "profiles"
                  : home.nav == home.tabs.size() + 1 ? "quick"
                  : home.nav == home.tabs.size() + 2 ? "search"
                                                     : "dashboard");
        return;
    }
    homeFocus();
}
} // namespace nativetv
