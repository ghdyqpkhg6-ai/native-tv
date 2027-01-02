#pragma once

#include "core/json.hpp"
#include <string>

namespace nativetv {
namespace service {

// Project the Home launch-point, input-device and layout sources into the
// catalogue consumed by the native Home client.
Json homeCatalogueApps(const Json &launchPointsReply,
                       const Json &sidebarInfoReplies);
Json homeCatalogueDevices(const Json &deviceReply);
// The TV's tuner as one more input after the HDMI ports, while `channels` lists any: the
// card opens com.webos.app.livetv (names::inputAppId("livetv")), as a port opens its HDMI
// app. `devices` comes back unchanged otherwise, and while it is not a list.
Json homeDevicesWithLiveTv(const Json &devices, const Json &channels);
Json homeCatalogue(const Json &document, const Json &apps, const Json &devices,
                   const Json &channels, bool channelsRequested,
                   const Json &historyTotals, bool historyEnabled);

} // namespace service
} // namespace nativetv
