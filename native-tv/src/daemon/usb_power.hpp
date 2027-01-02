#pragma once

#include "core/json.hpp"
#include <chrono>
#include <functional>
#include <mutex>
#include <string>
#include <vector>

namespace nativetv {
namespace daemon {

struct UsbPowerDeps {
    std::string systemRoot = "/";
    std::string configPath;
    // Runs a program to its end; true when it exited 0, with what it printed.
    std::function<bool(const std::vector<std::string> &arguments, std::string &output)> run;
    // Calls the task after the delay, off the event loop's thread.
    std::function<void(std::chrono::milliseconds, std::function<void()>)> later;
    std::function<void(const std::string &message, bool warning)> log;
};

/*
 * The 5 V of the TV's USB sockets. Each socket has a switch of its own, a GPIO
 * LG's device manager also drives; all this writes is that GPIO's value file in
 * /sys/class/gpio. A wrong number there would switch something else, so it is
 * offered only on the boards in the table in the .cpp, and only while everything
 * read from the TV is what was read on them.
 *
 * Experimental: "allowUsbPower" in config.json, off by default. "usbPower" holds
 * the mode ("on", "standby" for off while the TV is off, "off") and the sockets
 * left out of it. The numbers of the switches turned off here are in
 * /var/run/tvweb-usb-off, from which tvwebctl turns them on with the server gone.
 */
class UsbPower {
  public:
    explicit UsbPower(UsbPowerDeps deps);

    // Nothing is turned off in the server's first minute, so that one which keeps
    // failing does not switch the sockets with each start.
    void start();
    // tvpower's state; only Active and Active Standby mean anything here.
    void powerChanged(const std::string &state);

    // Null on a TV this is not for; else allowed, mode and, once allowed, the sockets.
    Json status();

    // Empty when done, else why not.
    std::string setAllowed(bool allowed);
    std::string setMode(const std::string &mode);
    // The sockets the mode is for, by number; the others stay on.
    std::string setSockets(const Json &numbers);

  private:
    struct Socket {
        int number;
        int gpio;
        std::vector<std::string> ports;
    };
    struct Choice {
        bool allowed = false;
        std::string mode = "on";
        std::vector<int> leftOut;
    };

    bool boardMatches(std::vector<Socket> &sockets, std::vector<std::string> &builtIn) const;
    const std::vector<Socket> &sockets();
    std::vector<std::string> devices(bool &readable) const;
    bool inUse(const Socket &socket) const;
    bool wantOff() const;
    bool chosen(const Socket &socket) const;
    std::string valueFile(int gpio) const;
    std::vector<int> turnedOff() const;
    bool noteTurnedOff(const std::vector<int> &gpios) const;
    bool turn(const Socket &socket, const char *value) const;
    bool apply();
    bool save(const Choice &choice, std::string &error) const;
    std::string change(const Choice &next);

    UsbPowerDeps deps_;
    std::mutex mutex_;
    Choice choice_;
    bool looked_ = false;
    std::vector<Socket> sockets_;
    bool mayTurnOff_ = false;
    enum class Tv { Unknown, On, Off } tv_ = Tv::Unknown;
};

} // namespace daemon
} // namespace nativetv
