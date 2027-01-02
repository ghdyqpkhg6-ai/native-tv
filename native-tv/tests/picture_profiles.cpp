// Picture profiles (daemon/picture_profiles) against a TV kept in memory, after Glasshouse's
// test-saved-pictures.js.
#include "daemon/picture_profiles.hpp"
#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <map>
#include <string>
#include <unistd.h>
#include <vector>

using nativetv::Json;
using namespace nativetv::daemon;

namespace {
int failures = 0;
void check(bool condition, const std::string &message) {
    if (condition) return;
    std::cerr << "FAIL: " << message << '\n';
    ++failures;
}

// Keeps a mode for each input and dynamic range, and each mode's settings for each input.
struct Tv {
    std::string input = "hdmi1", range = "sdr";
    std::map<std::string, std::string> modes = {{"hdmi1/sdr", "expert1"}, {"hdmi1/hdr", "hdrCinema"},
                                                {"hdmi2/sdr", "cinema"}, {"gallery/sdr", "cinema"}};
    std::map<std::string, Json> sets;
    std::vector<std::string> refuse;
    std::vector<Json> writes;
    bool silent = false, noDescriptions = false, stuckMode = false;

    std::string &mode() { return modes[input + "/" + range]; }
    Json &settings() {
        Json &found = sets[input + "/" + mode()];
        if (!found.valid())
            found = Json::parse(
                "{\"backlight\":\"80\",\"contrast\":\"85\",\"gamma\":\"medium\",\"sharpness\":10,"
                "\"energySaving\":\"off\",\"blackLevel\":{\"ntsc\":\"auto\"},"
                "\"whiteBalanceRed\":[0,0,0],\"whiteBalanceIre\":[5,50,100],"
                "\"pictureSettingModified\":{\"expert1\":false,\"cinema\":false}}");
        return found;
    }
    bool call(const std::string &method, const Json &payload, Json &reply) {
        if (silent) return false;
        reply = Json::object();
        reply.set("returnValue", Json::flag(true));
        if (method == "getSystemSettings") {
            Json now = Json::parse(settings().dump());
            now.set("pictureMode", Json::text(mode()));
            Json dimension = Json::object();
            dimension.set("input", Json::text(input));
            dimension.set("pictureMode", Json::text(mode()));
            if (!range.empty()) dimension.set("dynamicRange", Json::text(range));
            reply.set("settings", now);
            reply.set("dimension", dimension);
        } else if (method == "getSystemSettingDesc") {
            if (noDescriptions) return false;
            Json results = Json::array();
            for (const Json &key : payload["keys"].items()) {
                Json row = Json::parse("{\"ui\":{\"visible\":true}}");
                row.set("key", key);
                row["ui"].set("active", Json::flag(key.string() != "gamma")); // greyed out here
                if (key.string() == "pictureMode")
                    row.set("values", Json::parse(
                        "{\"arrayExt\":[{\"value\":\"expert1\"},{\"value\":\"cinema\"},"
                        "{\"value\":\"game\",\"active\":false}]}"));
                results.add(row);
            }
            reply.set("results", results);
        } else {
            const Json wanted = Json::parse(payload["settings"].dump());
            writes.push_back(wanted);
            Json bad = Json::array();
            for (const std::string &key : wanted.keys())
                if (std::find(refuse.begin(), refuse.end(), key) != refuse.end())
                    bad.add(Json::text(key));
            if (bad.size()) {
                reply.set("returnValue", Json::flag(false));
                reply.set("errorKey", bad);
            } else if (wanted.has("pictureMode")) {
                if (!stuckMode) mode() = wanted["pictureMode"].string();
            } else {
                for (const std::string &key : wanted.keys()) settings().set(key, wanted[key]);
            }
        }
        return true;
    }
};

std::string inside(const std::string &dir, const char *name) { return dir + "/" + name; }
} // namespace

int main() {
    char pattern[] = "/tmp/nativetv-picprofiles-XXXXXX";
    const std::string dir = mkdtemp(pattern);
    const std::string path = inside(dir, "picture-profiles.json");
    Tv tv;
    PictureProfilesDeps deps;
    deps.settings = [&tv](const std::string &method, const Json &payload, Json &reply) {
        return tv.call(method, payload, reply);
    };
    deps.pause = [](int) {};
    PictureProfiles profiles(path, deps);
    const auto ok = [](const Json &answer) { return answer["ok"].boolean(); };
    const auto name = [](const std::string &text) { return Json::text(text); };
    const auto stored = [&path]() {
        std::ifstream file(path);
        return Json::parse(std::string((std::istreambuf_iterator<char>(file)),
                                       std::istreambuf_iterator<char>()));
    };
    const auto first = [&profiles]() { return profiles.list()["profiles"][static_cast<size_t>(0)]; };

    // Saved: the settings LG's menu offers in this mode, and none of the source's.
    check(!ok(profiles.save(name("   "))) && !ok(profiles.save(Json())) &&
              !ok(profiles.save(name("a\x01" "b"))),
          "a name is needed");
    check(!ok(profiles.save(name(std::string(41, 'n')))), "a name of 41 characters is refused");
    check(profiles.save(name("  Night   film "))["id"].string() == "p1", "saved");
    const Json kept = stored()["profiles"][static_cast<size_t>(0)];
    check(kept["called"].string() == "Night film" && kept["mode"].string() == "expert1" &&
              kept["range"].string() == "sdr", "the name, mode and range");
    std::vector<std::string> keys = kept["settings"].keys();
    std::sort(keys.begin(), keys.end());
    check(keys == std::vector<std::string>({"backlight", "contrast", "energySaving", "sharpness",
                                            "whiteBalanceRed"}), "only what the menu offers");
    check(tv.writes.empty(), "saving changes nothing on the TV");
    check(first()["on"].boolean() && first()["fits"].boolean(), "it is the one in use");

    // Used: one write of what differs, marking the mode as adjusted as LG does.
    tv.settings().set("backlight", Json::integer(30));
    tv.settings().set("contrast", Json::integer(85)); // the same, now a number
    tv.settings().set("whiteBalanceRed", Json::parse("[0,4,0]"));
    check(!first()["on"].boolean(), "no longer in use");
    check(ok(profiles.use("p1")), "used");
    check(tv.writes.size() == 1 && tv.writes[0].dump() ==
              "{\"backlight\":\"80\",\"whiteBalanceRed\":[0,0,0],"
              "\"pictureSettingModified\":{\"expert1\":true,\"cinema\":false}}",
          "one write of what differs");
    check(profiles.current().string() == "p1", "the profile in use is known by its id");
    tv.writes.clear();
    check(ok(profiles.use("night FILM")) && tv.writes.empty(), "by name, and nothing to write");

    // What it replaced comes back, once.
    check(profiles.list()["undo"]["called"].string() == "Night film", "an undo is offered");
    check(ok(profiles.undo()) && tv.settings()["backlight"].number() == 30, "undone");
    check(!profiles.list()["undo"].valid() && !ok(profiles.undo()), "once");

    // Between two profiles the undo stays that of the settings that were never saved.
    (void)profiles.save(name("Day"));
    tv.settings().set("backlight", Json::integer(55));
    (void)profiles.use("p1");
    (void)profiles.use("p2");
    (void)profiles.use("p1");
    check(ok(profiles.undo()) && tv.settings()["backlight"].number() == 55,
          "the unsaved settings, not the last profile");

    // Another mode, and back to it.
    tv.mode() = "cinema";
    tv.settings().set("contrast", Json::text("70"));
    check(ok(profiles.use("p1")) && tv.mode() == "expert1", "the mode changes with it");
    check(profiles.list()["undo"]["detail"].string() == "Cinema", "and is named in the undo");
    check(ok(profiles.undo()) && tv.mode() == "cinema" &&
              tv.sets["hdmi1/expert1"]["backlight"].number() == 55, "both modes are as they were");

    // Nothing is written where the settings cannot be read, undone, or are of another range.
    tv.writes.clear();
    tv.silent = true;
    check(!ok(profiles.use("p1")) && !ok(profiles.undo()) && !ok(profiles.save(name("x"))),
          "a TV that does not answer");
    check(!first()["on"].boolean() && !first()["fits"].boolean(), "is on no profile");
    tv.silent = false;
    tv.mode() = "expert1";
    tv.noDescriptions = true;
    check(!ok(profiles.use("p1")), "what cannot be kept for undo is not written over");
    tv.noDescriptions = false;
    tv.range = "hdr";
    check(profiles.use("p1")["error"].string() == "This profile is for SDR, and HDR is on screen.",
          "an SDR profile leaves HDR alone");
    check(!first()["fits"].boolean(), "and is listed so");
    tv.range = "";
    check(!ok(profiles.use("p1")) && !ok(profiles.save(name("x"))), "an unknown range is refused");
    tv.range = "sdr";
    tv.input = "gallery";
    check(!ok(profiles.use("p1")) && !ok(profiles.save(name("x"))), "Gallery is left alone");
    tv.input = "hdmi1";
    check(tv.writes.empty(), "none of these wrote anything");

    // A mode the TV does not take.
    tv.mode() = "cinema";
    tv.stuckMode = true;
    check(!ok(profiles.use("p1")) && tv.writes.size() == 1 && tv.writes[0].has("pictureMode"),
          "settings are not written into a mode the TV did not leave");
    tv.stuckMode = false;
    tv.mode() = "expert1";

    // A B8 refuses the whole write for one value it does not take.
    tv.settings().set("sharpness", Json::integer(40));
    tv.refuse = {"sharpness"};
    const Json partly = profiles.use("p1");
    check(tv.settings()["backlight"].string() == "80", "the others are written");
    check(partly["error"].string() ==
              "The TV did not accept these settings: Sharpness. The rest were changed.",
          "and the refused one is named: " + partly.dump());
    tv.refuse.clear();

    // The undo belongs to the input it was made on.
    tv.input = "hdmi2";
    check(!profiles.list()["undo"].valid() && !ok(profiles.undo()), "another input has no undo");
    tv.input = "hdmi1";

    // Names, deleting and the limit.
    check(!ok(profiles.rename("p2", name("night film"))), "a name is used once");
    check(ok(profiles.rename("p2", name("DAY"))) && ok(profiles.rename("p2", name("Morning"))),
          "renamed, by case alone too");
    check(!ok(profiles.rename("p9", name("x"))) && !ok(profiles.rename("p2", name(" "))), "refused");
    check(profiles.save(name("NIGHT FILM"))["id"].string() == "p1", "a saved name is replaced");
    check(ok(profiles.remove("p1")) && !ok(profiles.remove("p1")) && !ok(profiles.use("p1")), "gone");
    for (int index = 0; index < 19; ++index)
        check(ok(profiles.save(name("n" + std::to_string(index)))), "room for twenty");
    check(!ok(profiles.save(name("one more"))) && ok(profiles.save(name("Morning"))),
          "a full list still takes a name it has");
    check(profiles.names().size() == 20, "twenty names");

    // A file that is not what this writes is passed over.
    std::ofstream(path) << "{\"profiles\":[null,{\"id\":\"p1\"},7],\"undo\":{}}";
    check(!profiles.list()["profiles"].size() && !profiles.current().valid(), "a file of something else");

    for (const char *file : {"picture-profiles.json", "picture-profiles.json.last-good"})
        (void)unlink(inside(dir, file).c_str());
    (void)rmdir(dir.c_str());
    if (!failures) std::cout << "picture profiles: all passed\n";
    return failures ? 1 : 0;
}
