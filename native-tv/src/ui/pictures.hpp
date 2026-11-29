#pragma once
#include "graphics/image_loader.hpp"
#include <cmath>
#include <string>

namespace nativetv {
// The texels a picture is asked for at: its drawn size plus a tenth, so a focus scale up stays
// sharp. A caller that asks ahead of the draw (Home's icons) must ask for the same size, or the
// picture is decoded twice.
inline int pictureTexels(float side) {
    return static_cast<int>(std::lround(side * 1.1f));
}
// Fork: a picture that grows further on focus than a tenth (an app's icon in an app bar, which the
// Floating Cards raise to 1.3) is asked for at its largest, `headroom` times its drawn side: drawn at
// rest it is shrunk, which stays sharp, where a picture stretched past its texels softens.
inline int pictureTexels(float side, float headroom) {
    return static_cast<int>(std::lround(side * headroom));
}
inline bool appIcon(const std::string &id) {
    return id.compare(0, 4, "app:") == 0;
}
// Where the scene gets pictures from: the main loop backs it with the ImageLoader, tests with
// nothing (every picture then stays a placeholder). Ids are the opaque references the models
// use ("app:<id>", "tmdb:w500:/x.jpg", "wallpaper:night@3").
class Pictures {
  public:
    virtual ~Pictures() = default;
    // Asks for the picture at the size it will be drawn; texture 0 until it is ready.
    virtual ImageView view(const std::string &id, int width, int height, ImageFit fit,
                           double nowMs) = 0;
};
} // namespace nativetv
