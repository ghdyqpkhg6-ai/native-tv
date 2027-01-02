#pragma once

#include "core/json.hpp"
#include <cstdint>
#include <string>
#include <vector>

namespace nativetv {
namespace service {

struct ScreenTimeDue {
    bool due = false;
    std::string id;
    std::string action;
    std::string text;
};

struct ScreenTimeBedtime {
    bool configured = false;
    bool inside = false;
    // Inside a window that runs past midnight, after midnight: it began the day before.
    bool startedYesterday = false;
    int64_t untilStartSeconds = 0;
};

// The times the idle power-off offers, in minutes (0 is off): 15 and 30 minutes, then every hour up to eight.
const std::vector<int> &screenTimeIdleChoices();
// Fork: the times the live wallpaper screen saver offers, in minutes (0 is off).
const std::vector<int> &screenTimeSaverChoices();
// What it shows: "video", a live wallpaper; "gallery", the wallpaper gallery's pictures; "aurelle", only the
// photographs sent from Aurelle (service/home_gallery.hpp).
bool screenTimeSaverSource(const Json &value);
// How long a photograph stays, in seconds: 5 to 600. The choices are what the pages offer.
const std::vector<int> &screenTimeSaverSecondChoices();
bool screenTimeSaverSeconds(const Json &value);

// Whether a value is a clock time as the settings hold one: "HH:MM", or "" for none.
bool screenTimeValidClock(const Json &value);

// Validate and copy a partial screen-time settings document using the same
// accepted fields and error strings as the legacy API.
bool validateScreenTimePatch(const Json &patch, Json &value, std::string &error);
Json screenTimeSettings(const Json &configDocument, bool allowPower, bool hasHomeApp);

// Evaluate the policy rules from local milliseconds since epoch and today's
// recorded seconds by app/input. Enforcement and timers are owned by the
// daemon integration; these functions contain the shared policy decisions.
ScreenTimeBedtime screenTimeBedtime(const Json &settings, int64_t localNowMs);
ScreenTimeDue screenTimeTvDue(const Json &settings, int64_t localNowMs,
                              const Json &todaySeconds);
ScreenTimeDue screenTimeAppDue(const Json &settings, const std::string &key,
                               double todaySeconds);

} // namespace service
} // namespace nativetv
