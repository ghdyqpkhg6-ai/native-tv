#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <vector>

namespace nativetv {
namespace service {

// The web dashboard's optional password, and the browsers signed in with it. The file holds a
// salted slow hash of the password and, of each browser's key, only its SHA-256.
class DashboardPassword {
  public:
    using Clock = std::function<int64_t()>; // seconds since 1970: a browser stays signed in over a restart

    enum class Result {
        Ok,
        Wrong,
        Wait,     // too many wrong tries this minute
        BadLength,
        SaveFailed
    };

    // Five times the admin PIN's rounds, so about half a second on the TV, and only when someone
    // signs in. The tests ask for fewer.
    static const unsigned kIterations = 100000;

    explicit DashboardPassword(std::string file, Clock now = Clock(),
                               unsigned iterations = kIterations);

    // A file that is there and cannot be read or used counts as a password that nothing matches,
    // so damage shuts the dashboard rather than opening it. forget() gets out of that.
    bool on() const;
    // `from` is the address the tries are counted against. `key` is what the browser keeps.
    Result signIn(const std::string &password, const std::string &from, std::string &key);
    // Sets the password, or changes it given the current one. Every browser is signed out, and
    // the one that asked gets a new key.
    Result set(const std::string &password, const std::string &current, const std::string &from,
               std::string &key);
    Result remove(const std::string &current, const std::string &from);
    // Without the password: for the TV itself, whose owner has forgotten it.
    bool forget();
    bool signedIn(const std::string &key) const;
    // False when the change could not be saved, and the browser is signed in still.
    bool signOut(const std::string &key);
    bool signOutAll();
    size_t browsers() const;

    static const int kSignedInDays = 90;

  private:
    struct Browser {
        std::string key; // the SHA-256 of the key
        int64_t until;
    };
    struct Saved {
        std::string salt;
        std::string hash; // empty when no password is set, or when the file is damaged
        unsigned iterations = 0;
        std::vector<Browser> browsers;
    };

    Result check(const std::string &password, const std::string &from, std::string &hash);
    // These four are called with mutex_ held.
    bool clear();
    bool save(const Saved &next);
    bool addBrowser(Saved next, std::string &key);
    std::vector<Browser> currentBrowsers() const;

    std::string file_;
    Clock now_;
    unsigned iterations_; // for a password set from now on; one in the file has its own
    mutable std::mutex mutex_;
    std::mutex hashing_; // one hash at a time; never taken while mutex_ is held
    Saved saved_;
    bool damaged_ = false;
    int64_t triesMinute_ = 0;
    unsigned triesAll_ = 0;
    std::map<std::string, unsigned> tries_;
};

} // namespace service
} // namespace nativetv
