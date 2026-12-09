#pragma once
// Fork (Horizon): what the look takes from the wallpaper on show, set once per frame by the
// application before anything is drawn: the accent colour (focus halos, selections, progress)
// and the blurred copy of the wallpaper that glass surfaces show through (kit::glass). With no
// wallpaper the accent is the token's and glass is a translucent deep fill.
#include "core/json.hpp"
#include "ui/kit/focus.hpp"
#include <string>

namespace nativetv {
namespace kit {
namespace theme {
struct Theme {
    Color accent = color::accent;
    // A gallery picture's blurred copy ("wallpaper:g07-blur@r3"), empty when there is none.
    std::string glass;
};
Theme &current();
inline Color accent() {
    return current().accent;
}
inline Color accentDim() {
    return focus::withAlpha(current().accent, alpha::accentDim.a);
}
// The shadow of a focused element: a halo in the accent all round it, growing with focus.
inline Shadow halo(const focus::Look &look) {
    return {0, 0, look.shadowBlur * .6f, 6 * look.ringAlpha,
            focus::withAlpha(current().accent, alpha::halo.a * look.ringAlpha)};
}
// The blurred copy of a gallery wallpaper asset ("wallpaper:g07", "wallpaper:g07-fit@r3"):
// what glass samples. Empty for anything else (the time-of-day washes, uploaded slots).
std::string glassOf(const std::string &asset);
// The accent a gallery picture carries ("accent": "#rrggbb" in its gallery entry, measured by
// fork-tools/prepare-wallpapers.py), for the asset on show; the token's accent otherwise.
Color accentOf(const std::string &asset, const Json &gallery);
} // namespace theme
} // namespace kit
} // namespace nativetv
