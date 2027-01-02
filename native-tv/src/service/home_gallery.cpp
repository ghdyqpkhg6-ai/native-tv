#include "service/home_gallery.hpp"
#include "core/sha256.hpp"
#include "service/home_wallpapers.hpp"
#include <algorithm>
#include <cerrno>
#include <cstring>
#include <ctime>
#include <dirent.h>
#include <fcntl.h>
#include <limits>
#include <mutex>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>

namespace nativetv {
namespace service {
namespace {
const char *const kParts[] = {"fill", "fit", "blur", "thumb"};
const char *const kFolder = "aurelle";
const char *const kIndex = "index.json";
const char *const kIndexCopy = "index-copy.json"; // read only when the index itself cannot be
constexpr size_t kIndexBytes = 128 * 1024;
constexpr unsigned long long kReserveBytes = 20ull * 1024 * 1024;
constexpr time_t kOrphanSeconds = 3600; // pictures nobody added for this long are an upload given up

std::mutex galleryMutex; // one index, several HTTP threads

std::string uploadsFolder(const std::string &dataRoot) {
    const std::string root = dataRoot.empty() ? "/var/lib/tvweb" : dataRoot;
    return root + (root[root.size() - 1] == '/' ? "" : "/") + "home-wallpaper-uploads";
}
std::string sentFolder(const std::string &dataRoot) { return uploadsFolder(dataRoot) + "/" + kFolder; }
std::string partFile(const std::string &id, const std::string &part) {
    return id + (part == "fill" ? "" : "-" + part) + ".jpg";
}
unsigned be16(const std::string &bytes, size_t at) {
    return static_cast<unsigned>(static_cast<unsigned char>(bytes[at])) << 8 |
           static_cast<unsigned char>(bytes[at + 1]);
}
std::string hexOf(const std::string &bytes, size_t digits) {
    crypto::Sha256 hash;
    hash.update(bytes.data(), bytes.size());
    std::string text;
    for (const uint8_t value : hash.finish()) {
        text.push_back("0123456789abcdef"[value >> 4]);
        text.push_back("0123456789abcdef"[value & 15]);
    }
    return text.substr(0, digits);
}
// At most `limit` bytes, without control characters and without half a character at the end.
std::string shortText(const std::string &text, size_t limit) {
    std::string result;
    for (const char c : text)
        if (static_cast<unsigned char>(c) >= 0x20 && c != 0x7f)
            result.push_back(c);
    if (result.size() > limit) {
        while (limit > 0 && (static_cast<unsigned char>(result[limit]) & 0xc0) == 0x80)
            --limit;
        result.resize(limit);
    }
    return result;
}
std::string readSmall(const std::string &path, size_t limit) {
    const int file = open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (file < 0)
        return "";
    std::string text;
    struct stat info = {};
    if (fstat(file, &info) == 0 && S_ISREG(info.st_mode) && info.st_size > 0 &&
        static_cast<unsigned long long>(info.st_size) <= limit) {
        char buffer[16384];
        for (;;) {
            const ssize_t count = read(file, buffer, sizeof(buffer));
            if (count < 0 && errno == EINTR)
                continue;
            if (count <= 0 || text.size() + static_cast<size_t>(count) > limit)
                break;
            text.append(buffer, static_cast<size_t>(count));
        }
    }
    close(file);
    return text;
}
long long fileBytes(const std::string &path) {
    struct stat info = {};
    return lstat(path.c_str(), &info) == 0 && S_ISREG(info.st_mode) ? static_cast<long long>(info.st_size) : -1;
}
unsigned long long freeBytesAt(const std::string &path) {
    struct statvfs space = {};
    if (statvfs(path.c_str(), &space) != 0)
        return 0;
    const unsigned long long unit = space.f_frsize ? space.f_frsize : space.f_bsize, blocks = space.f_bavail;
    return unit && blocks > std::numeric_limits<unsigned long long>::max() / unit
               ? std::numeric_limits<unsigned long long>::max() : blocks * unit;
}
int openSentFolder(const std::string &dataRoot, bool create) {
    if (create)
        for (const std::string &path : {uploadsFolder(dataRoot), sentFolder(dataRoot)})
            if (mkdir(path.c_str(), 0755) != 0 && errno != EEXIST)
                return -1;
    return open(sentFolder(dataRoot).c_str(), O_RDONLY | O_CLOEXEC | O_DIRECTORY | O_NOFOLLOW);
}
Json readIndex(const std::string &dataRoot, bool *fromCopy = nullptr) {
    for (const char *name : {kIndex, kIndexCopy}) {
        const Json index = Json::parse(readSmall(sentFolder(dataRoot) + "/" + name, kIndexBytes));
        if (fromCopy)
            *fromCopy = name == kIndexCopy;
        if (index["items"].isArray())
            return index;
    }
    return Json();
}
bool picturesHere(const std::string &dataRoot, const std::string &id) {
    return std::all_of(std::begin(kParts), std::end(kParts), [&](const char *part) {
        return fileBytes(sentFolder(dataRoot) + "/" + partFile(id, part)) > 0;
    });
}
std::vector<Json> readItems(const std::string &dataRoot) {
    std::vector<Json> items;
    bool fromCopy = false;
    const Json index = readIndex(dataRoot, &fromCopy);
    for (const Json &item : index["items"].items()) {
        const std::string orientation = item["orientation"].string();
        const double w = item["fitW"].number(), h = item["fitH"].number();
        if (sentPhotoId(item["id"].string()) && w >= 1 && w <= 1920 && h >= 1 && h <= 1080 &&
            (orientation == "landscape" || orientation == "portrait" || orientation == "square") &&
            // The copy may be one change older and still name a photograph that was taken off.
            (!fromCopy || picturesHere(dataRoot, item["id"].string())))
            items.push_back(item);
        if (items.size() > kGalleryLimit) // one more, while a photograph takes the place of another
            break;
    }
    return items;
}
bool sentPhotoIn(const std::vector<Json> &items, const std::string &id) {
    return std::any_of(items.begin(), items.end(), [&](const Json &item) { return item["id"].string() == id; });
}
bool writeItems(int folder, const std::vector<Json> &items, std::string &error) {
    Json list = Json::array();
    for (const Json &item : items)
        list.add(item);
    Json index = Json::object();
    index.set("revision", Json::text(hexOf(list.dump(false), 16)));
    index.set("items", list);
    const std::string text = index.dump(false);
    if (!writeWallpaperFile(folder, kIndex, text, &error))
        return false;
    std::string ignored; // the index is what counts
    (void)writeWallpaperFile(folder, kIndexCopy, text, &ignored);
    return true;
}
// Pictures of a photograph that was never added: an upload broken off.
void removeOrphans(int folder, const std::string &path, const std::vector<Json> &items) {
    DIR *entries = opendir(path.c_str());
    if (!entries)
        return;
    std::vector<std::string> stale;
    const time_t now = time(nullptr);
    while (const dirent *entry = readdir(entries)) {
        const std::string name = entry->d_name, id = name.substr(0, 9);
        struct stat info = {};
        if (!sentPhotoId(id) || fstatat(folder, name.c_str(), &info, AT_SYMLINK_NOFOLLOW) != 0 ||
            now - info.st_mtime < kOrphanSeconds)
            continue;
        if (!sentPhotoIn(items, id))
            stale.push_back(name);
    }
    closedir(entries);
    for (const std::string &name : stale)
        (void)unlinkat(folder, name.c_str(), 0);
}
GalleryResult fail(GalleryResult result, std::string &error, const std::string &message) {
    error = message;
    return result;
}
} // namespace

bool sentPhotoId(const std::string &id) {
    return id.size() == 9 && id[0] == 'a' && id.find_first_not_of("0123456789abcdef", 1) == std::string::npos;
}
bool galleryPhotoId(const std::string &id) {
    return sentPhotoId(id) || (id.size() >= 2 && id.size() <= 4 && id[0] == 'g' &&
                               id.find_first_not_of("0123456789", 1) == std::string::npos);
}
std::string galleryPhotoFile(const std::string &name) {
    const size_t dash = name.find('-');
    const std::string id = name.substr(0, dash), suffix = dash == std::string::npos ? "" : name.substr(dash);
    if (!galleryPhotoId(id) || !(suffix.empty() || suffix == "-fit" || suffix == "-blur" || suffix == "-thumb"))
        return "";
    return std::string(sentPhotoId(id) ? kFolder : "gallery") + "/" + name + ".jpg";
}

JpegInfo jpegInfo(const std::string &bytes) {
    JpegInfo info;
    if (!validHomeWallpaperJpeg(bytes)) // which has walked every segment and its length
        return info;
    info.valid = true;
    for (size_t at = 2; at + 4 <= bytes.size();) {
        while (at < bytes.size() && static_cast<unsigned char>(bytes[at]) == 0xff)
            ++at;
        if (at + 3 > bytes.size())
            break;
        const unsigned marker = static_cast<unsigned char>(bytes[at++]);
        if (marker == 0xda || marker == 0xd9)
            break;
        if (marker == 0xc0 || marker == 0xc2) {
            info.height = be16(bytes, at + 3);
            info.width = be16(bytes, at + 5);
        }
        info.metadata = info.metadata || marker == 0xe1 || marker == 0xed || marker == 0xfe;
        at += be16(bytes, at);
    }
    return info;
}

Json sentPhotos(const std::string &dataRoot) {
    std::lock_guard<std::mutex> lock(galleryMutex);
    Json list = Json::array();
    for (const Json &item : readItems(dataRoot))
        list.add(item);
    return list;
}

bool sentPhotoHere(const std::string &dataRoot, const std::string &id) {
    std::lock_guard<std::mutex> lock(galleryMutex);
    return sentPhotoIn(readItems(dataRoot), id);
}

std::string sentPhotosRevision(const std::string &dataRoot) {
    std::lock_guard<std::mutex> lock(galleryMutex);
    const Json index = readIndex(dataRoot);
    const std::string revision = index["revision"].string();
    return index["items"].size() > 0 && revision.size() == 16 &&
                   revision.find_first_not_of("0123456789abcdef") == std::string::npos ? revision : "";
}

GalleryCounts galleryCounts(const Json &gallery) {
    GalleryCounts counts;
    counts.all = gallery.size();
    for (const Json &item : gallery.items())
        counts.sent += sentPhotoId(item["id"].string());
    return counts;
}

std::string shownSaverSource(const std::string &chosen, const GalleryCounts &pictures, bool liveWallpapers) {
    if (chosen == "aurelle" && pictures.sent)
        return "aurelle";
    if ((chosen == "aurelle" || chosen == "gallery") && pictures.all)
        return "gallery";
    return liveWallpapers ? "video" : "clock";
}

Json galleryForApp(const std::string &dataRoot) {
    const Json status = homeWallpaperStatus(dataRoot);
    Json items = Json::array();
    for (const Json &item : status["gallery"].items()) {
        const std::string id = item["id"].string();
        Json entry = Json::object();
        entry.set("id", item["id"]);
        entry.set("name", item["name"]);
        entry.set("orientation", item["orientation"]);
        entry.set("source", Json::text(sentPhotoId(id) ? "aurelle" : ""));
        if (sentPhotoId(id)) {
            long long total = 0;
            for (const char *part : kParts)
                total += std::max(0LL, fileBytes(sentFolder(dataRoot) + "/" + partFile(id, part)));
            entry.set("bytes", Json::integer(total));
        }
        items.add(entry);
    }
    const std::string folder = uploadsFolder(dataRoot);
    const unsigned long long free = freeBytesAt(access(folder.c_str(), F_OK) == 0 ? folder
                                                : dataRoot.empty() ? "/var/lib/tvweb" : dataRoot);
    Json result = Json::object();
    result.set("ok", Json::flag(true));
    result.set("revision", status["galleryRevision"]);
    result.set("max", Json::integer(static_cast<long long>(kGalleryLimit)));
    // What may still be sent: the TV keeps a reserve for itself.
    result.set("freeBytes", Json::integer(static_cast<long long>(
        std::min<unsigned long long>(free > kReserveBytes ? free - kReserveBytes : 0, 1ull << 53))));
    result.set("items", items);
    return result;
}

GalleryResult saveSentPhotoPart(const std::string &dataRoot, const std::string &id, const std::string &part,
                                const std::string &bytes, std::string &error) {
    error.clear();
    if (!sentPhotoId(id))
        return fail(GalleryResult::badRequest, error, "id must be \"a\" and eight hex digits");
    if (std::find(std::begin(kParts), std::end(kParts), part) == std::end(kParts))
        return fail(GalleryResult::badRequest, error, "part must be fill, fit, blur or thumb");
    const JpegInfo info = jpegInfo(bytes);
    if (!info.valid)
        return fail(GalleryResult::badPicture, error, "not a JPEG of at most 1920 x 1080 and 5 MB");
    // A photograph taken at home says where home is. The app leaves that out; this makes sure of it.
    if (info.metadata)
        return fail(GalleryResult::metadata, error, "the picture still carries metadata (Exif, XMP, IPTC or a comment)");
    const bool rightSize = part == "fill"    ? info.width == 1920 && info.height == 1080
                           : part == "blur"  ? info.width <= 480 && info.height <= 270
                           : part == "thumb" ? info.width <= 352 && info.height <= 198 : true;
    if (!rightSize)
        return fail(GalleryResult::badPicture, error, "fill is 1920 x 1080, blur at most 480 x 270, thumb at most 352 x 198");
    if (part == "fill" && id.substr(1) != hexOf(bytes, 8))
        return fail(GalleryResult::badRequest, error, "id is not the SHA-256 of the fill picture");

    std::lock_guard<std::mutex> lock(galleryMutex);
    const int folder = openSentFolder(dataRoot, true);
    if (folder < 0)
        return fail(GalleryResult::ioError, error, std::strerror(errno));
    removeOrphans(folder, sentFolder(dataRoot), readItems(dataRoot));
    GalleryResult result = GalleryResult::ok;
    if (freeBytesAt(sentFolder(dataRoot)) < bytes.size() + kReserveBytes)
        result = fail(GalleryResult::noSpace, error, "the TV has no room left for it");
    else if (!writeWallpaperFile(folder, partFile(id, part), bytes, &error))
        result = GalleryResult::ioError;
    close(folder);
    return result;
}

GalleryResult addSentPhoto(const std::string &dataRoot, const Json &photo, std::string &error) {
    error.clear();
    const std::string id = photo["id"].string(), orientation = photo["orientation"].string(),
                      tone = photo["tone"].string();
    if (!sentPhotoId(id))
        return fail(GalleryResult::badRequest, error, "id must be \"a\" and eight hex digits");
    if (orientation != "landscape" && orientation != "portrait" && orientation != "square")
        return fail(GalleryResult::badRequest, error, "orientation must be landscape, portrait or square");
    if (!tone.empty() && tone != "day" && tone != "evening" && tone != "night")
        return fail(GalleryResult::badRequest, error, "tone must be day, evening or night");
    const std::string replaced = photo["replaces"].string();
    if (photo.has("replaces") && !sentPhotoId(replaced))
        return fail(GalleryResult::badRequest, error, "replaces must be the id of a photograph sent before");
    const GalleryCounts before = galleryCounts(homeWallpaperStatus(dataRoot)["gallery"]);

    std::lock_guard<std::mutex> lock(galleryMutex);
    const std::string path = sentFolder(dataRoot);
    for (const char *part : kParts)
        if (fileBytes(path + "/" + partFile(id, part)) <= 0)
            return fail(GalleryResult::incomplete, error, std::string("the ") + part + " picture is missing");
    // The size the client lays the whole picture out at, from the picture itself.
    const JpegInfo fit = jpegInfo(readSmall(path + "/" + partFile(id, "fit"), 5 * 1024 * 1024));
    if (!fit.valid)
        return fail(GalleryResult::badPicture, error, "the fit picture cannot be read");
    std::vector<Json> items = readItems(dataRoot);
    const auto same = std::find_if(items.begin(), items.end(), [&](const Json &item) { return item["id"].string() == id; });
    if (same != items.end())
        items.erase(same);
    else if (before.all - before.sent + items.size() >=
             kGalleryLimit + (sentPhotoIn(items, replaced) ? 1 : 0)) // counted here: two may be sending
        return fail(GalleryResult::full, error, "the gallery is full");
    Json item = Json::object();
    item.set("id", Json::text(id));
    item.set("name", Json::text(shortText(photo["name"].string(), 80)));
    item.set("orientation", Json::text(orientation));
    item.set("tone", Json::text(tone));
    item.set("fitW", Json::integer(fit.width));
    item.set("fitH", Json::integer(fit.height));
    items.insert(items.begin(), item);
    const int folder = openSentFolder(dataRoot, false);
    if (folder < 0)
        return fail(GalleryResult::ioError, error, std::strerror(errno));
    const bool written = writeItems(folder, items, error);
    close(folder);
    return written ? GalleryResult::ok : GalleryResult::ioError;
}

GalleryResult removeSentPhotos(const std::string &dataRoot, const std::vector<std::string> &ids, std::string &error) {
    error.clear();
    if (ids.empty() || ids.size() > kGalleryLimit || !std::all_of(ids.begin(), ids.end(), sentPhotoId))
        return fail(GalleryResult::badRequest, error, "only photographs sent from Aurelle can be removed here");
    std::lock_guard<std::mutex> lock(galleryMutex);
    const int folder = openSentFolder(dataRoot, false);
    if (folder < 0)
        return errno == ENOENT ? GalleryResult::ok : fail(GalleryResult::ioError, error, std::strerror(errno));
    std::vector<Json> items = readItems(dataRoot);
    const auto gone = [&](const Json &item) {
        return std::find(ids.begin(), ids.end(), item["id"].string()) != ids.end();
    };
    items.erase(std::remove_if(items.begin(), items.end(), gone), items.end());
    // The index first: a picture without an entry is an orphan, an entry without a picture a black screen.
    const bool written = writeItems(folder, items, error);
    if (written)
        for (const std::string &id : ids)
            for (const char *part : kParts)
                (void)unlinkat(folder, partFile(id, part).c_str(), 0);
    close(folder);
    return written ? GalleryResult::ok : GalleryResult::ioError;
}

} // namespace service
} // namespace nativetv
