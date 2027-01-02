#pragma once
#include "core/services.hpp"
#include "domain/models.hpp"
#include "ui/kit/ambience.hpp"
#include "ui/kit/widgets.hpp"
#include "ui/motion/motion.hpp"
#include "ui/optimistic.hpp"
#include "ui/pictures.hpp"
#include "ui/scene.hpp"
#include "ui/screen.hpp"
#include <cstdint>
#include <map>
#include <memory>

namespace nativetv {
enum class Screen {
    Splash,
    Home,
    Dashboard,
    Quick, // the recent apps (the drawer, Profiles, Details and the editors are registered screens)
    Setup,
    Catalog,
    Qr,
    Kit
};
// What the hero shows: the lines of a card and the artwork behind them, as two layers that
// cross-fade (the newest is drawn last).
struct HeroText {
    // source: the row the card came from; facts: year, rating, length; image and hint: an app's
    // icon and what OK does, in place of a title's description.
    std::string source, title, facts, description, image, hint;
    bool operator==(const HeroText &other) const {
        return source == other.source && title == other.title && facts == other.facts &&
               description == other.description && image == other.image && hint == other.hint;
    }
};
// What a page without art washes in: the Apps page uses it rather than the last hero's tint, which
// made the same page olive or red depending on the title seen before it.
// It is the theme's: teal for n-google-tv, black for n-oled-care.
inline Color neutralWash() {
    return kit::color::wash;
}
struct HeroArt {
    std::string image[2];
    float artAlpha[2] = {1, 1}; // a focused app keeps the pick's picture, dimmed, under its tint
    Color tint[2] = {neutralWash(), neutralWash()};
    int newest = 0;       // the layer that took the latest picture
    std::string shownId;  // card the layers are showing
    HeroText text;        // the lines on screen; changes after the old ones have left
    Color wallTint = neutralWash(); // what pages without art wash in
};
// Fork: how a gallery wallpaper is drawn. Empty mode is a time-of-day picture, drawn as before.
// "fill" covers the screen with the prepared crop; "fit" centres the whole picture on the ink;
// "blur" centres it over its own blurred, darkened copy. fitW and fitH are the centred picture's
// size at 1920x1080; a picture prepared as a whole softened screen (fork-tools/prepare-wallpapers.py)
// gives 1920x1080 and covers it.
struct WallpaperLook {
    std::string mode;
    float fitW = 0, fitH = 0;
    bool operator==(const WallpaperLook &other) const {
        return mode == other.mode && fitW == other.fitW && fitH == other.fitH;
    }
    bool operator!=(const WallpaperLook &other) const {
        return !(*this == other);
    }
};
std::string wallpaperBackdrop(const std::string &asset);
// The softened copy of any gallery picture ("wallpaper:g07@r" and "wallpaper:g07-fit@r" ->
// "wallpaper:g07-blur@r"); "" for the time-of-day washes, which have none.
std::string wallpaperSoft(const std::string &asset);
Rect wallpaperFitRect(const WallpaperLook &look);
bool wallpaperFitCovers(const WallpaperLook &look);
// An app or input on its way to the front (OK on it, in a theme with look::glide): a dark card grows out of its
// tile, takes the picture to the middle of the screen and stays until the TV shows the app. It goes back
// into the tile when the client comes to the front again, when Back is pressed and when nothing opened.
struct HomeOpening {
    bool on = false;       // the card that grows from the tile shows (look::glide)
    bool asked = false;    // the server has not answered yet: another OK waits
    bool answered = false; // the server has asked the TV to open it
    uint32_t at = 0;       // when OK was pressed, then when the answer came
    Rect from;             // the item at its focused size
    float radius = 0;
    std::string image, icon, title;
};
struct HomeState {
    HomeOpening opening;
    bool softReady = false; // the shown wallpaper's softened copy has arrived (look::soft)
    size_t tab = 0, row = 0, column = 0, nav = 0;
    bool navigation = false;
    bool arranging = false; // a kind's row is lifted as a card: its apps are edited, the card moved
    bool carrying = false;     // ... and the focused app on it is picked up: Left and Right move it
    bool carryingKind = false; // ... or the card is picked up: Up and Down move it
    int arrangeFocus = 0;      // 0 the card's apps; 1 Hide, 2 Move kind, 3 Done, the buttons above them
    // Holding OK on an app opens its menu, anchored to it: `appMenuItems` are "move", "hide" (not
    // for LG Home) and "hidden" (while the list has hidden apps), `appMenuItem` the focused one and
    // `appMenuApp` the app it was opened on. Up and Down choose, OK acts, Back, Left and Right close.
    bool appMenu = false;
    size_t appMenuItem = 0;
    std::vector<std::string> appMenuItems;
    std::string appMenuApp;
    // Moving an app (Move in its menu): Left and Right swap it with its neighbour of the same kind,
    // OK or Back puts it down and saves. The row lists the shown apps only.
    bool editing = false;
    std::vector<Tab> tabs;
    std::vector<CardRow> rows;
    Card hero;                 // the card the hero is showing or about to show
    std::vector<Card> spotlight; // the top picks the hero cycles through
    bool picksTaken = false;     // the spotlight is out of the top picks row (homeData)
    size_t spotIndex = 0;
    HeroArt art;
    Json picture;
    std::string pictureKey;
    std::string wallpaperShown, wallpaperTarget, wallpaperFrom;
    float wallpaperShownOpacity = 0, wallpaperTargetOpacity = 0, wallpaperFromOpacity = 0,
          wallpaperProgress = 1;
    WallpaperLook wallpaperShownLook, wallpaperTargetLook, wallpaperFromLook;
    uint32_t wallpaperTransitionAt = 0;
    bool wallpaperTransition = false, wallpaperFailed = false;
    unsigned sourceGeneration = 0, pictureGeneration = 0;
};
struct MenuState {
    size_t tab = 0, selected = 0;
    std::string level, sub;
    std::vector<MenuRow> rows;
};
struct RecentState {
    std::vector<Card> cards;
    size_t selected = 0;
    enum class Focus { Card, Close, All };
    Focus focus = Focus::Card;
    std::string status;
    unsigned revision = 0;
};
struct ViewState {
    Screen screen = Screen::Home;
    HomeState home;
    MenuState menu;
    RecentState recents;
    std::string toast, qr, kitComponent;
    bool busy = false, light = false, serverSilent = false;
    bool installRoot = false, installReplace = false;
    int hour = 0, minute = 0, weekday = 0, day = 1, month = 0;
    Json catalogue, discover, guide, stats, caps, setup, menuData, catalog, install;
    // Title search needs a TMDB key and a theme with a feed: a client that read the feed under one
    // theme keeps it when it switches to a theme without one.
    bool titleSearch() const {
        return kit::look::discover && discover["titlesEnabled"].boolean();
    }
};
// What a view reads to draw a frame: the state the controllers keep and the animated values the
// motion engine owns. Views never change either.
struct Frame {
    const ViewState &state;
    const Motion &motion;
    double nowMs;
};
void drawHome(kit::Paint paint, const Frame &frame);
// The wallpaper: on Home as it is, on every other page softened and veiled in a theme with look::soft.
void drawBackdrop(kit::Paint paint, const Frame &frame);
// Home without its wallpaper, so a page can fade in over it.
void drawHomeContent(kit::Paint paint, const Frame &frame);
// The focused item's rect at its focused size, where its row and page come to rest.
Rect homeFocusedRect(const ViewState &state);
kit::Hero homeHeroOf(const Frame &frame);
Color homeAppColor(const Card &card);
std::string homeClockText(const ViewState &state);
std::string homeDateText(const ViewState &state); // "Sunday 30 November"
void drawTopBar(kit::Paint paint, const Frame &frame, int pageTab);
void drawRecents(kit::Paint paint, const Frame &frame);
void drawMenu(Scene &scene, const ViewState &state);
// The dashboard's address as a code for a phone, in a floating theme.
void drawPhoneCode(kit::Paint paint, const Frame &frame);
class Application : private ScreenHost {
    Services &services_;
    ViewState state_;
    bool dirty_ = true, active_ = true, running_ = true;
    uint32_t now_ = 0, refreshAt_ = 0, toastUntil_ = 0, confirmUntil_ = 0;
    // The pending save already shows its own toast (an app hidden, and where to show it again):
    // its answer does not replace it with "Saved".
    bool saveToastShown_ = false;
    // Whether the server has said if first-run setup is done (/api/caps). Until it does, the
    // question is asked again every two seconds, and the client's own first frames stay behind the
    // ink cover for at most 2.5 s so the page that is about to be replaced is not seen.
    bool capsAnswered_ = false, holdForCaps_ = false;
    // Fork: Home shows what it showed last time (remember()); the server has not answered yet.
    bool remembered_ = false;
    // The address code is waiting for a caps answer: each refresh asks again until one comes.
    bool addressWaiting_ = false;
    // The one-time offer of OLED Care was opened this run; the server stops sending it once answered.
    bool themeOffered_ = false;
    const char *shownTheme_ = nullptr; // the theme the Home art's wash was last reset for
    const char *refreshedTheme_ = nullptr; // the theme Home's data was last asked for under
    uint32_t capsAt_ = 0;
    std::string initial_;
    unsigned recentSnapshot_ = 0;
    std::string confirmId_;
    Command pending_, confirming_;
    std::map<std::string, std::pair<size_t, size_t>> homePositions_;
    // Animation. One Motion holds every animated value; the clock reads the frame time handed to
    // update(), so a --time capture advances by whole frames and nothing else.
    Motion motion_;
    MotionClock clock_;
    Optimistic optimistic_; // after clock_: it reads the frame's time
    kit::LegacyGlyphs legacyGlyphs_;
    kit::Glyphs *glyphs_ = &legacyGlyphs_;
    Pictures *pictures_ = nullptr;
    Scene scene_;
    ScreenRegistry registry_;
    std::unique_ptr<ScreenView> screen_;
    bool barFocus_ = false, ambientOnly_ = false;
    // The registered screen showing, and where it was opened from. The admin PIN prompt is not
    // somewhere to come from: the screen it hands back to keeps the origin it had.
    std::string currentRoute_, cameFrom_;
    std::map<std::string, Json> memory_;  // what screens keep between openings
    // Home's choreography (home_motion.cpp).
    struct HomeFlow {
        bool entered = false;        // the page's entrance has played
        size_t rowsEntered = 0;      // rows whose entrance has been played (the apps lead the feed)
        size_t shown = 0;            // tab whose rows are on screen
        int pendingTab = -1;         // tab to show once the old page has left
        uint32_t swapAt = 0, commitAt = 0, textSwapAt = 0, wantSince = 0, lastKeyAt = 0, beatAt = 0,
                 waitFrom = 0;
        bool idle = false /* dimmed: any screen, see idleUpdate() */, heroWaiting = false, textPending = false, tabPending = false,
             waiting = false;
        std::string focusId, wantId;
        Card want;
        std::vector<std::string> tabTitles;
        unsigned beatFails = 0;
        // Fork: when the first read of the catalogue was left without an answer (0: it was not).
        uint32_t unansweredAt = 0;
        std::string build, layoutVersion;
        // The tab the page is on, or on its way to.
        size_t goingTo() const { return pendingTab >= 0 ? static_cast<size_t>(pendingTab) : shown; }
    } flow_;
    // ScreenHost
    Services &services() override {
        return services_;
    }
    Motion &motion() override {
        return motion_;
    }
    const ViewState &view() const override {
        return state_;
    }
    double nowMs() const override {
        return clock_.nowMs();
    }
    void toast(const std::string &value) override;
    bool barFocused() const override {
        return barFocus_;
    }
    void invalidate() override {
        dirty_ = true;
    }
    bool pictureReady(const std::string &asset) override;
    std::string cameFrom() const override {
        return cameFrom_;
    }
    std::map<std::string, Json> &memory() override {
        return memory_;
    }
    Optimistic &optimistic() override {
        return optimistic_;
    }
    bool isRecents() const;
    void homeStart();
    void homeData();
    void homeFocus(bool jump = false);
    void homeKeyMoved(Key key);
    void homeSelectTab(size_t tab);
    void homeUpdate();
    void homePlayEntrance(size_t firstRow = 0, size_t endRow = static_cast<size_t>(-1));
    void homeRetargetPill(bool jump);
    void homeRetargetFrame(bool jump);
    double homeRowTarget(size_t row) const;   // where the row's own scroll comes to rest
    double homeStackTarget() const;           // where the page's scroll comes to rest
    bool homeHasHero() const;
    void homeBarKey(Key key);
    void homeOpen(const Card &card);
    void homeOpened(const Response &response);
    void homeOpenEnd();
    void homeOpenTick();
    // 1 while the page on show sits on the softened wallpaper, 0 on Home itself.
    void retargetSoft(bool jump = false);
    // Whether the page on show reaches the bar with Up (and, in a floating theme, Down).
    bool pageBar() const;
    void homeRetargetHero(const Card &card, bool instant);
    void homeSwapText();
    // Idle dimming, for every screen but the splash (application.cpp).
    void idleUpdate();
    bool wake();
    void drawIdleDim(kit::Paint &paint);
    // Fork: Home's animation level and what follows from it (application.cpp).
    kit::MotionLevel motionLevel() const;
    void keepAtmosphere();
    bool atmosphereVisible() const;
    void playPageEnter();
    void drawPageEnter(kit::Paint &paint);
    void homeBeat(const Response *reply);
    // Fork: asks the server to keep Home's live wallpaper playing while Home is on screen, and to
    // stop it when Home leaves (daemon/home_video_player.hpp).
    void homeVideoTick();
    bool videoWanted_ = false, videoSound_ = false, videoSaver_ = false;
    bool saverOn_ = false; // fork: the server has a screen saver time set (the beat's "saverOn")
    uint32_t videoAskedAt_ = 0;
    void resolvePictures();
    void buildFrame();
    void askCaps();
    // The code Settings' Address opens: the dashboard's link from the caps just read, or why there
    // is none.
    void showAddress();
    // Shows the theme the server names (caps, then every catalogue answer), unless a change of the
    // person's is still being saved, and opens the one-time offer of OLED Care when the server sends it.
    void followTheme(const Json &data);
    // The theme in use is not the one the Home art and rows were built for: rebuild them, and read what
    // the theme's Home needs.
    void themeChanged();
    // Home's rows for a tab: with a feed, the catalogue's and the feed's; without one (look::discover
    // off) Home is the apps, the inputs and the panel's cards.
    std::vector<CardRow> homeRowsFor(const std::string &tab) const;
    bool coveredForCaps() const;
    void rebuildHome();
    void rebuildMenu();
    void refresh();
    void syncWallpaper();
    void startWallpaperTransition();
    void finishWallpaperTransition(bool chooseTarget);
    void updateWallpaperTransition();
    void clearPicture();
    void pictureResponse(const Response &response);
    void recentResponse(const Json &data);
    void recentKey(Key key);
    void recentsFocus(bool jump = false);
    void route(const std::string &path);
    void execute(const Command &command);
    void openDetails(const Json &item);
    void askAdminPin(const Response &response);
    void back();
    void screenKey(Key key);
    void homeArrange(Key key);
    void homeArrangeHide();
    void homeArrangeMoveKind(Key key);
    void homeArrangeButtons(Key key);
    void homeKindEditStart();
    void homeArrangeDone();
    void saveApps(const std::string &list, const std::vector<std::string> &shown, bool moved,
                  bool hiddenChanged, const Json &hiddenNow, const Json &kinds);
    std::string editedList() const;
    void homeAppMenuOpen();
    void homeAppMenuKey(Key key);
    void homeAppMenuSelect(size_t item);
    void homeAppMenuAct();
    void homeAppMenuClose();
    void homeHideApp();
    void homeEditStart();
    void homeEditKey(Key key);
    void homeEditDone();

  public:
    // Follows a route as a key press would ("home", "quick", "search", or a registered screen's).
    // The route is copied: a screen passes one of its own strings, and route() destroys the screen.
    void open(const std::string &path) override {
        route(std::string(path));
    }
    // Where screens are registered; the client fills it in registerScreens(), tests add their own.
    ScreenRegistry &screens() {
        return registry_;
    }
    explicit Application(Services &services, const std::string &initial = "home");
    // The real client keeps its first frames behind the ink until the server has said whether
    // first-run setup is needed (up to 2.5 s), so the page about to be replaced is never seen. Not
    // for the kit gallery, setup itself or the splash, which do not ask.
    void holdForSetupCheck() {
        holdForCaps_ = initial_.compare(0, 4, "kit:") != 0 && initial_.compare(0, 6, "setup:") != 0 &&
                       initial_ != "splash";
        dirty_ = true;
    }
    // Fork: the server's last answer, kept by the client (platform/home_memory.hpp): Home opens with it
    // at once, before the server is up, and its first answer takes its place. Before the first frame.
    void remember(const Json &catalogue);
    // The server's own answer is on show: invalid until there is one.
    Json answeredCatalogue() const {
        return remembered_ ? Json() : state_.catalogue;
    }
    void key(Key key);
    // OK held: on Home it opens the focused app's menu or lifts a kind's row; elsewhere it does nothing.
    void longPress();
    // Back held: on Home it opens the recent apps, the only way to them; a tap of Back never does.
    void longBack();
    void input(const std::string &text);
    void click(float x, float y);
    bool activate(const std::string &id);
    void imageReady(const std::string &path);
    void imageFailed(const std::string &path);
    std::string wallpaperPending() const;
    void active(bool value);
    void wallClock(int hour, int minute, int weekday = -1, int day = -1, int month = -1);
    // Advances the animation to `now`; true while the screen changes and must be drawn.
    bool update(uint32_t now);
    // Text and icons come from the glyph atlas and pictures from the image loader once the
    // client attaches them; without them (tests) text stays legacy nodes and pictures stay empty.
    void attach(kit::Glyphs &glyphs, Pictures &pictures);
    // The frame as of the last update(). The reference is valid until the next call.
    const Scene &frame();
    Scene scene() {
        return frame();
    }
    // True when only Ken Burns and the hero's progress moved: half the frame rate is enough.
    bool ambientOnly() const {
        return ambientOnly_;
    }
    // Whether the screen shows this text (for scripted checks; ignores the glyph atlas).
    bool shows(const std::string &text);
    Motion &animation() {
        return motion_;
    }
    bool running() const {
        return running_;
    }
    std::string screenName() const;
    Json snapshot() const;
    void response(const Response &response);
};
} // namespace nativetv
