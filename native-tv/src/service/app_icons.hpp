#pragma once

#include <string>

namespace nativetv {
namespace service {

struct AppIconFile {
    bool found = false;
    std::string bytes;
    std::string etag;
};

// A title as the icon pack keys it: lower-case letters and digits, "+" as "plus".
std::string titleKey(const std::string &title);

// The icon for an app: the themed one in assetsRoot/app-icons/app-icons.pack
// when it has the app's id or title (tools/gen_app_icons.py builds the pack),
// otherwise the app's own declared icon, read without allowing paths or
// symlinks to escape that app's installed directory. `style` names another set of
// themed icons, app-icons-<style>.pack ("white", "tinted", "ios"); an app that set does
// not have, or a style that does not exist, gets the default pack's.
AppIconFile readAppIcon(const std::string &appId, const std::string &systemRoot,
                        const std::string &assetsRoot, const std::string &style = "");

} // namespace service
} // namespace nativetv
