#pragma once

#include "core/json.hpp"
#include "daemon/json_file.hpp"
#include <functional>
#include <string>

namespace nativetv {
namespace daemon {

// What picture profiles need of the TV: com.webos.service.settings, method by method. False
// when it did not answer; a reply it refused (returnValue false) is an answer.
struct PictureProfilesDeps {
    std::function<bool(const std::string &method, const Json &payload, Json &reply)> settings;
    // Waits between two looks at a picture mode being changed.
    std::function<void(int milliseconds)> pause;
};

// LG's picture settings kept under a name, after Glasshouse's saved-pictures.js. A profile is
// a picture mode, the settings LG's menu offered in it and the dynamic range it was saved in.
// Using one writes only what differs, for the input on screen, and only in that dynamic
// range: LG keeps the modes and settings of SDR, HDR and Dolby Vision apart. The unsaved
// settings it replaces are kept once, for undo.
//
// Calls are made one at a time: the caller holds the lock on the TV's settings.
class PictureProfiles {
  public:
    PictureProfiles(const std::string &path, PictureProfilesDeps deps);

    // {profiles: [{id, called, detail, range, on, fits}], undo: {called, detail} or null}.
    // on: it matches the picture now. fits: it can be used for what is on screen.
    Json list() const;
    // [{id, called}], from the file alone.
    Json names() const;
    // The id of the profile that matches the picture now, or null.
    Json current() const;

    // Each answers {ok} or {ok, error}.
    Json save(const Json &name);
    Json use(const std::string &idOrName);
    Json rename(const std::string &id, const Json &name);
    Json remove(const std::string &id);
    Json undo();

  private:
    struct Picture;
    struct Kept;

    Kept read() const;
    bool write(const Kept &kept) const;
    bool onScreen(Picture &picture) const;
    // The settings LG's menu offers in the mode on screen, or no value when none can be read.
    Json capture(const Picture &picture) const;
    // The mode on screen changed to one the TV offers there, and the picture in it.
    std::string changeMode(Picture &picture, const std::string &mode) const;
    std::string writeDifferences(const Json &profile, const Picture &picture) const;
    std::string refusalFor(const Json &profile, const Picture &picture) const;

    JsonFile file_;
    PictureProfilesDeps deps_;
};

} // namespace daemon
} // namespace nativetv
