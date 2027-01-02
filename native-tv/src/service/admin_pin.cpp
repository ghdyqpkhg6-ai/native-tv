#include "service/admin_pin.hpp"
#include "core/json.hpp"
#include "service/secret_hash.hpp"
#include <algorithm>
#include <cerrno>
#include <chrono>
#include <fstream>
#include <iterator>
#include <sstream>
#include <unistd.h>
#include <vector>

namespace nativetv {
namespace service {
namespace {
// 20,000 rounds is about 0.1 s on the TV's CPU: slow enough to matter to anyone who
// reads the file off the TV, quick enough that a PIN check is not noticed.
const unsigned kIterations = 20000;
const int64_t kSessionSeconds = 600;
const size_t kMaxSessions = 16;
const unsigned kMissesBeforeLock = 5;
const int64_t kFirstLockSeconds = 30;
const int64_t kLongestLockSeconds = 3600;

int64_t monotonicSeconds() {
    return std::chrono::duration_cast<std::chrono::seconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}
} // namespace

const char *const kDefaultAdminPin = "0000";

bool validAdminPin(const std::string &pin) {
    if (pin.size() != 4)
        return false;
    for (size_t index = 0; index < pin.size(); ++index)
        if (pin[index] < '0' || pin[index] > '9')
            return false;
    return true;
}

AdminPin::AdminPin(std::string file, Clock now)
    : file_(std::move(file)), now_(now ? now : Clock(monotonicSeconds)) {}

bool AdminPin::load() const {
    if (loaded_)
        return !hash_.empty();
    loaded_ = true;
    std::ifstream input(file_.c_str(), std::ios::binary);
    if (!input)
        return false;
    const std::string text((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
    const Json document = Json::parse(text);
    std::vector<uint8_t> check;
    if (!document.isObject() || !fromHex(document["salt"].string(), check) || check.empty() ||
        document["hash"].string().size() != 64 || document["iterations"].number() < 1)
        return false;
    salt_ = document["salt"].string();
    hash_ = document["hash"].string();
    iterations_ = static_cast<unsigned>(document["iterations"].number());
    default_ = document["default"].boolean();
    return true;
}

bool AdminPin::configured() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return load();
}

bool AdminPin::usesDefault() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return load() && default_;
}

int AdminPin::lockedFor() const {
    std::lock_guard<std::mutex> lock(mutex_);
    const int64_t left = lockedUntil_ - now_();
    return left > 0 ? static_cast<int>(left) : 0;
}

AdminPin::Result AdminPin::unlock(const std::string &pin, std::string &session, int &retryAfter) {
    std::lock_guard<std::mutex> lock(mutex_);
    retryAfter = 0;
    if (!load())
        return Result::NotSet;
    const int64_t now = now_();
    if (now < lockedUntil_) {
        retryAfter = static_cast<int>(lockedUntil_ - now);
        return Result::Locked;
    }
    std::vector<uint8_t> salt;
    bool right = false;
    if (validAdminPin(pin) && fromHex(salt_, salt))
        right = sameSecret(stretchSecret(pin, salt, iterations_), hash_);
    if (!right) {
        ++misses_;
        if (misses_ >= kMissesBeforeLock) {
            const unsigned doublings = std::min(misses_ - kMissesBeforeLock, 7u);
            lockedUntil_ = now + std::min(kFirstLockSeconds << doublings, kLongestLockSeconds);
            retryAfter = static_cast<int>(lockedUntil_ - now);
        }
        return Result::Wrong;
    }
    uint8_t token[16];
    if (!randomBytes(token, sizeof(token)))
        return Result::Wrong; // no way to make an unguessable session, so none is made
    misses_ = 0;
    lockedUntil_ = 0;
    for (std::map<std::string, int64_t>::iterator it = sessions_.begin(); it != sessions_.end();)
        it = it->second <= now ? sessions_.erase(it) : std::next(it);
    while (sessions_.size() >= kMaxSessions)
        sessions_.erase(std::min_element(sessions_.begin(), sessions_.end(),
                                         [](const std::pair<const std::string, int64_t> &a,
                                            const std::pair<const std::string, int64_t> &b) {
                                             return a.second < b.second;
                                         }));
    session = toHex(token, sizeof(token));
    sessions_[session] = now + kSessionSeconds;
    return Result::Ok;
}

bool AdminPin::sessionValid(const std::string &session) {
    if (session.empty())
        return false;
    std::lock_guard<std::mutex> lock(mutex_);
    const std::map<std::string, int64_t>::iterator found = sessions_.find(session);
    if (found == sessions_.end())
        return false;
    const int64_t now = now_();
    if (found->second <= now) {
        sessions_.erase(found);
        return false;
    }
    found->second = now + kSessionSeconds;
    return true;
}

void AdminPin::lock(const std::string &session) {
    std::lock_guard<std::mutex> lock(mutex_);
    sessions_.erase(session);
}

bool AdminPin::set(const std::string &pin) {
    if (!validAdminPin(pin))
        return false;
    uint8_t salt[16];
    if (!randomBytes(salt, sizeof(salt)))
        return false;
    const std::string hash =
        stretchSecret(pin, std::vector<uint8_t>(salt, salt + sizeof(salt)), kIterations);
    Json document = Json::object();
    document.set("salt", Json::text(toHex(salt, sizeof(salt))));
    document.set("hash", Json::text(hash));
    document.set("iterations", Json::numeric(kIterations));
    document.set("default", Json::flag(pin == kDefaultAdminPin));
    std::lock_guard<std::mutex> lock(mutex_);
    if (!writeOwnerOnly(file_, document.dump()))
        return false;
    loaded_ = true;
    salt_ = document["salt"].string();
    hash_ = document["hash"].string();
    iterations_ = kIterations;
    default_ = pin == kDefaultAdminPin;
    sessions_.clear();
    misses_ = 0;
    lockedUntil_ = 0;
    return true;
}

bool AdminPin::clear() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (unlink(file_.c_str()) != 0 && errno != ENOENT)
        return false;
    loaded_ = true;
    hash_.clear();
    salt_.clear();
    default_ = false;
    sessions_.clear();
    misses_ = 0;
    lockedUntil_ = 0;
    return true;
}

} // namespace service
} // namespace nativetv
