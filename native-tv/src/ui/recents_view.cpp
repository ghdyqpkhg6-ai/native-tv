// The recent apps, drawn over the page they were opened from: a veil, one row of app cards,
// Close under the focused one and Close all above the row.
#include "ui/application.hpp"
#include "ui/home_layout.hpp"
#include "ui/kit/entry.hpp"
#include <algorithm>

namespace nativetv {
namespace {
// The app's own icon beside its name, under its picture, and on the card itself while there is none.
void appPicture(const Frame &frame, kit::Paint paint, const Card &app, const Rect &rest, float focus) {
    constexpr float small = 40;
    Scene &scene = paint.scene;
    const std::string style = frame.state.catalogue["layout"]["iconStyle"].string("colour");
    const std::string icon = "app:" + app.id + (style == "colour" ? "" : "@" + style);
    const auto corner = [](float size) {
        return kit::look::appRadius < 0 ? size / 2 : kit::look::appRadius * size / kit::look::appW;
    };
    if (app.image.empty()) {
        const float size = rest.h * .52f;
        scene.pushTransform(kit::focus::transformAt(rest, kit::focus::scaleAt(kit::motion::scale::card, focus)));
        scene.picture({rest.x + (rest.w - size) / 2, rest.y + (rest.h - size) / 2, size, size}, 0, corner(size)).value = icon;
        scene.popTransform();
    }
    const float words = std::min(paint.glyphs.measure(app.title, kit::type::labelL) + 2, rest.w - small - kit::space::x12);
    const float x = rest.x + (rest.w - words - small - kit::space::x12) / 2, y = rest.y + rest.h + 28;
    scene.pushOpacity(.7f + .3f * focus);
    scene.picture({x, y, small, small}, 0, corner(small)).value = icon;
    paint.glyphs.text(scene, {x + small + kit::space::x12, y + (small - kit::type::labelL.line) / 2, words, kit::type::labelL.line},
                      app.title, kit::type::labelL, kit::color::onSurface);
    scene.popOpacity();
}
void nothingOpen(kit::Paint paint, const std::string &line, const std::string &more) {
    const float middle = kit::canvas::height / 2;
    paint.glyphs.text(paint.scene, {kit::canvas::safeX, middle - kit::type::title.line, kit::canvas::width - 2 * kit::canvas::safeX, kit::type::title.line},
                      line, kit::type::title, kit::color::onSurface, Node::Align::Center);
    paint.glyphs.text(paint.scene, {kit::canvas::safeX, middle + kit::space::x12, kit::canvas::width - 2 * kit::canvas::safeX, kit::type::body.line},
                      more, kit::type::body, kit::color::onSurface2, Node::Align::Center);
}

// A pill that fills with the focus colour: Close all and Close.
void pill(kit::Paint paint, Rect rest, const std::string &label, const std::string &id,
          float focus) {
    kit::focus::Look look = kit::focus::lookAt(rest, 1.06f, focus);
    Scene &scene = paint.scene;
    Transform scale = kit::focus::transformAt(rest, look.scale);
    scene.pushTransform(scale);
    Node &base = scene.shape(rest, kit::focus::mix(kit::color::surface2, kit::color::focusFill, focus),
                             rest.h / 2);
    if (focus > 0) {
        if (!kit::look::liftFocus)
            base.ring = {0, kit::elevation::focusRingWidth,
                         kit::focus::withAlpha(kit::elevation::focusRingColor, focus * .6f)};
        base.shadow = {0, look.shadowDy, look.shadowBlur, 0, {0, 0, 0, look.shadowAlpha}};
    }
    paint.glyphs.text(scene, {rest.x, rest.y + (rest.h - kit::type::labelL.line) / 2, rest.w,
                              kit::type::labelL.line},
                      label, kit::type::labelL,
                      kit::focus::inkAt(kit::color::onSurface, kit::color::onFocus, focus),
                      Node::Align::Center);
    scene.popTransform();
    scene.hits.push_back({look.rect, id});
}
} // namespace

void drawRecents(kit::Paint paint, const Frame &frame) {
    const RecentState &recent = frame.state.recents;
    const Motion &motion = frame.motion;
    Scene &scene = paint.scene;
    float open = static_cast<float>(std::min(1.0, motion.value("rec")));
    if (open <= .002f)
        return;
    const bool floating = kit::look::floating;
    if (!kit::look::soft) // there Home fades under it, on the softened wallpaper
        scene.shape({0, 0, kit::canvas::width, kit::canvas::height},
                    kit::focus::withAlpha(kit::color::ink, .97f * open));
    scene.pushOpacity(open);
    scene.pushTransform(Transform::translate(0, (kit::look::glide ? kit::layout::rise : 24) * (1 - open)));
    paint.glyphs.text(scene, floating ? kit::geometry::headTitle() : kit::geometry::pageTitle(1000), "Recent apps",
                      kit::type::headline, kit::color::onSurface);
    if (floating && recent.cards.empty()) {
        const bool loading = recent.status.find("Loading") == 0, failed = recent.status.find("Could not") == 0;
        if (loading)
            kit::spinner(paint, {kit::canvas::width / 2 - 28, kit::canvas::height / 2 - 28, 56, 56}, frame.nowMs,
                         kit::color::onSurface2);
        else
            nothingOpen(paint, failed ? "Recent apps are unavailable" : "Nothing is open",
                        failed ? recent.status : "Apps stay here while they are open.");
    } else if (recent.cards.empty()) {
        std::string line = recent.status.find("Loading") == 0     ? recent.status
                           : recent.status.find("Could not") == 0 ? "Recent apps are unavailable"
                                                                  : "Nothing is open";
        paint.glyphs.text(scene, kit::geometry::pageSubtitle(1400), line, kit::type::body,
                          kit::color::onSurface2);
        if (recent.status.find("Loading") != 0 && !recent.status.empty() &&
            recent.status != "Apps stay here while they are open.")
            paint.glyphs.text(scene, {kit::canvas::safeX, 280, 1400, kit::type::body.line},
                              recent.status, kit::type::body, kit::color::onSurface3);
    } else {
        if (!floating)
            paint.glyphs.text(scene, kit::geometry::pageSubtitle(1000),
                              std::to_string(recent.cards.size()) + " open", kit::type::body,
                              kit::color::onSurface2);
        pill(paint, {kit::canvas::width - kit::canvas::safeX - 200, floating ? kit::layout::headTop : 176, 200, 56},
             "Close all",
             "recents-all", static_cast<float>(motion.value("rfa")));
    }
    const float scroll = static_cast<float>(motion.value("rcx"));
    for (size_t i = 0; i < recent.cards.size(); ++i) {
        const Card &app = recent.cards[i];
        Rect rest = home::recentCard(i);
        rest.x += scroll;
        if (rest.x + rest.w < -60 || rest.x > kit::canvas::width + 60)
            continue;
        float focus = static_cast<float>(motion.value(home::id("rf", i)));
        kit::PosterCard card;
        card.rest = rest;
        card.id = "recent:" + std::to_string(i);
        card.image = app.image;
        card.focus = focus;
        kit::card(paint, card);
        if (floating) {
            appPicture(frame, paint, app, rest, focus);
            if (focus > .004f)
                pill(paint, {rest.x + (rest.w - 140) / 2, rest.y + rest.h + 88, 140, 52}, "Close",
                     "recent-close:" + std::to_string(i), static_cast<float>(motion.value("rfx")));
            continue;
        }
        if (app.image.empty()) {
            // No snapshot: the app's initial on the card.
            size_t end = std::min<size_t>(1, app.title.size());
            while (end < app.title.size() &&
                   (static_cast<unsigned char>(app.title[end]) & 0xc0) == 0x80)
                ++end;
            scene.pushTransform(kit::focus::transformAt(
                rest, kit::focus::scaleAt(kit::motion::scale::card, focus)));
            paint.glyphs.text(scene, {rest.x, rest.y + (rest.h - kit::type::display.line) / 2,
                                      rest.w, kit::type::display.line},
                              app.title.substr(0, end), kit::type::display, kit::color::onSurface2,
                              Node::Align::Center);
            scene.popTransform();
        }
        paint.glyphs.text(scene, {rest.x, rest.y + rest.h + 28, rest.w, kit::type::labelL.line},
                          app.title, kit::type::labelL,
                          kit::focus::withAlpha(kit::color::onSurface, .6f + .4f * focus));
        if (focus > .004f)
            pill(paint, {rest.x + (rest.w - 140) / 2, rest.y + rest.h + 72, 140, 48}, "Close",
                 "recent-close:" + std::to_string(i), static_cast<float>(motion.value("rfx")));
    }
    scene.popTransform();
    scene.popOpacity();
    if (floating) {
        std::vector<kit::Hint> hints = {{"Back", "Return"}};
        if (!recent.cards.empty())
            hints = {{"OK", "Open"}, {"Red", "Close it"}, {"Back", "Return"}};
        kit::hintCapsule(paint, hints, open);
        return;
    }
    paint.glyphs.text(scene, {kit::canvas::safeX, 980, 1400, kit::type::labelM.line},
                      "Back to return  ·  Red closes the focused app", kit::type::labelM,
                      kit::color::onSurface3);
}
} // namespace nativetv
