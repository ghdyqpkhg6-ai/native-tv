// The power of the TV's USB sockets: offered only on the boards it was tried on, with every
// reading as it was there; nothing in use, nor the TV's own Wi-Fi and Bluetooth, loses it; and
// it comes back.
#include "core/json.hpp"
#include "daemon/usb_power.hpp"
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <functional>
#include <sstream>
#include <string>
#include <unistd.h>
#include <vector>

using nativetv::Json;
using nativetv::daemon::UsbPower;
using nativetv::daemon::UsbPowerDeps;

namespace {
int failures = 0;
void check(bool condition, const std::string &what) {
    std::printf("%s %s\n", condition ? "  ok" : "FAIL", what.c_str());
    if (!condition) ++failures;
}
void shell(const std::string &command) {
    if (std::system(command.c_str()) != 0) std::abort();
}

const char kMap[] = R"({"chip":"_O22_","usbInfoString":[
    {"super":"6-1","high":"5-1","full":"5-1"},{"super":"0-0","high":"7-1","full":"8-1"},
    {"super":"4-1","high":"3-1","full":"3-1"},{"super":"2-1","high":"1-1","full":"1-1"}],
    "built-in":[{"super":"0-0","high":"3-1.3","full":"3-1.3"},{"super":"2-1","high":"1-1","full":"1-1"}]})";

struct Tv {
    std::string root;
    std::vector<int> gpios;
    std::string numbers;
    bool libraryWorks = true;
    int asked = 0;
    std::vector<std::pair<long long, std::function<void()>>> later;

    // As an OLED42C24LA, or without a map as the C1 named.
    explicit Tv(const std::string &product = "", const std::string &board = "") {
        char folder[] = "/tmp/nativetv-usb-XXXXXX";
        root = mkdtemp(folder);
        const bool c2 = product.empty();
        gpios = c2 ? std::vector<int>{97, 22, 44} : std::vector<int>{90, 95, 86};
        numbers = c2 ? "1:97\n2:22\n3:44\n" : "1:90\n2:95\n3:86\n";
        shell("mkdir -p " + root + "/etc " + root + "/usr/bin " + root + "/var/run/nyx " + root +
              "/sys/bus/usb/devices/usb1 && touch " + root + "/usr/bin/python3 && chmod 755 " + root +
              "/usr/bin/python3");
        for (int gpio : gpios) {
            shell("mkdir -p " + path(gpio, ""));
            write(path(gpio, "value"), "1\n");
            write(path(gpio, "direction"), "out\n");
        }
        if (c2)
            write(root + "/etc/usb_port_map_o22.conf", kMap);
        else
            write(root + "/var/run/nyx/device_info.json",
                  "{\"product_id\":\"" + product + "\",\"board_type\":\"" + board + "\"}");
        write(root + "/config.json", "{\"port\":8080}");
        plug(c2 ? "1-1" : "5-1", "043e", "btusb");
    }
    ~Tv() { shell("rm -rf " + root); }

    static void write(const std::string &file, const std::string &text) { std::ofstream(file) << text; }
    static std::string read(const std::string &file) {
        std::ifstream input(file);
        std::stringstream text;
        text << input.rdbuf();
        return text.str();
    }
    std::string path(int gpio, const std::string &file) const {
        return root + "/sys/class/gpio/gpio" + std::to_string(gpio) + "/" + file;
    }
    std::string note() const { return read(root + "/var/run/tvweb-usb-off"); }
    // One digit a socket.
    std::string power() const {
        std::string digits;
        for (int gpio : gpios) digits += read(path(gpio, "value")).substr(0, 1);
        return digits;
    }
    void plug(const std::string &port, const std::string &vendor, const std::string &driver) {
        const std::string bus = root + "/sys/bus/usb/devices/";
        shell("mkdir -p " + bus + port + " " + bus + port + ":1.0");
        write(bus + port + "/idVendor", vendor + "\n");
        if (!driver.empty()) shell("ln -s ../../drivers/" + driver + " " + bus + port + ":1.0/driver");
    }
    void unplug(const std::string &port) {
        shell("rm -rf " + root + "/sys/bus/usb/devices/" + port + " " + root + "/sys/bus/usb/devices/" + port + ":1.0");
    }
    // A server, as each start makes one.
    UsbPowerDeps server() {
        UsbPowerDeps deps;
        deps.systemRoot = root;
        deps.configPath = root + "/config.json";
        deps.run = [this](const std::vector<std::string> &, std::string &output) {
            ++asked;
            output = numbers;
            return libraryWorks;
        };
        deps.later = [this](std::chrono::milliseconds delay, std::function<void()> task) {
            later.push_back({delay.count(), std::move(task)});
        };
        deps.log = [](const std::string &, bool) {};
        return deps;
    }
    void runLater() {
        auto due = std::move(later);
        later.clear();
        for (auto &task : due) task.second();
    }
};

Json numbers(const char *text) { return Json::parse(text); }

void refusedOn(const std::string &what, const std::function<void(Tv &)> &alter, Tv &tv) {
    alter(tv);
    UsbPower usb(tv.server());
    check(!usb.setAllowed(true).empty() && !usb.setMode("off").empty() && tv.power() == "111" &&
              tv.note().empty(),
          "not offered: " + what);
}
} // namespace

int main() {
    {
        Tv tv;
        UsbPower usb(tv.server());
        usb.start();
        usb.powerChanged("Active");
        usb.powerChanged("Active Standby");
        tv.runLater();
        check(tv.asked == 0 && tv.power() == "111" && tv.note().empty(),
              "off by default: LG's library is not asked and nothing is written");
        check(usb.status()["allowed"].isBoolean() && !usb.status()["allowed"].boolean() && tv.asked == 0,
              "the switch is offered on a C2");
        check(!usb.setMode("off").empty() && !usb.setSockets(numbers("[1]")).empty() && tv.power() == "111",
              "and nothing works before it is allowed");
        check(usb.setAllowed(true).empty() && tv.asked == 1 && tv.power() == "111", "allowing it turns nothing off");
        check(usb.setMode("standby").empty() && tv.power() == "000", "the TV is off already");
        check(tv.note() == "97\n22\n44\n", "the numbers turned off are noted for tvwebctl");
        usb.powerChanged("Screen Off");
        check(tv.power() == "000", "the screen alone changes nothing");
        usb.powerChanged("Active");
        check(tv.power() == "111" && tv.note().empty(), "on again with the TV");
        check(!usb.setMode("maybe").empty(), "an unknown mode is refused");
        check(usb.setMode("off").empty() && tv.power() == "000", "off while the TV is on");
        Tv::write(tv.path(97, "value"), "1\n");
        tv.later.clear();
        usb.powerChanged("Active");
        Tv::write(tv.path(22, "value"), "1\n");
        check(tv.later.size() == 1 && tv.later[0].first == 20000, "looked at again as LG's manager powers them on waking");
        tv.runLater();
        check(tv.power() == "000", "and off again");
        check(usb.setAllowed(false).empty() && tv.power() == "111" && tv.note().empty(),
              "the experimental switch off gives power back at once");
        const Json saved = Json::parse(Tv::read(tv.root + "/config.json"));
        check(!saved["allowUsbPower"].boolean(true) && saved["usbPower"]["mode"].string() == "on" &&
                  saved["port"].number() == 8080,
              "and back to LG's own way in config.json");
    }
    {
        Tv tv;
        tv.plug("7-1", "18d1", "");
        tv.plug("8-1", "18d1", "usbfs");
        tv.plug("4-1", "0781", "usb-storage");
        tv.plug("5-1.2", "046d", "usbhid");
        UsbPower usb(tv.server());
        check(usb.setAllowed(true).empty() && usb.setMode("off").empty() && tv.power() == "101",
              "a drive, and a keyboard on a hub, keep their power; a phone does not");
        check(usb.status()["sockets"].items()[2]["inUse"].boolean() &&
                  !usb.status()["sockets"].items()[1]["inUse"].boolean(), "and the dashboard is told");
        tv.unplug("4-1");
        usb.powerChanged("Active");
        check(tv.power() == "100", "off once the drive is out and the TV next comes on");
        check(usb.setMode("on").empty(), "back on");
        shell("rm -rf " + tv.root + "/sys/bus/usb/devices");
        check(usb.setMode("off").empty() && tv.power() == "111", "where the bus can't be read, all count as in use");
    }
    {
        Tv tv;
        UsbPower usb(tv.server());
        check(usb.setAllowed(true).empty() && usb.setSockets(numbers("[3]")).empty() && tv.power() == "111",
              "chosen before anything is off");
        check(usb.setMode("off").empty() && tv.power() == "110" && tv.note() == "44\n", "only the socket chosen");
        check(usb.setSockets(numbers("[1,2]")).empty() && tv.power() == "001", "one left out has power back at once");
        for (const char *bad : {"[4]", "[\"1\"]", "\"1\"", "null", "[97]"})
            check(!usb.setSockets(numbers(bad)).empty() && tv.power() == "001", std::string("refused: ") + bad);

        // A restart of the server: as it was, and nothing newly off in its first minute.
        Tv::write(tv.path(97, "value"), "1\n");
        UsbPower next(tv.server());
        next.start();
        next.powerChanged("Active");
        check(tv.power() == "101", "a new server turns nothing off in its first minute");
        check(tv.later[0].first == 60000, "which is a minute");
        tv.runLater();
        check(tv.power() == "001", "and then has the sockets as they were chosen");
        check(next.setMode("standby").empty() && tv.power() == "111", "on with the TV on");
    }
    {
        // Left off by a server that is gone, with the setting off since: put back without LG's library.
        Tv tv;
        tv.libraryWorks = false;
        Tv::write(tv.path(22, "value"), "0\n");
        Tv::write(tv.path(97, "value"), "0\n");
        Tv::write(tv.root + "/var/run/tvweb-usb-off", "22\n");
        UsbPower usb(tv.server());
        usb.start();
        usb.powerChanged("Active");
        check(tv.power() == "011" && tv.asked == 0, "only one this turned off is turned on");
    }
    {
        Tv tv;
        UsbPower usb(tv.server());
        check(usb.setAllowed(true).empty(), "allowed");
        shell("rm " + tv.path(44, "value") + " && mkdir " + tv.path(44, "value"));
        check(!usb.setMode("off").empty() && usb.status()["mode"].string() == "on" &&
                  tv.power().substr(0, 2) == "11",
              "a switch that does not move: an error, and all back on");
    }
    for (const auto &c1 : {std::make_pair("OLED65C17LB", "O20_DVB"), std::make_pair("OLED65C1PUB", "O20_ATSC")}) {
        Tv tv(c1.first, c1.second);
        tv.plug("7-1", "046d", "usbhid");
        UsbPower usb(tv.server());
        check(usb.setAllowed(true).empty() && usb.setMode("off").empty() && tv.power() == "010",
              std::string("a C1, by its name: ") + c1.first);
    }
    {
        const auto keep = [](Tv &) {};
        const std::pair<const char *, const char *> others[] = {
            {"OLED65C17LB", "O20_ATSC"}, {"OLED65C1PUB", "O20N_ATSC_US"}, {"OLED65B8SLC", "O18_DVB"}};
        for (const auto &other : others) {
            Tv tv(other.first, other.second);
            check(!UsbPower(tv.server()).status().valid(), "no switch on another TV");
            refusedOn(std::string(other.first) + " on " + other.second, keep, tv);
            check(tv.asked == 0, "whose library is not asked");
        }
    }
    const std::vector<std::pair<std::string, std::function<void(Tv &)>>> altered = {
        {"another number", [](Tv &tv) { tv.numbers = "1:97\n2:22\n3:45\n"; }},
        {"numbers the other way round", [](Tv &tv) { tv.numbers = "1:22\n2:97\n3:44\n"; }},
        {"a number missing", [](Tv &tv) { tv.numbers = "1:97\n2:22\n"; }},
        {"no library", [](Tv &tv) { tv.libraryWorks = false; }},
        {"no Python", [](Tv &tv) { shell("rm " + tv.root + "/usr/bin/python3"); }},
        {"a pin the TV reads", [](Tv &tv) { Tv::write(tv.path(22, "direction"), "in\n"); }},
        {"a pin not exported", [](Tv &tv) { shell("rm " + tv.path(22, "value") + "; cp " + tv.path(97, "value") + " " + tv.path(22, "value") + "; rm " + tv.path(22, "direction")); }},
        {"a hub inside", [](Tv &tv) { tv.unplug("1-1"); tv.plug("3-1.3", "043E", "btusb"); }},
        {"a map in another order", [](Tv &tv) {
             std::string map = kMap;
             map.replace(map.find("\"7-1\""), 5, "\"9-1\"");
             Tv::write(tv.root + "/etc/usb_port_map_o22.conf", map);
         }},
        {"a map that can't be read", [](Tv &tv) { Tv::write(tv.root + "/etc/usb_port_map_o22.conf", "{"); }},
        {"a second map", [](Tv &tv) { Tv::write(tv.root + "/etc/usb_port_map_o20.conf", kMap); }},
        {"another board's map", [](Tv &tv) {
             shell("mv " + tv.root + "/etc/usb_port_map_o22.conf " + tv.root + "/etc/usb_port_map_o24.conf");
         }},
    };
    for (const auto &change : altered) {
        Tv tv;
        refusedOn(change.first, change.second, tv);
    }
    if (failures) {
        std::printf("%d usb power checks failed\n", failures);
        return 1;
    }
    std::puts("usb power: all checks passed");
    return 0;
}
