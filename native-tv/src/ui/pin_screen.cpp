// The admin PIN prompt: the four digits on the keypad of the setup pages. Done posts them to
// /api/admin/unlock; the session that comes back goes to the services, which send it with every
// request from then on. The action the server refused is not repeated: the screen says it is
// unlocked, goes back to where it came from and the person does the action again.
//
// "pin:set" is the same keypad for a TV with no PIN, opened from Settings: Done posts the setup
// wizard's adminPin action, which the server takes from the TV itself whenever no PIN is set. It
// goes through the optimistic layer, whose answer comes back through the host's memory.
#include "domain/say.hpp"
#include "domain/setup_pages.hpp"
#include "ui/application.hpp"
#include "ui/keyboard_pad.hpp"
#include "ui/kit/entry.hpp"
#include "ui/kit/tuning.hpp"
#include "ui/optimistic.hpp"
#include "ui/overlay_routes.hpp"
#include "ui/pin_screen.hpp"
#include <algorithm>

namespace nativetv {
namespace {
using kit::Enter;
using say::msg;
namespace ms = kit::motion::ms;

// What each part of the page is called in the entrance: its Motion id is "pin:e:<n>".
enum Item { Label = 0, Title, Lead, Field, Keys, Hints, Items };
constexpr const char *kChannel = "pin:unlock";
constexpr const char *kSetWrite = "pin:set";        // the optimistic layer's key for the write
constexpr const char *kSetReply = "pin.set.reply"; // where its answer waits for the screen
constexpr const char *kSettingsRoute = "dashboard:settings";
constexpr float kLeft = 80, kRight = 944;
constexpr Rect kHints = {80, 998, 0, 30};

class PinScreen final : public ScreenView {
  public:
    explicit PinScreen(bool setting) : setting_(setting) {}
    std::string name() const override {
        return setting_ ? "pin:set" : "pin";
    }
    // Setting a PIN, a refusal for want of one means another client set it meanwhile; this screen
    // says so itself rather than turn into the unlock prompt.
    bool takesAdminPin() const override {
        return !setting_;
    }
    bool hasBar() const override {
        return false;
    }
    void enter(ScreenHost &host) override {
        KeyboardPad::Options options;
        options.id = "pin:kb";
        options.maximum = kAdminPinLength;
        options.digits = true;
        pad_.begin(host.motion(), "", options);
        host.memory().erase(kSetReply); // the answer to a write an earlier visit left behind
        pad_.setDone(setting_ ? msg("tv.pin.set", "Set PIN") : msg("tv.pin.unlock", "Unlock"),
                     "check");
        // The parts rise in one after another, as the setup pages' do (spec 5.6).
        for (int item = 0; item < Items; ++item) {
            const std::string id = "pin:e:" + std::to_string(item);
            host.motion().set(id, 1);
            host.motion().tween(id, 0, ms::base, Easing::out(),
                                kit::motion::stagger::pageBase + kit::motion::stagger::pageItem * item);
        }
    }
    void leave(ScreenHost &host) override {
        host.services().cancel(kChannel);
        host.motion().erasePrefix("pin:");
    }
    bool key(ScreenHost &host, Key key) override {
        if (!waiting_) {
            const KeyboardPad::Result result = pad_.key(host.motion(), host.nowMs(), key);
            if (result == KeyboardPad::Result::Done)
                submit(host);
            else if (result == KeyboardPad::Result::Edited)
                message_.clear();
        }
        host.invalidate();
        return true;
    }
    // Back cancels: nothing was unlocked and the refused action stays undone, or no PIN is set.
    bool back(ScreenHost &host) override {
        leaveScreen(host);
        return true;
    }
    void click(ScreenHost &host, const std::string &hit) override {
        if (!waiting_ && pad_.click(host.motion(), host.nowMs(), hit) == KeyboardPad::Result::Done)
            submit(host);
        host.invalidate();
    }
    bool text(ScreenHost &host, const std::string &text) override {
        if (waiting_)
            return false;
        if (pad_.type(host.nowMs(), text) == KeyboardPad::Result::Edited)
            message_.clear();
        host.invalidate();
        return true;
    }
    void response(ScreenHost &host, const Response &reply) override;
    bool update(ScreenHost &host) override {
        if (setting_ && settled(host))
            return true;
        const bool lit = pad_.caretLit(host.nowMs());
        if (lit == caretLit_)
            return false;
        caretLit_ = lit;
        return true;
    }
    void build(ScreenHost &host, kit::Paint paint) override;
    Json snapshot() const override {
        Json value = Json::object();
        value.set("digits", Json::numeric(static_cast<double>(pad_.value().size())));
        value.set("message", Json::text(message_));
        value.set("waiting", Json::flag(waiting_));
        value.set("setting", Json::flag(setting_));
        value.set("focusedKey", Json::text(pad_.focusedKey()));
        return value;
    }

  private:
    bool settled(ScreenHost &host);
    // Setting is reached only from Settings, and returns there; the prompt returns to the screen
    // whose action was refused.
    void leaveScreen(ScreenHost &host) {
        host.open(setting_ ? std::string(kSettingsRoute) : returnRoute(host.cameFrom()));
    }
    void submit(ScreenHost &host);
    void refused(ScreenHost &host, const std::string &text) {
        message_ = text;
        pad_.setValue("", host.nowMs());
    }
    Enter enterOf(ScreenHost &host, int item) const {
        const double hidden = host.motion().value("pin:e:" + std::to_string(item));
        return {static_cast<float>(1 - hidden), static_cast<float>(28 * hidden)};
    }

    bool setting_;
    KeyboardPad pad_;
    std::string message_;
    bool waiting_ = false, caretLit_ = true;
};

void PinScreen::submit(ScreenHost &host) {
    if (pad_.value().size() != kAdminPinLength) {
        message_ = pinWords().incomplete;
        return;
    }
    message_.clear();
    if (setting_) {
        ScreenHost *application = &host;
        const Json body = pinBody(pad_.value());
        Write write;
        write.operation = Operation::Setup;
        write.body = [body](const Json &) { return body; };
        write.failure = msg("setup.pin.failed", "The PIN could not be saved");
        write.done = [application](bool ok, const Json &reply) {
            Json result = Json::object();
            result.set("ok", Json::flag(ok));
            result.set("reply", reply);
            application->memory()[kSetReply] = result;
            application->invalidate();
        };
        waiting_ = host.optimistic().run(kSetWrite, write);
    } else {
        Json body = Json::object();
        body.set("pin", Json::text(pad_.value()));
        waiting_ = host.services().write(kChannel, Operation::AdminUnlock, body) != 0;
    }
    if (!waiting_)
        message_ = msg("tv.pin.busy", "Too many pending requests. Try again.");
}
// The answer to setting a PIN. A refusal has had its toast from the layer; one for want of the PIN
// means another client set one meanwhile.
bool PinScreen::settled(ScreenHost &host) {
    auto found = host.memory().find(kSetReply);
    if (found == host.memory().end())
        return false;
    const bool ok = found->second["ok"].boolean();
    const Json reply = found->second["reply"];
    host.memory().erase(found);
    waiting_ = false;
    if (ok) {
        host.services().adminSession(reply["session"].string());
        host.toast(msg("tv.pin.saved", "Admin PIN set"));
        leaveScreen(host);
    } else if (reply["pin"].boolean()) {
        host.toast(msg("tv.pin.already", "An admin PIN is already set"));
        leaveScreen(host);
    } else
        refused(host, reply["error"].string(msg("setup.pin.failed", "The PIN could not be saved")));
    return true;
}
void PinScreen::response(ScreenHost &host, const Response &reply) {
    if (setting_ || reply.channel != kChannel)
        return;
    waiting_ = false;
    const Json data = reply.json();
    if (reply.ok() && data["ok"].boolean()) {
        host.services().adminSession(data["session"].string());
        host.toast(msg("tv.pin.unlocked", "Unlocked. Do that again."));
        host.open(returnRoute(host.cameFrom())); // this screen is gone from here on
        return;
    }
    if (reply.status == 409) {
        // The PIN was removed (in the dashboard) since the action was refused: nothing is locked.
        host.toast(msg("tv.pin.none", "No admin PIN is set. Do that again."));
        host.open(returnRoute(host.cameFrom()));
        return;
    }
    const long wait = static_cast<long>(data["retryAfter"].number());
    if (reply.status == 429 || (reply.status == 403 && wait > 0)) {
        Json values = Json::object();
        values.set("n", Json::text(std::to_string(std::max<long>(wait, 1))));
        refused(host, msg("tv.pin.locked", "Try again in {n} s", values));
    } else if (reply.status == 403)
        refused(host, msg("tv.pin.wrong", "Wrong PIN. Try again."));
    else
        refused(host, msg("tv.pin.failed", "The TV did not answer. Try again."));
    host.invalidate();
}
void PinScreen::build(ScreenHost &host, kit::Paint paint) {
    Scene &scene = paint.scene;
    {
        kit::Layer layer(scene, enterOf(host, Label));
        scene.shape({kLeft, 176 + 9, 10, 10}, kit::color::accent, 5);
        paint.glyphs.text(scene, {kLeft + 22, 176, 738, 28}, pinWords().label, kit::type::labelL,
                          kit::color::accent);
    }
    {
        kit::Layer layer(scene, enterOf(host, Title));
        paint.glyphs.text(scene, kit::metrics::setup::title,
                          setting_ ? msg("tv.pin.setTitle", "Set an admin PIN")
                                   : msg("tv.pin.title", "Enter the admin PIN"),
                          kit::type::setupTitle, kit::color::onSurface, Node::Align::Left, 2);
    }
    {
        kit::Layer layer(scene, enterOf(host, Lead));
        paint.glyphs.text(scene, {kLeft, 382, 700, kit::type::body.line * 8},
                          setting_ ? msg("tv.pin.setLead",
                                         "Four digits that the TV and the web dashboard ask for "
                                         "before installing apps, restarting the TV and the other "
                                         "actions that open it up. Change or remove it on the web "
                                         "dashboard's Server tab.")
                                   : msg("tv.pin.lead",
                                         "That needs the four-digit admin PIN. Once entered, it "
                                         "stays unlocked until ten minutes pass without use."),
                          kit::type::body, kit::color::onSurface2, Node::Align::Left, 8);
    }
    {
        kit::Layer layer(scene, enterOf(host, Field));
        const bool failing = !message_.empty();
        paint.glyphs.text(scene, {kRight, 176, 896, kit::type::title.line},
                          failing ? message_ : msg("tv.pin.field", "Four digits"), kit::type::title,
                          failing ? kit::color::warn : kit::color::onSurface2);
        kit::textField(paint, pad_.field(host.nowMs(), kit::metrics::setup::field,
                                         pinWords().placeholder, true));
    }
    pad_.paint(paint, host.motion(), enterOf(host, Keys));
    kit::hintBar(paint, kHints,
                 {{"", msg("setup.hint.move", "Move")},
                  {"OK", msg("setup.hint.type", "Type")},
                  {"Back", msg("tv.pin.cancel", "Cancel")}},
                 enterOf(host, Hints));
}
} // namespace

std::unique_ptr<ScreenView> makePinScreen(const std::string &route) {
    if (route == "pin" || route == "pin:set")
        return std::unique_ptr<ScreenView>(new PinScreen(route == "pin:set"));
    return nullptr;
}
} // namespace nativetv
