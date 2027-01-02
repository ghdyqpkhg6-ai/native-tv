#include "service/dashboard_password.hpp"
#include "core/json.hpp"
#include "core/sha256.hpp"
#include "service/secret_hash.hpp"
#include <algorithm>
#include <cerrno>
#include <ctime>
#include <fcntl.h>
#include <unistd.h>
#include <utility>

namespace nativetv {
namespace service {
namespace {
const unsigned kMaximumIterations = 10000000; // a damaged count must not hold a worker for minutes
const size_t kMinimumCharacters = 8;
const size_t kMaximumCharacters = 200;
const size_t kMaximumBrowsers = 50;
const unsigned kTriesPerAddress = 5;
const unsigned kTriesInAll = 30;
const size_t kMaximumFileBytes = 65536;

size_t characterCount(const std::string &text) {
    return static_cast<size_t>(std::count_if(text.begin(), text.end(), [](char byte) {
        return (static_cast<unsigned char>(byte) & 0xc0) != 0x80;
    }));
}

bool isHash(const std::string &text) {
    std::vector<uint8_t> bytes;
    return text.size() == 64 && fromHex(text, bytes);
}

std::string keyHash(const std::string &key) {
    crypto::Sha256 hash;
    hash.update(key.data(), key.size());
    return crypto::hexDigest(hash.finish());
}

// False only when the file is there and could not be read; `found` says whether it is there.
bool readPasswordFile(const std::string &path, std::string &text, bool &found) {
    found = false;
    const int descriptor = open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (descriptor < 0)
        return errno == ENOENT;
    found = true;
    char buffer[4096];
    ssize_t count;
    while ((count = read(descriptor, buffer, sizeof(buffer))) != 0) {
        if (count < 0 && errno == EINTR)
            continue;
        if (count < 0 || text.size() > kMaximumFileBytes)
            break;
        text.append(buffer, static_cast<size_t>(count));
    }
    close(descriptor);
    return count == 0;
}
} // namespace

DashboardPassword::DashboardPassword(std::string file, Clock now, unsigned iterations)
    : file_(std::move(file)),
      now_(now ? now : Clock([] { return static_cast<int64_t>(std::time(nullptr)); })),
      iterations_(iterations) {
    std::string text;
    bool found = false;
    const bool readable = readPasswordFile(file_, text, found);
    if (readable && !found)
        return;
    const Json document = Json::parse(text);
    std::vector<uint8_t> salt;
    const double storedIterations = document["iterations"].number();
    if (!readable || !document.isObject() || !isHash(document["hash"].string()) ||
        !fromHex(document["salt"].string(), salt) || salt.empty() || !(storedIterations >= 1) ||
        storedIterations > kMaximumIterations) {
        damaged_ = true;
        return;
    }
    saved_.salt = document["salt"].string();
    saved_.hash = document["hash"].string();
    saved_.iterations = static_cast<unsigned>(storedIterations);
    if (document["browsers"].isArray())
        for (const Json &browser : document["browsers"].items())
            if (isHash(browser["key"].string()) && browser["until"].isNumber())
                saved_.browsers.push_back({browser["key"].string(),
                                           static_cast<int64_t>(browser["until"].number())});
}

bool DashboardPassword::on() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return damaged_ || !saved_.hash.empty();
}

std::vector<DashboardPassword::Browser> DashboardPassword::currentBrowsers() const {
    const int64_t now = now_();
    std::vector<Browser> current;
    for (const Browser &browser : saved_.browsers)
        if (browser.until > now)
            current.push_back(browser);
    return current;
}

bool DashboardPassword::save(const Saved &next) {
    Json browsers = Json::array();
    for (const Browser &browser : next.browsers) {
        Json entry = Json::object();
        entry.set("key", Json::text(browser.key));
        entry.set("until", Json::numeric(static_cast<double>(browser.until)));
        browsers.add(entry);
    }
    Json document = Json::object();
    document.set("salt", Json::text(next.salt));
    document.set("hash", Json::text(next.hash));
    document.set("iterations", Json::numeric(next.iterations));
    document.set("browsers", browsers);
    if (!writeOwnerOnly(file_, document.dump()))
        return false;
    saved_ = next;
    return true;
}

bool DashboardPassword::addBrowser(Saved next, std::string &key) {
    uint8_t bytes[32];
    if (!randomBytes(bytes, sizeof(bytes)))
        return false;
    const std::string made = toHex(bytes, sizeof(bytes));
    if (next.browsers.size() >= kMaximumBrowsers) // the oldest sign-ins are first
        next.browsers.erase(next.browsers.begin(),
                            next.browsers.end() - static_cast<std::ptrdiff_t>(kMaximumBrowsers - 1));
    next.browsers.push_back({keyHash(made), now_() + static_cast<int64_t>(kSignedInDays) * 86400});
    if (!save(next))
        return false;
    key = made;
    return true;
}

// Whether this is the password; `hash` is the one it was held against. A try is counted before it
// is hashed, so many sent at once count as many, and given back when it was right.
DashboardPassword::Result DashboardPassword::check(const std::string &password,
                                                   const std::string &from, std::string &hash) {
    Saved against;
    int64_t minute;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        minute = now_() / 60;
        if (minute != triesMinute_) {
            triesMinute_ = minute;
            triesAll_ = 0;
            tries_.clear();
        }
        if (triesAll_ >= kTriesInAll || tries_[from] >= kTriesPerAddress)
            return Result::Wait;
        ++triesAll_;
        ++tries_[from];
        against = saved_;
    }
    std::vector<uint8_t> salt;
    if (against.hash.empty() || characterCount(password) > kMaximumCharacters ||
        !fromHex(against.salt, salt))
        return Result::Wrong;
    bool right;
    {
        std::lock_guard<std::mutex> one(hashing_);
        right = sameSecret(stretchSecret(password, salt, against.iterations), against.hash);
    }
    if (!right)
        return Result::Wrong;
    std::lock_guard<std::mutex> lock(mutex_);
    if (minute == triesMinute_) {
        --triesAll_;
        --tries_[from];
    }
    hash = against.hash;
    return Result::Ok;
}

DashboardPassword::Result DashboardPassword::signIn(const std::string &password,
                                                    const std::string &from, std::string &key) {
    std::string hash;
    const Result result = check(password, from, hash);
    if (result != Result::Ok)
        return result;
    std::lock_guard<std::mutex> lock(mutex_);
    // Changed or removed while this was worked out: the old password lets nobody in.
    if (saved_.hash != hash)
        return Result::Wrong;
    Saved next = saved_;
    next.browsers = currentBrowsers();
    return addBrowser(next, key) ? Result::Ok : Result::SaveFailed;
}

DashboardPassword::Result DashboardPassword::set(const std::string &password,
                                                 const std::string &current,
                                                 const std::string &from, std::string &key) {
    const size_t characters = characterCount(password);
    if (characters < kMinimumCharacters || characters > kMaximumCharacters)
        return Result::BadLength;
    std::string before;
    if (on()) {
        const Result result = check(current, from, before);
        if (result != Result::Ok)
            return result;
    }
    uint8_t salt[16];
    if (!randomBytes(salt, sizeof(salt)))
        return Result::SaveFailed;
    Saved next;
    next.salt = toHex(salt, sizeof(salt));
    next.iterations = iterations_;
    {
        std::lock_guard<std::mutex> one(hashing_);
        next.hash = stretchSecret(password, std::vector<uint8_t>(salt, salt + sizeof(salt)), iterations_);
    }
    std::lock_guard<std::mutex> lock(mutex_);
    // Two set at once: the first stands, and the second did not know it.
    if (damaged_ || saved_.hash != before)
        return Result::Wrong;
    return addBrowser(next, key) ? Result::Ok : Result::SaveFailed;
}

DashboardPassword::Result DashboardPassword::remove(const std::string &current,
                                                    const std::string &from) {
    if (!on())
        return Result::Ok;
    std::string hash;
    const Result result = check(current, from, hash);
    if (result != Result::Ok)
        return result;
    std::lock_guard<std::mutex> lock(mutex_);
    if (saved_.hash != hash)
        return Result::Wrong;
    return clear() ? Result::Ok : Result::SaveFailed;
}

bool DashboardPassword::forget() {
    std::lock_guard<std::mutex> lock(mutex_);
    return clear();
}

bool DashboardPassword::clear() {
    if (unlink(file_.c_str()) != 0 && errno != ENOENT)
        return false;
    saved_ = Saved();
    damaged_ = false;
    return true;
}

bool DashboardPassword::signedIn(const std::string &key) const {
    if (key.empty())
        return false;
    const std::string wanted = keyHash(key);
    std::lock_guard<std::mutex> lock(mutex_);
    bool found = false;
    for (const Browser &browser : currentBrowsers())
        found = sameSecret(browser.key, wanted) || found;
    return found;
}

bool DashboardPassword::signOut(const std::string &key) {
    const std::string gone = keyHash(key);
    std::lock_guard<std::mutex> lock(mutex_);
    if (saved_.hash.empty())
        return true;
    Saved next = saved_;
    next.browsers.clear();
    for (const Browser &browser : currentBrowsers())
        if (!sameSecret(browser.key, gone))
            next.browsers.push_back(browser);
    return save(next);
}

bool DashboardPassword::signOutAll() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (saved_.hash.empty())
        return true;
    Saved next = saved_;
    next.browsers.clear();
    return save(next);
}

size_t DashboardPassword::browsers() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return currentBrowsers().size();
}

} // namespace service
} // namespace nativetv
