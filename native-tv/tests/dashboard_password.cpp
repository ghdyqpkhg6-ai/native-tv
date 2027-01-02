#include "service/dashboard_password.hpp"
#include "service/secret_hash.hpp"
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <string>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>
#include <vector>

using namespace nativetv;
using service::DashboardPassword;
typedef DashboardPassword::Result Result;

namespace {
void require(bool condition, const char *message) {
    if (condition)
        return;
    std::fprintf(stderr, "%s\n", message);
    std::exit(1);
}
std::atomic<int64_t> fakeNow{1800000000};
int64_t testClock() {
    return fakeNow;
}
std::string readAll(const std::string &path) {
    std::ifstream input(path.c_str(), std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
}
void writeAll(const std::string &path, const std::string &text) {
    std::ofstream(path.c_str(), std::ios::binary | std::ios::trunc) << text;
}
std::vector<uint8_t> bytes(const std::string &text) {
    return std::vector<uint8_t>(text.begin(), text.end());
}
} // namespace

int main() {
    // The hash is PBKDF2-HMAC-SHA256 as published (the first 32 bytes of RFC 7914's two examples).
    require(service::stretchSecret("passwd", bytes("salt"), 1) ==
                "55ac046e56e3089fec1691c22544b605f94185216dde0465e68b9d57c20dacbc",
            "PBKDF2 is wrong after one round");
    require(service::stretchSecret("Password", bytes("NaCl"), 80000) ==
                "4ddcd8f60b98be21830cee5ef22701f9641a4418d04c0414aeff08876b34ab56",
            "PBKDF2 is wrong after 80,000 rounds");

    char directory[] = "/tmp/nativetv-password-XXXXXX";
    require(mkdtemp(directory) != nullptr, "could not create the test directory");
    const std::string file = std::string(directory) + "/dashboard-password.json";
    const std::string first = "correct horse", second = "battery staple";
    std::string key, other;

    {
        DashboardPassword password(file, testClock, 100);
        require(!password.on() && !password.signedIn("") && !password.signedIn("anything"),
                "a TV with no password reported one");
        require(password.set("1234567", "", "a", key) == Result::BadLength &&
                    password.set(std::string(201, 'x'), "", "a", key) == Result::BadLength &&
                    // Five characters in ten bytes.
                    password.set("\xc3\xa9\xc3\xa9\xc3\xa9\xc3\xa9\xc3\xa9", "", "a", key) ==
                        Result::BadLength &&
                    !password.on(),
                "a password of the wrong length was taken");
        require(password.set(first, "", "a", key) == Result::Ok && password.on() &&
                    key.size() == 64 && password.signedIn(key) && password.browsers() == 1,
                "setting the password did not sign its setter in");

        const std::string stored = readAll(file);
        require(stored.find(first) == std::string::npos && stored.find(key) == std::string::npos,
                "the password or a browser's key is in the file");
        struct stat info;
        require(stat(file.c_str(), &info) == 0 && (info.st_mode & 0777) == 0600,
                "the password file is not owner-only");

        require(password.signIn(first, "b", other) == Result::Ok && other != key &&
                    password.signedIn(other) && password.browsers() == 2,
                "the right password did not sign a browser in");
        std::string none;
        require(password.signIn("Correct horse", "b", none) == Result::Wrong && none.empty() &&
                    password.signIn("", "b", none) == Result::Wrong,
                "a wrong password signed a browser in");
        require(!password.signedIn(other.substr(0, 63)) && !password.signedIn(other + "0"),
                "part of a key counted as signed in");
    }

    // Both outlive a restart, and 90 days end a sign-in.
    DashboardPassword password(file, testClock, 100);
    require(password.on() && password.signedIn(key) && password.signedIn(other),
            "a restart signed the browsers out");
    fakeNow += 89 * 86400;
    require(password.signedIn(key), "a sign-in ended early");
    fakeNow += 2 * 86400;
    require(!password.signedIn(key) && password.browsers() == 0, "a sign-in did not end");

    // Changing and removing need the current password, and a change signs every browser out.
    require(password.signIn(first, "a", key) == Result::Ok, "sign-in failed");
    require(password.set(second, "", "c", other) == Result::Wrong &&
                password.set(second, "not the one", "c", other) == Result::Wrong &&
                password.remove("not the one", "c") == Result::Wrong && password.signedIn(key),
            "the password was changed without the current one");
    require(password.set(second, first, "a", other) == Result::Ok && !password.signedIn(key) &&
                password.signedIn(other) && password.browsers() == 1,
            "a change left another browser signed in");
    require(password.signIn(first, "a", key) == Result::Wrong, "the old password still works");

    // Signing out ends one browser, or all of them.
    require(password.signIn(second, "a", key) == Result::Ok && password.signOut(key) &&
                !password.signedIn(key) && password.signedIn(other),
            "signing out ended the wrong browser");
    require(password.signOutAll() && !password.signedIn(other) && password.on(),
            "signing out everywhere left a browser in");

    // Five wrong tries a minute from one address, the right password then refused too; another
    // address still gets in, until 30 in all.
    fakeNow += 60;
    for (int miss = 0; miss < 5; ++miss)
        require(password.signIn("wrong guess", "a", key) == Result::Wrong, "a miss was not Wrong");
    require(password.signIn(second, "a", key) == Result::Wait &&
                password.remove(second, "a") == Result::Wait &&
                password.set(first, second, "a", key) == Result::Wait,
            "a sixth try was looked at");
    for (int again = 0; again < 7; ++again)
        require(password.signIn(second, "b", key) == Result::Ok, "right passwords were counted");
    for (int address = 0; address < 25; ++address)
        require(password.signIn("wrong guess", "x" + std::to_string(address), key) == Result::Wrong,
                "a miss from another address was not Wrong");
    require(password.signIn(second, "b", key) == Result::Wait, "31 tries were looked at in a minute");
    fakeNow += 60;
    require(password.signIn(second, "a", key) == Result::Ok, "the wait did not end");

    // Tries sent at once are counted as they arrive, not once they are worked out.
    fakeNow += 60;
    std::atomic<int> lookedAt{0};
    std::vector<std::thread> guesses;
    for (int guess = 0; guess < 12; ++guess)
        guesses.push_back(std::thread([&password, &lookedAt] {
            std::string unused;
            if (password.signIn("wrong guess", "a", unused) == Result::Wrong)
                ++lookedAt;
        }));
    for (std::thread &guess : guesses)
        guess.join();
    require(lookedAt == 5, "guesses sent at once got past the limit");
    fakeNow += 60;

    // At most 50 browsers: one more signs the oldest out.
    require(password.signOutAll() && password.signIn(second, "a", other) == Result::Ok,
            "sign-in failed");
    for (int browser = 0; browser < 50; ++browser)
        require(password.signIn(second, "a", key) == Result::Ok, "sign-in failed");
    require(password.browsers() == 50 && !password.signedIn(other) && password.signedIn(key),
            "the oldest browser was not the one signed out");

    require(password.remove(second, "a") == Result::Ok && !password.on() &&
                !password.signedIn(key) && access(file.c_str(), F_OK) != 0,
            "removing the password left it on");

    // A damaged or unreadable file keeps the dashboard shut until the TV removes it.
    for (const char *damage : {"", "{", "null", "{}", "{\"salt\":\"00\",\"hash\":\"\",\"iterations\":1}",
                               "{\"salt\":\"\",\"hash\":\"4ddcd8f60b98be21830cee5ef22701f9641a4418d04c0414"
                               "aeff08876b34ab56\",\"iterations\":1}",
                               "{\"salt\":\"00\",\"hash\":\"4ddcd8f60b98be21830cee5ef22701f9641a4418d04c0414"
                               "aeff08876b34ab56\",\"iterations\":1e12}"}) {
        writeAll(file, damage);
        DashboardPassword broken(file, testClock, 100);
        require(broken.on() && broken.signIn("", "a", key) == Result::Wrong &&
                    broken.signIn(second, "a", key) == Result::Wrong &&
                    broken.set(second, "", "a", key) == Result::Wrong &&
                    broken.remove("", "a") == Result::Wrong && broken.on(),
                "a damaged file opened the dashboard");
        require(broken.forget() && !broken.on() && access(file.c_str(), F_OK) != 0,
                "the TV could not remove a damaged password");
        require(broken.set(second, "", "b", key) == Result::Ok, "no password could be set after that");
    }
    unlink(file.c_str());

    // Where nothing can be saved, nothing changes.
    DashboardPassword nowhere(std::string(directory) + "/missing/dashboard-password.json", testClock);
    require(nowhere.set(first, "", "a", key) == Result::SaveFailed && !nowhere.on(),
            "a password that was not saved was reported as set");

    rmdir(directory);
    return 0;
}
