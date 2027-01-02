#pragma once
#include "core/json.hpp"
#include <functional>
#include <map>
#include <set>
#include <string>

namespace nativetv {
/*
 * Fork: what Home showed last, kept beside the client's config, so the client opens with it instead of
 * black while the server is still starting: the server's last answer and the icons of its apps. The
 * wallpaper is not copied; it is read from where the server keeps it.
 *
 * Until the server has answered, pictures come from here, and the others wait instead of failing. Then all
 * of them are asked for, so what changed meanwhile is put right.
 */
class HomeMemory {
  public:
    using Ask = std::function<bool(const std::string &asset)>;
    using Give = std::function<void(const std::string &asset, std::string bytes)>;

    // `folder` holds the copies, `dataRoot` is the server's. An empty folder remembers nothing.
    HomeMemory(const std::string &folder, const std::string &dataRoot);
    // The server's last answer, or an invalid value.
    Json catalogue() const;
    // The loader wants a picture. False when it cannot be had.
    bool want(const std::string &asset, const Ask &ask);
    // The pictures kept here that were asked for since the last call.
    void give(const Give &to);
    // The server has answered: from now on it is asked, first for everything wanted so far.
    void answered(const Ask &ask);
    void keepCatalogue(const Json &catalogue);
    // A picture from the server. True when another one was shown from here in its place.
    bool keepPicture(const std::string &asset, const std::string &bytes);
    // Writes one of the files that changed: for a moment in which nothing is drawn, or only Home's wallpaper
    // moves. Nothing to do costs nothing.
    void writeOne();

  private:
    std::string path(const std::string &asset) const;
    std::string folder_, dataRoot_;
    bool answered_ = false;
    std::set<std::string> waiting_, kept_;
    std::map<std::string, std::string> shown_; // from here, until the server's copy has come
    std::map<std::string, std::string> unwritten_; // by file
};
// Beside the client's config, and the server's folder above it.
std::string homeMemoryFolder(const std::string &configPath);
std::string homeMemoryDataRoot(const std::string &configPath);
} // namespace nativetv
