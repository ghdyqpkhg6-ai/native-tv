#include "daemon/picture_profiles.hpp"
#include "domain/names.hpp"
#include "domain/say.hpp"
#include "service/lg_settings.hpp"
#include "service/saved_pages.hpp"
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <utility>
#include <vector>

namespace nativetv {
namespace daemon {
namespace {
const size_t kMaximumProfiles = 20;
const size_t kMaximumNameLength = 40;
const size_t kMaximumFileBytes = 512 * 1024;
// A mode change is written back by the TV: 136 ms on a C2, 41 ms on a B8 (Glasshouse).
const int kModePollMilliseconds = 100;
const int kModePolls = 30;

Json answer(const std::string &error) {
    Json result = Json::object();
    result.set("ok", Json::flag(error.empty()));
    if (!error.empty())
        result.set("error", Json::text(error));
    return result;
}

std::string unreadable() {
    return say::msg("pic.readFailed", "The TV’s picture settings could not be read.");
}
std::string gone() {
    return say::msg("srv.savedPic.gone", "That profile is no longer there.");
}
std::string notKept() {
    return say::msg("srv.savedPic.unkept", "The TV could not save the profile.");
}

std::string lowercase(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char character) {
        return static_cast<char>(std::tolower(character));
    });
    return text;
}

std::string modeName(const std::string &mode) {
    return names::pictureMode(mode)["display"].string();
}

std::string rangeName(const std::string &range) {
    return names::dynamicRange(range)["display"].string();
}

// LG answers a number as text in a mode never adjusted ("85"), and as a number after.
bool sameSetting(const Json &left, const Json &right) {
    if (left.isArray() || right.isArray()) {
        if (!left.isArray() || !right.isArray() || left.size() != right.size())
            return false;
        for (size_t index = 0; index < left.size(); ++index)
            if (!sameSetting(left[index], right[index]))
                return false;
        return true;
    }
    const std::string a = left.isString() ? left.string() : left.dump();
    const std::string b = right.isString() ? right.string() : right.dump();
    if (a == b)
        return true;
    char *endA = nullptr;
    char *endB = nullptr;
    const double numberA = std::strtod(a.c_str(), &endA);
    const double numberB = std::strtod(b.c_str(), &endB);
    return !a.empty() && !b.empty() && !*endA && !*endB && numberA == numberB;
}

bool usable(const Json &profile) {
    return profile["mode"].isString() && !profile["mode"].string().empty() &&
           profile["range"].isString() && !profile["range"].string().empty() &&
           profile["settings"].isObject() && !profile["settings"].keys().empty();
}

// The name as it is kept, or why it is not one.
std::string nameProblem(const Json &given, std::string &name) {
    name = given.isString() ? service::normalizeSavedPageTitle(given.string()) : std::string();
    const bool unprintable = std::any_of(name.begin(), name.end(), [](unsigned char character) {
        return character < 0x20 || character == 0x7f;
    });
    if (name.empty() || unprintable)
        return say::msg("srv.savedPic.noName", "Give the profile a name first.");
    if (service::savedPageTitleLength(name) > kMaximumNameLength) {
        Json variables = Json::object();
        variables.set("n", Json::integer(static_cast<long long>(kMaximumNameLength)));
        return say::msg("srv.savedPic.longName", "A profile’s name can have {n} characters at most.",
                        variables);
    }
    return std::string();
}
} // namespace

struct PictureProfiles::Picture {
    std::string mode;
    std::string range;
    std::string input;
    Json settings;

    bool matches(const Json &profile) const {
        if (profile["mode"].string() != mode || profile["range"].string() != range)
            return false;
        size_t compared = 0;
        for (const std::string &key : profile["settings"].keys()) {
            if (!settings.has(key) || !settings[key].valid())
                continue;
            if (!sameSetting(profile["settings"][key], settings[key]))
                return false;
            ++compared;
        }
        return compared > 0;
    }
};

struct PictureProfiles::Kept {
    std::vector<Json> profiles;
    // {called, input, back, picture}: the profile that replaced it, the input it was on, the
    // mode to go back to, and the settings of the mode that was written over.
    Json undo;

    std::vector<Json>::iterator byId(const std::string &id) {
        return std::find_if(profiles.begin(), profiles.end(),
                            [&id](const Json &profile) { return profile["id"].string() == id; });
    }
    std::vector<Json>::iterator byName(const std::string &name) {
        return std::find_if(profiles.begin(), profiles.end(), [&name](const Json &profile) {
            return lowercase(profile["called"].string()) == lowercase(name);
        });
    }
};

PictureProfiles::PictureProfiles(const std::string &path, PictureProfilesDeps deps)
    : file_(path, kMaximumFileBytes), deps_(std::move(deps)) {}

PictureProfiles::Kept PictureProfiles::read() const {
    const Json stored = file_.load().value;
    Kept kept;
    if (stored["profiles"].isArray())
        for (const Json &profile : stored["profiles"].items())
            if (usable(profile) && profile["id"].string().size() > 1 && profile["called"].isString() &&
                kept.profiles.size() < kMaximumProfiles)
                kept.profiles.push_back(profile);
    if (usable(stored["undo"]["picture"]))
        kept.undo = stored["undo"];
    return kept;
}

bool PictureProfiles::write(const Kept &kept) const {
    Json profiles = Json::array();
    for (const Json &profile : kept.profiles)
        profiles.add(profile);
    Json stored = Json::object();
    stored.set("profiles", profiles);
    stored.set("undo", kept.undo);
    return file_.save(stored);
}

bool PictureProfiles::onScreen(Picture &picture) const {
    Json request = Json::object();
    request.set("category", Json::text("picture"));
    Json reply;
    if (!deps_.settings("getSystemSettings", request, reply) ||
        !reply["returnValue"].boolean(true) || !reply["settings"].isObject())
        return false;
    const Json dimension = reply["dimension"];
    picture.settings = reply["settings"];
    picture.mode = dimension["pictureMode"].isString() ? dimension["pictureMode"].string()
                                                      : picture.settings["pictureMode"].string();
    picture.range = dimension["dynamicRange"].string();
    picture.input = dimension["input"].string();
    // Without all three there is no telling whose settings these are.
    return !picture.mode.empty() && !picture.range.empty() && !picture.input.empty();
}

Json PictureProfiles::capture(const Picture &picture) const {
    Json keys = Json::array();
    for (const service::LgPictureModeSetting &setting : service::lgPictureModeSettings())
        if (picture.settings[setting.key].valid())
            keys.add(Json::text(setting.key));
    Json request = Json::object();
    request.set("category", Json::text("picture"));
    request.set("keys", keys);
    Json reply;
    if (!keys.size() || !deps_.settings("getSystemSettingDesc", request, reply) ||
        !reply["results"].isArray())
        return Json();
    Json settings = Json::object();
    for (const Json &row : reply["results"].items()) {
        const std::string key = row["key"].string();
        const bool asked = [&]() {
            for (const Json &wanted : keys.items())
                if (wanted.string() == key)
                    return true;
            return false;
        }();
        if (asked && row["ui"]["visible"].boolean(true) && row["ui"]["active"].boolean(true))
            settings.set(key, picture.settings[key]);
    }
    if (settings.keys().empty())
        return Json();
    Json captured = Json::object();
    captured.set("mode", Json::text(picture.mode));
    captured.set("range", Json::text(picture.range));
    captured.set("settings", settings);
    return captured;
}

std::string PictureProfiles::changeMode(Picture &picture, const std::string &mode) const {
    if (picture.mode == mode)
        return std::string();
    Json variables = Json::object();
    variables.set("mode", Json::text(modeName(mode)));
    const std::string notOffered = say::msg(
        "srv.savedPic.modeOff", "The TV does not offer {mode} for what is on screen.", variables);

    Json keys = Json::array();
    keys.add(Json::text("pictureMode"));
    Json request = Json::object();
    request.set("category", Json::text("picture"));
    request.set("keys", keys);
    Json reply;
    if (!deps_.settings("getSystemSettingDesc", request, reply))
        return unreadable();
    bool offered = false;
    for (const Json &row : reply["results"].items())
        if (row["key"].string() == "pictureMode")
            for (const Json &value : row["values"]["arrayExt"].items())
                offered = offered || (value["value"].string() == mode &&
                                      value["visible"].boolean(true) &&
                                      value["active"].boolean(true));
    if (!offered)
        return notOffered;

    Json settings = Json::object();
    settings.set("pictureMode", Json::text(mode));
    Json change = Json::object();
    change.set("category", Json::text("picture"));
    change.set("settings", settings);
    if (!deps_.settings("setSystemSettings", change, reply) || !reply["returnValue"].boolean())
        return notOffered;
    for (int poll = 0; poll < kModePolls; ++poll) {
        Picture after;
        if (!onScreen(after))
            return unreadable();
        // The input switched meanwhile: its settings are not the ones to change.
        if (after.input != picture.input || after.range != picture.range)
            return unreadable();
        if (after.mode == mode) {
            picture = after;
            return std::string();
        }
        deps_.pause(kModePollMilliseconds);
    }
    return notOffered;
}

std::string PictureProfiles::refusalFor(const Json &profile, const Picture &picture) const {
    if (picture.input == "gallery")
        return say::msg("srv.lgs.galleryLocked", "The picture is locked while Gallery is on screen.");
    if (profile["range"].string() == picture.range)
        return std::string();
    Json variables = Json::object();
    variables.set("saved", Json::text(rangeName(profile["range"].string())));
    variables.set("now", Json::text(rangeName(picture.range)));
    return say::msg("srv.savedPic.range", "This profile is for {saved}, and {now} is on screen.",
                    variables);
}

std::string PictureProfiles::writeDifferences(const Json &profile, const Picture &picture) const {
    const Json wanted = profile["settings"];
    Json changes = Json::object();
    bool adjusted = false;
    std::vector<service::LgPictureModeSetting> carried;
    for (const service::LgPictureModeSetting &setting : service::lgPictureModeSettings()) {
        if (!wanted.has(setting.key) || !picture.settings[setting.key].valid())
            continue;
        carried.push_back(setting);
        if (sameSetting(wanted[setting.key], picture.settings[setting.key]))
            continue;
        changes.set(setting.key, wanted[setting.key]);
        adjusted = adjusted || setting.marksAdjusted;
        // LG's app writes this beside the energy saving step.
        if (std::string(setting.key) == "energySaving")
            changes.set("energySavingModified", Json::text("true"));
    }
    if (changes.keys().empty())
        return std::string();
    const Json marked = picture.settings["pictureSettingModified"];
    if (adjusted && marked.isObject() && !marked[picture.mode].boolean()) {
        Json modes = Json::object();
        for (const std::string &mode : marked.keys())
            modes.set(mode, marked[mode]);
        modes.set(picture.mode, Json::flag(true));
        changes.set("pictureSettingModified", modes);
    }

    // A B8 refuses a whole write for one value it does not take, and names it in errorKey: the
    // others are asked for again without it. Each turn drops at least one key.
    while (!changes.keys().empty()) {
        Json request = Json::object();
        request.set("category", Json::text("picture"));
        request.set("settings", changes);
        Json reply;
        if (!deps_.settings("setSystemSettings", request, reply) || reply["returnValue"].boolean())
            break;
        Json rest = Json::object();
        for (const std::string &key : changes.keys()) {
            bool refused = false;
            for (const Json &bad : reply["errorKey"].items())
                refused = refused || bad.string() == key;
            if (!refused)
                rest.set(key, changes[key]);
        }
        if (rest.keys().size() == changes.keys().size())
            break;
        changes = rest;
    }

    Picture after;
    if (!onScreen(after))
        return unreadable();
    std::vector<std::string> missed;
    for (const service::LgPictureModeSetting &setting : carried) {
        if (sameSetting(wanted[setting.key], after.settings[setting.key]))
            continue;
        const std::string title = say::msg(setting.titleKey, setting.title);
        if (std::find(missed.begin(), missed.end(), title) == missed.end())
            missed.push_back(title);
    }
    if (missed.empty())
        return std::string();
    Json variables = Json::object();
    variables.set("list", Json::text(say::list(missed)));
    return say::msg("srv.savedPic.missed",
                    "The TV did not accept these settings: {list}. The rest were changed.", variables);
}

Json PictureProfiles::list() const {
    const Kept kept = read();
    Json result = Json::object();
    Json profiles = Json::array();
    Json undo;
    Picture now;
    const bool readable = (!kept.profiles.empty() || kept.undo.isObject()) && onScreen(now);
    for (const Json &profile : kept.profiles) {
        Json row = Json::object();
        row.set("id", profile["id"]);
        // called, not name: say.cpp translates a name that reads as one of the server's own words.
        row.set("called", profile["called"]);
        row.set("detail", Json::text(modeName(profile["mode"].string())));
        row.set("range", Json::text(rangeName(profile["range"].string())));
        row.set("on", Json::flag(readable && now.matches(profile)));
        row.set("fits", Json::flag(readable && now.input != "gallery" &&
                                   now.range == profile["range"].string()));
        profiles.add(row);
    }
    if (readable && kept.undo["input"].string() == now.input &&
        kept.undo["picture"]["range"].string() == now.range) {
        undo = Json::object();
        undo.set("called", kept.undo["called"]);
        undo.set("detail", Json::text(modeName(kept.undo["back"].string())));
    }
    result.set("profiles", profiles);
    result.set("undo", undo);
    return result;
}

Json PictureProfiles::names() const {
    Json result = Json::array();
    for (const Json &profile : read().profiles) {
        Json row = Json::object();
        row.set("id", profile["id"]);
        row.set("called", profile["called"]);
        result.add(row);
    }
    return result;
}

Json PictureProfiles::current() const {
    const Kept kept = read();
    Picture now;
    if (kept.profiles.empty() || !onScreen(now))
        return Json();
    for (const Json &profile : kept.profiles)
        if (now.matches(profile))
            return profile["id"];
    return Json();
}

Json PictureProfiles::save(const Json &givenName) {
    std::string name;
    const std::string problem = nameProblem(givenName, name);
    if (!problem.empty())
        return answer(problem);
    Kept kept = read();
    const auto same = kept.byName(name);
    if (same == kept.profiles.end() && kept.profiles.size() >= kMaximumProfiles) {
        Json variables = Json::object();
        variables.set("n", Json::integer(static_cast<long long>(kMaximumProfiles)));
        return answer(say::msg("srv.savedPic.full",
                               "There is room for {n} profiles. Delete one first.", variables));
    }
    Picture now;
    if (!onScreen(now))
        return answer(unreadable());
    if (now.input == "gallery")
        return answer(refusalFor(Json(), now));
    Json profile = capture(now);
    if (!profile.valid())
        return answer(unreadable());

    std::string id;
    if (same != kept.profiles.end()) {
        id = (*same)["id"].string();
    } else {
        int next = 1;
        for (const Json &other : kept.profiles)
            next = std::max(next, std::atoi(other["id"].string().substr(1).c_str()) + 1);
        id = "p" + std::to_string(next);
    }
    profile.set("id", Json::text(id));
    profile.set("called", Json::text(name));
    if (same != kept.profiles.end())
        *same = profile;
    else
        kept.profiles.push_back(profile);
    if (!write(kept))
        return answer(notKept());
    Json result = answer(std::string());
    result.set("id", Json::text(id));
    return result;
}

Json PictureProfiles::use(const std::string &idOrName) {
    Kept kept = read();
    auto found = kept.byId(idOrName);
    if (found == kept.profiles.end())
        found = kept.byName(idOrName);
    if (found == kept.profiles.end())
        return answer(gone());
    const Json profile = *found;

    Picture before;
    if (!onScreen(before))
        return answer(unreadable());
    const std::string refusal = refusalFor(profile, before);
    if (!refusal.empty())
        return answer(refusal);
    Picture picture = before;
    const std::string modeError = changeMode(picture, profile["mode"].string());
    if (!modeError.empty())
        return answer(modeError);

    // Going from one profile to another loses nothing, and leaves the undo of a picture that
    // was never saved as it is.
    const auto saved = [&kept](const Picture &shown) {
        return std::any_of(kept.profiles.begin(), kept.profiles.end(),
                           [&shown](const Json &other) { return shown.matches(other); });
    };
    if (!saved(before) || !saved(picture)) {
        const Json replaced = capture(picture);
        Json undo = Json::object();
        undo.set("called", profile["called"]);
        undo.set("input", Json::text(picture.input));
        undo.set("back", Json::text(before.mode));
        undo.set("picture", replaced);
        kept.undo = undo;
        // Nothing is written over that could not be put back.
        if (!replaced.valid() || !write(kept)) {
            (void)changeMode(picture, before.mode);
            return answer(replaced.valid() ? notKept() : unreadable());
        }
    }
    return answer(writeDifferences(profile, picture));
}

Json PictureProfiles::rename(const std::string &id, const Json &givenName) {
    std::string name;
    const std::string problem = nameProblem(givenName, name);
    if (!problem.empty())
        return answer(problem);
    Kept kept = read();
    const auto found = kept.byId(id);
    if (found == kept.profiles.end())
        return answer(gone());
    const auto same = kept.byName(name);
    if (same != kept.profiles.end() && same != found)
        return answer(say::msg("srv.savedPic.taken", "Another profile has that name."));
    found->set("called", Json::text(name));
    return answer(write(kept) ? std::string() : notKept());
}

Json PictureProfiles::remove(const std::string &id) {
    Kept kept = read();
    const auto found = kept.byId(id);
    if (found == kept.profiles.end())
        return answer(gone());
    kept.profiles.erase(found);
    return answer(write(kept) ? std::string() : notKept());
}

Json PictureProfiles::undo() {
    Kept kept = read();
    if (!kept.undo.isObject())
        return answer(say::msg("srv.savedPic.noUndo", "There is no change to undo."));
    Picture picture;
    if (!onScreen(picture))
        return answer(unreadable());
    if (picture.input != kept.undo["input"].string())
        return answer(say::msg("srv.savedPic.undoInput",
                               "Switch back to the input you changed first."));
    const Json replaced = kept.undo["picture"];
    std::string error = refusalFor(replaced, picture);
    if (error.empty())
        error = changeMode(picture, replaced["mode"].string());
    if (error.empty())
        error = writeDifferences(replaced, picture);
    if (error.empty())
        error = changeMode(picture, kept.undo["back"].string());
    if (!error.empty())
        return answer(error);
    kept.undo = Json();
    return answer(write(kept) ? std::string() : notKept());
}

} // namespace daemon
} // namespace nativetv
