#include "platform/home_memory.hpp"
#include "core/sha256.hpp"
#include "service/home_wallpapers.hpp"
#include <cstdio>
#include <dirent.h>
#include <fstream>
#include <sstream>
#include <sys/stat.h>
#include <unistd.h>

namespace nativetv {
namespace {
constexpr size_t kPictureBytes = 256 * 1024, kCatalogueBytes = 1024 * 1024;
constexpr size_t kFiles = 96; // of apps that are long gone: then all are kept anew

std::string readFile(const std::string &path, size_t limit) {
    struct stat info = {};
    if (stat(path.c_str(), &info) != 0 || !S_ISREG(info.st_mode) || info.st_size < 1 ||
        static_cast<unsigned long long>(info.st_size) > limit)
        return "";
    std::ifstream file(path, std::ios::binary);
    std::ostringstream text;
    text << file.rdbuf();
    return file ? text.str() : "";
}
bool icon(const std::string &asset) {
    return asset.compare(0, 4, "app:") == 0;
}
// The wallpaper's name in "wallpaper:<name>@<revision>".
std::string wallpaper(const std::string &asset) {
    if (asset.compare(0, 10, "wallpaper:") != 0)
        return "";
    const size_t revision = asset.find('@');
    return asset.substr(10, revision == std::string::npos ? revision : revision - 10);
}
void clear(const std::string &folder) {
    DIR *entries = opendir(folder.c_str());
    if (!entries)
        return;
    size_t count = 0;
    while (readdir(entries))
        ++count;
    rewinddir(entries);
    while (const dirent *entry = count > kFiles ? readdir(entries) : nullptr)
        (void)unlink((folder + "/" + entry->d_name).c_str()); // "." and ".." refuse
    closedir(entries);
}
} // namespace

std::string homeMemoryFolder(const std::string &configPath) {
    const size_t slash = configPath.find_last_of('/');
    return slash == std::string::npos ? "client-home" : configPath.substr(0, slash) + "/client-home";
}
std::string homeMemoryDataRoot(const std::string &configPath) {
    const size_t slash = configPath.find_last_of('/');
    return slash == std::string::npos ? ".." : configPath.substr(0, slash) + "/..";
}

HomeMemory::HomeMemory(const std::string &folder, const std::string &dataRoot)
    : folder_(folder), dataRoot_(dataRoot) {
    if (!folder_.empty())
        clear(folder_);
}

std::string HomeMemory::path(const std::string &asset) const {
    crypto::Sha256 hash;
    hash.update(asset.data(), asset.size());
    std::string name;
    for (const uint8_t value : hash.finish()) {
        name.push_back("0123456789abcdef"[value >> 4]);
        name.push_back("0123456789abcdef"[value & 15]);
    }
    return folder_ + "/" + name.substr(0, 24);
}

Json HomeMemory::catalogue() const {
    const Json kept = folder_.empty() ? Json() : Json::parse(readFile(folder_ + "/catalogue.json", kCatalogueBytes));
    return kept.isObject() && kept["layout"].isObject() && kept["apps"].isArray() ? kept : Json();
}

bool HomeMemory::want(const std::string &asset, const Ask &ask) {
    if (answered_ || folder_.empty())
        return ask(asset);
    waiting_.insert(asset);
    return true;
}

void HomeMemory::give(const Give &to) {
    if (answered_)
        return;
    for (const std::string &asset : waiting_) {
        if (!kept_.insert(asset).second)
            continue;
        const std::string slot = wallpaper(asset);
        std::string bytes;
        if (icon(asset))
            bytes = readFile(path(asset), kPictureBytes);
        else if (!slot.empty())
            bytes = service::readHomeWallpaper(slot, dataRoot_).bytes;
        if (bytes.empty())
            continue;
        if (icon(asset))
            shown_[asset] = bytes;
        to(asset, std::move(bytes));
    }
}

void HomeMemory::answered(const Ask &ask) {
    if (answered_)
        return;
    answered_ = true;
    for (const std::string &asset : waiting_)
        (void)ask(asset);
    waiting_.clear();
    kept_.clear();
}

void HomeMemory::keepCatalogue(const Json &catalogue) {
    if (!folder_.empty() && catalogue["layout"].isObject())
        unwritten_[folder_ + "/catalogue.json"] = catalogue.dump();
}

bool HomeMemory::keepPicture(const std::string &asset, const std::string &bytes) {
    if (folder_.empty() || !icon(asset) || bytes.empty() || bytes.size() > kPictureBytes)
        return false;
    const auto shown = shown_.find(asset);
    const bool same = shown != shown_.end() && shown->second == bytes, other = shown != shown_.end() && !same;
    if (shown != shown_.end())
        shown_.erase(shown);
    if (!same)
        unwritten_[path(asset)] = bytes;
    return other;
}

void HomeMemory::writeOne() {
    if (unwritten_.empty())
        return;
    const auto next = unwritten_.begin();
    if (readFile(next->first, kCatalogueBytes) != next->second) {
        (void)mkdir(folder_.c_str(), 0700);
        // Whole or not at all: a file cut off by the plug is left under the other name.
        const std::string temporary = next->first + ".part";
        bool written = false;
        {
            std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
            file << next->second;
            file.close();
            written = !file.fail();
        }
        if (!written || std::rename(temporary.c_str(), next->first.c_str()) != 0)
            (void)unlink(temporary.c_str());
    }
    unwritten_.erase(next);
}
} // namespace nativetv
