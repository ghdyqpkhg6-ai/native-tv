#include "daemon/usb_power.hpp"
#include "daemon/config.hpp"
#include "domain/say.hpp"
#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cstdlib>
#include <dirent.h>
#include <fcntl.h>
#include <fstream>
#include <set>
#include <sstream>
#include <unistd.h>

namespace nativetv {
namespace daemon {
namespace {
const char kOffFile[] = "/var/run/tvweb-usb-off";
const char kLgVendor[] = "043e";

/*
 * The boards upstream Glasshouse read and tried (its #2563, #2591, #2637, #2689),
 * with the number of each socket's switch and the ports its devices appear on.
 * On the C2 a phone was switched off and on with 22 alone, and 97 and 44 are by
 * LG's names; on the C1s each switch was tried. The B8's numbers are known too,
 * but were never tried, so it is not here. tvwebctl holds the same numbers.
 */
struct Board {
    // LG's map of the ports, or null where the board has none and is known by its name.
    const char *mapFile;
    const char *product;
    const char *boardType;
    int gpio[3];
    std::vector<std::vector<std::string>> ports;
    std::vector<std::string> builtIn;
};
const std::vector<Board> &boards() {
    static const std::vector<std::vector<std::string>> c1 = {{"4-1", "8-1"}, {"3-1", "7-1"}, {"2-1", "6-1"}};
    static const std::vector<Board> known = {
        // C2, webOS 9.2.2. The fourth connection has the TV's own Wi-Fi and Bluetooth, and no switch.
        {"usb_port_map_o22.conf", nullptr, nullptr, {97, 22, 44},
         {{"5-1", "6-1"}, {"7-1", "8-1"}, {"3-1", "4-1"}, {"1-1", "2-1"}}, {}},
        // C1, webOS 6.5.3, sold in Europe and in the US.
        {nullptr, "OLED65C17LB", "O20_DVB", {90, 95, 86}, c1, {"5-1"}},
        {nullptr, "OLED65C1PUB", "O20_ATSC", {90, 95, 86}, c1, {"5-1"}},
    };
    return known;
}

// Asks LG's library for the number of each socket's switch and prints name:number. In a
// process of its own, as upstream ran it: LG's code then can't take the server down.
const char kAskNumbers[] =
    "import ctypes\n"
    "lib = ctypes.CDLL(\"libdile_gpio.so.1\")\n"
    "if lib.DILE_GPIO_Initialize() == 0:\n"
    "    for n in range(1, 4):\n"
    "        pin = ctypes.c_int(-1)\n"
    "        if lib.DILE_GPIO_GetGPIOPortNum((\"GPIO_WR_USB%d_CTRL\" % n).encode(), ctypes.byref(pin)) == 0:\n"
    "            print(\"%d:%d\" % (n, pin.value))\n";

std::string readTrimmed(const std::string &path) {
    std::ifstream input(path);
    std::stringstream text;
    text << input.rdbuf();
    std::string value = text.str();
    while (!value.empty() && std::isspace(static_cast<unsigned char>(value.back()))) value.pop_back();
    return value;
}

bool list(const std::string &directory, std::vector<std::string> &names) {
    DIR *handle = opendir(directory.c_str());
    if (!handle) return false;
    while (const dirent *entry = readdir(handle)) {
        const std::string name = entry->d_name;
        if (name != "." && name != "..") names.push_back(name);
    }
    closedir(handle);
    return true;
}

// The device at the port itself, or behind a hub plugged into it.
bool under(const std::string &device, const std::string &port) {
    return device == port || device.compare(0, port.size() + 1, port + ".") == 0;
}
bool underAny(const std::string &device, const std::vector<std::string> &ports) {
    return std::any_of(ports.begin(), ports.end(),
                       [&](const std::string &port) { return under(device, port); });
}

// An entry of LG's map: its port at each speed, "0-0" where it has none.
std::vector<std::string> portsOf(const Json &entry) {
    std::set<std::string> ports;
    for (const char *speed : {"super", "high", "full"}) {
        const std::string port = entry[speed].string();
        if (!port.empty() && port != "0-0") ports.insert(port);
    }
    return {ports.begin(), ports.end()};
}

bool contains(const std::vector<int> &values, int value) {
    return std::find(values.begin(), values.end(), value) != values.end();
}

std::string notTaken() { return say::msg("srv.usbPower.notTaken", "The TV did not switch its USB sockets"); }
std::string notOffered() {
    return say::msg("srv.usbPower.notOffered",
                    "This TV's USB sockets are not wired as on the TVs this was tried on");
}
} // namespace

UsbPower::UsbPower(UsbPowerDeps deps) : deps_(std::move(deps)) {
    while (!deps_.systemRoot.empty() && deps_.systemRoot.back() == '/') deps_.systemRoot.pop_back();
    const Json config = Json::parse(readTrimmed(deps_.configPath));
    choice_.allowed = config["allowUsbPower"].boolean();
    const std::string mode = config["usbPower"]["mode"].string();
    if (mode == "standby" || mode == "off") choice_.mode = mode;
    for (const Json &number : config["usbPower"]["leftOut"].items())
        choice_.leftOut.push_back(static_cast<int>(number.number()));
}

void UsbPower::start() {
    deps_.later(std::chrono::seconds(60), [this]() {
        std::lock_guard<std::mutex> lock(mutex_);
        mayTurnOff_ = true;
        if (tv_ != Tv::Unknown) (void)apply();
    });
}

std::string UsbPower::valueFile(int gpio) const {
    return deps_.systemRoot + "/sys/class/gpio/gpio" + std::to_string(gpio) + "/value";
}

// Whether this is one of the boards, by what can be read without asking LG's library.
bool UsbPower::boardMatches(std::vector<Socket> &sockets, std::vector<std::string> &builtIn) const {
    std::vector<std::string> maps, names;
    if (!list(deps_.systemRoot + "/etc", names)) return false;
    for (const std::string &name : names)
        if (name.compare(0, 13, "usb_port_map_") == 0 && name.size() > 18 &&
            name.compare(name.size() - 5, 5, ".conf") == 0)
            maps.push_back(name);
    const Json device = Json::parse(readTrimmed(deps_.systemRoot + "/var/run/nyx/device_info.json"));
    for (const Board &board : boards()) {
        builtIn = board.builtIn;
        if (board.mapFile) {
            if (maps.size() != 1 || maps[0] != board.mapFile) continue;
            const Json map = Json::parse(readTrimmed(deps_.systemRoot + "/etc/" + maps[0]));
            std::vector<std::vector<std::string>> ports;
            for (const Json &entry : map["usbInfoString"].items()) ports.push_back(portsOf(entry));
            for (const Json &entry : map["built-in"].items())
                for (const std::string &port : portsOf(entry)) builtIn.push_back(port);
            if (ports != board.ports || builtIn.empty()) continue;
        } else if (!maps.empty() || device["product_id"].string() != board.product ||
                   device["board_type"].string() != board.boardType) {
            continue;
        }
        sockets.clear();
        for (int index = 0; index < 3; ++index)
            sockets.push_back({index + 1, board.gpio[index], board.ports[static_cast<size_t>(index)]});
        return true;
    }
    return false;
}

// Looked for once, and only once the owner has allowed it. Empty unless everything matches.
const std::vector<UsbPower::Socket> &UsbPower::sockets() {
    if (looked_) return sockets_;
    std::vector<Socket> found;
    std::vector<std::string> builtIn;
    if (!boardMatches(found, builtIn)) return sockets_;
    looked_ = true;
    std::string python;
    for (const char *path : {"/usr/bin/python3", "/usr/bin/python", "/usr/bin/python2"})
        if (python.empty() && access((deps_.systemRoot + path).c_str(), X_OK) == 0)
            python = deps_.systemRoot + path;
    std::string output;
    if (python.empty() || !deps_.run({python, "-c", kAskNumbers}, output)) {
        deps_.log("usb power: LG's library did not give the numbers of the switches", true);
        return sockets_;
    }
    std::string expected;
    for (const Socket &socket : found)
        expected += std::to_string(socket.number) + ":" + std::to_string(socket.gpio) + "\n";
    if (output != expected) {
        deps_.log("usb power: the switches are not those of this board as it was tried", true);
        return sockets_;
    }
    for (const Socket &socket : found) {
        const std::string value = readTrimmed(valueFile(socket.gpio));
        const std::string direction = readTrimmed(
            deps_.systemRoot + "/sys/class/gpio/gpio" + std::to_string(socket.gpio) + "/direction");
        if (direction != "out" || (value != "0" && value != "1")) return sockets_;
    }
    // Some TVs of a year have a hub inside, which moves the sockets round: a device of
    // LG's own on one of them says it is such a TV.
    bool readable = false;
    for (const std::string &device : devices(readable)) {
        std::string vendor = readTrimmed(deps_.systemRoot + "/sys/bus/usb/devices/" + device + "/idVendor");
        std::transform(vendor.begin(), vendor.end(), vendor.begin(), ::tolower);
        if (vendor != kLgVendor || !underAny(device, builtIn)) continue;
        for (const Socket &socket : found)
            if (underAny(device, socket.ports)) return sockets_;
    }
    if (readable) sockets_ = found;
    return sockets_;
}

// Devices by port ("3-1", "5-1.2"). Not readable also where the bus lists nothing at
// all: it always has the TV's own hubs.
std::vector<std::string> UsbPower::devices(bool &readable) const {
    std::vector<std::string> names, devices;
    readable = list(deps_.systemRoot + "/sys/bus/usb/devices", names) && !names.empty();
    for (const std::string &name : names)
        if (name.find('-') != std::string::npos && name.find(':') == std::string::npos)
            devices.push_back(name);
    return devices;
}

// Whether a driver of the TV's holds something in the socket: a drive, mounted or not, a
// keyboard, a network adapter. A phone only charges, and the TV sees nothing of a light.
// usbfs is a program looking at the device. In doubt it is in use.
bool UsbPower::inUse(const Socket &socket) const {
    const std::string bus = deps_.systemRoot + "/sys/bus/usb/devices/";
    std::vector<std::string> names;
    if (!list(bus, names) || names.empty()) return true;
    for (const std::string &name : names) {
        const size_t colon = name.find(':');
        if (colon == std::string::npos || !underAny(name.substr(0, colon), socket.ports)) continue;
        char target[512];
        const ssize_t size = readlink((bus + name + "/driver").c_str(), target, sizeof(target));
        if (size < 0) {
            if (errno == ENOENT) continue;
            return true;
        }
        const std::string driver(target, static_cast<size_t>(size));
        if (driver.substr(driver.rfind('/') + 1) != "usbfs") return true;
    }
    return false;
}

bool UsbPower::wantOff() const {
    return choice_.allowed &&
           (choice_.mode == "off" || (choice_.mode == "standby" && tv_ == Tv::Off));
}
bool UsbPower::chosen(const Socket &socket) const { return !contains(choice_.leftOut, socket.number); }

std::vector<int> UsbPower::turnedOff() const {
    std::vector<int> gpios;
    std::ifstream input(deps_.systemRoot + kOffFile);
    for (int gpio; input >> gpio;) gpios.push_back(gpio);
    return gpios;
}

bool UsbPower::noteTurnedOff(const std::vector<int> &gpios) const {
    const std::string path = deps_.systemRoot + kOffFile, next = path + ".new";
    if (gpios.empty()) return unlink(path.c_str()) == 0 || errno == ENOENT;
    {
        std::ofstream output(next, std::ios::trunc);
        for (int gpio : gpios) output << gpio << '\n';
        output.close();
        if (!output) return false;
    }
    return rename(next.c_str(), path.c_str()) == 0;
}

bool UsbPower::turn(const Socket &socket, const char *value) const {
    const std::string path = valueFile(socket.gpio);
    if (readTrimmed(path) == value) return true;
    const int file = open(path.c_str(), O_WRONLY | O_CLOEXEC);
    if (file < 0) return false;
    const bool written = write(file, value, 1) == 1;
    close(file);
    if (!written || readTrimmed(path) != value) return false;
    deps_.log("usb power: USB " + std::to_string(socket.number) + (value[0] == '1' ? " on" : " off"), false);
    return true;
}

/*
 * The sockets as the mode, the choice of them and the TV have them. One is turned
 * on only where this turned it off (the file), so a TV nobody set this on is never
 * written to, and it is noted in the file before it is turned off.
 */
bool UsbPower::apply() {
    std::vector<int> ours = turnedOff();
    if (!wantOff() && ours.empty()) return true;
    std::vector<Socket> down, up;
    if (wantOff() && mayTurnOff_)
        for (const Socket &socket : sockets())
            if (chosen(socket) && readTrimmed(valueFile(socket.gpio)) != "0" && !inUse(socket))
                down.push_back(socket);
    // LG's library is not asked for these: they are numbers this wrote to before.
    std::vector<Socket> board;
    std::vector<std::string> builtIn;
    (void)boardMatches(board, builtIn);
    for (const Socket &socket : board)
        if (contains(ours, socket.gpio) && !(wantOff() && chosen(socket))) up.push_back(socket);
    bool done = true;
    if (!down.empty()) {
        for (const Socket &socket : down)
            if (!contains(ours, socket.gpio)) ours.push_back(socket.gpio);
        if (!noteTurnedOff(ours)) return false;
        for (const Socket &socket : down) done = turn(socket, "0") && done;
    }
    if (!up.empty()) {
        for (const Socket &socket : up) {
            if (!turn(socket, "1")) {
                done = false;
                continue;
            }
            ours.erase(std::remove(ours.begin(), ours.end(), socket.gpio), ours.end());
        }
        done = noteTurnedOff(ours) && done;
    }
    if (!done) deps_.log("usb power: a switch did not move", true);
    return done;
}

void UsbPower::powerChanged(const std::string &state) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (state == "Active Standby")
        tv_ = Tv::Off;
    else if (state == "Active")
        tv_ = Tv::On;
    else
        return;
    (void)apply();
    // LG's device manager powers the sockets as the TV wakes, a moment after it says it is on.
    if (wantOff())
        deps_.later(std::chrono::seconds(20), [this]() {
            std::lock_guard<std::mutex> again(mutex_);
            (void)apply();
        });
}

Json UsbPower::status() {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<Socket> known;
    std::vector<std::string> builtIn;
    if (!boardMatches(known, builtIn)) return Json();
    Json status = Json::object();
    status.set("allowed", Json::flag(choice_.allowed));
    status.set("mode", Json::text(choice_.mode));
    Json list = Json::array();
    if (choice_.allowed)
        for (const Socket &socket : sockets()) {
            Json entry = Json::object();
            entry.set("n", Json::numeric(socket.number));
            entry.set("on", Json::flag(readTrimmed(valueFile(socket.gpio)) == "1"));
            entry.set("chosen", Json::flag(chosen(socket)));
            entry.set("inUse", Json::flag(inUse(socket)));
            list.add(entry);
        }
    status.set("sockets", list);
    return status;
}

bool UsbPower::save(const Choice &choice, std::string &error) const {
    Json leftOut = Json::array();
    for (int number : choice.leftOut) leftOut.add(Json::numeric(number));
    Json section = Json::object();
    section.set("mode", Json::text(choice.mode));
    section.set("leftOut", leftOut);
    Json change = Json::object();
    change.set("allowUsbPower", Json::flag(choice.allowed));
    change.set("usbPower", section);
    return ConfigStore(deps_.configPath).setTopLevel(change, &error);
}

// Saves the choice and switches the sockets to it. Where a switch does not move, the
// mode is On again: LG's own way, not the one the sockets could not be brought to.
std::string UsbPower::change(const Choice &next) {
    std::string error;
    if (!save(next, error)) return "could not save setting: " + error;
    choice_ = next;
    mayTurnOff_ = true; // the owner is there
    if (apply()) return "";
    choice_.mode = "on";
    (void)save(choice_, error);
    (void)apply();
    return notTaken();
}

std::string UsbPower::setAllowed(bool allowed) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (allowed && sockets().empty()) return notOffered();
    // Switched on again later, it starts from LG's own way.
    Choice next;
    next.allowed = allowed;
    return change(next);
}

std::string UsbPower::setMode(const std::string &mode) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (mode != "on" && mode != "standby" && mode != "off") return "mode: on, standby or off";
    if (!choice_.allowed) return "USB power is off under Experimental features";
    if (sockets().empty()) return notOffered();
    Choice next = choice_;
    next.mode = mode;
    return change(next);
}

std::string UsbPower::setSockets(const Json &numbers) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!choice_.allowed) return "USB power is off under Experimental features";
    if (sockets().empty()) return notOffered();
    if (!numbers.isArray()) return "sockets: a list of their numbers";
    Choice next = choice_;
    next.leftOut.clear();
    for (const Socket &socket : sockets()) next.leftOut.push_back(socket.number);
    for (const Json &number : numbers.items()) {
        const auto at = std::find_if(sockets_.begin(), sockets_.end(), [&](const Socket &socket) {
            return number.isNumber() && number.number() == socket.number;
        });
        if (at == sockets_.end()) return "sockets: a list of their numbers";
        next.leftOut.erase(std::remove(next.leftOut.begin(), next.leftOut.end(), at->number),
                           next.leftOut.end());
    }
    return change(next);
}

} // namespace daemon
} // namespace nativetv
