// Fork: the live wallpaper screen saver. After its idle time the server brings Native Tv to the front
// (daemon/screen_time_enforcer.cpp) and the heartbeat routes here. The page leaves the window
// see-through so the video plays under it on the TV's video plane (application.cpp asks for the
// saver's video while this is the screen), with the time and date small in a corner. They step
// between nine places a few pixels apart, one a minute, and nothing else moves, so the page asks for
// no frames of its own and the decoder does the work. Any key or click closes it, and the server
// brings back the app that was open before.
#include "core/operations.hpp"
#include "ui/application.hpp"
#include "ui/overlay_routes.hpp"
#include "ui/kit/widgets.hpp"

namespace nativetv {
namespace {
constexpr kit::TypeStyle kTime = {64, 72, 300, -0.02f};
constexpr Color kClear = {0, 0, 0, 0};

class SaverScreen final : public ScreenView {
  public:
    std::string name() const override {
        return "saver";
    }
    bool hasBar() const override {
        return false;
    }
    bool paintsWall() const override {
        return true;
    }
    bool takesAdminPin() const override {
        return false;
    }
    bool key(ScreenHost &host, Key) override {
        close(host);
        return true;
    }
    bool back(ScreenHost &host) override {
        close(host);
        return true;
    }
    void click(ScreenHost &host, const std::string &) override {
        close(host);
    }
    void build(ScreenHost &host, kit::Paint paint) override {
        const ViewState &state = host.view();
        Scene &scene = paint.scene;
        scene.background = kClear;
        const int step = ((state.minute % 9) + 9) % 9;
        const float x = 96 + static_cast<float>(step % 3) * 14, y = 900 - kTime.line + static_cast<float>(step / 3) * 10;
        // A soft shade in the corner, so the white reads over a bright frame of the video.
        Node &shade = scene.shape({0, 600, 960, 480}, kClear);
        shade.gradient = Gradient::between(45, {0, 0, 0, .5f}, {0, 0, 0, 0});
        paint.glyphs.text(scene, {x, y, 640, kTime.line}, homeClockText(state), kTime, {1, 1, 1, .92f});
        paint.glyphs.text(scene, {x + 4, y + kTime.line, 760, kit::type::labelL.line}, homeDateText(state),
                          kit::type::labelL, {1, 1, 1, .72f});
        scene.hits.push_back({{0, 0, kit::canvas::width, kit::canvas::height}, "saver:close"});
    }

  private:
    // Once: the key that closes the saver may repeat while the page leaves.
    void close(ScreenHost &host) {
        if (closed_)
            return;
        closed_ = true;
        host.services().write("saver", Operation::HomeSaver, Json::object());
        host.open("home");
    }
    bool closed_ = false;
};
} // namespace

std::unique_ptr<ScreenView> makeSaverScreen(const std::string &route) {
    return route == "saver" ? std::unique_ptr<ScreenView>(new SaverScreen()) : nullptr;
}
} // namespace nativetv
