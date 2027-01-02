#include "service/home_catalogue.hpp"
#include "service/home_profiles.hpp"
#include <cassert>
#include <string>

int main() {
    using namespace nativetv;
    const Json launchPoints = Json::parse(
        R"({"launchPoints":[
          {"id":"com.webos.app.netflix","title":"Netflix","largeIcon":"netflix.svg","icon":"netflix.PNG","iconColor":"#AABBCC","appDescription":"Movies"},
          {"id":"com.webos.app.youtube","title":"YouTube","extraLargeIcon":"youtube.png","bgColor":"bad"},
          {"id":"com.example.bookmark","lptype":"bookmark"},
          {"id":"com.example.hidden","visible":false},
          {"id":"com.tvweb.home"},
          {"id":"com.webos.app.hdmi1"},
          {"id":"com.webos.app.livetv-extra"}
        ]})");
    Json sidebar = Json::array();
    sidebar.add(Json::parse(
        R"({"returnValue":true,"appInfo":{"id":"com.webos.app.notificationcenter","title":"Notifications","icon":"notification.png","folderPath":"/apps/notifications"}})"));
    sidebar.add(Json::parse(
        R"({"returnValue":false,"appInfo":{"id":"com.webos.app.voice"}})"));
    const Json apps = service::homeCatalogueApps(launchPoints, sidebar);
    assert(apps.isArray() && apps.size() == 3);
    assert(apps[0]["id"].string() == "com.webos.app.netflix");
    assert(apps[0]["icon"].string() == "/api/home/icon?id=com.webos.app.netflix");
    assert(apps[0]["color"].string() == "#aabbcc");
    assert(apps[1]["icon"].string() == "/api/home/icon?id=com.webos.app.youtube");
    assert(!apps[1]["color"].valid());
    assert(apps[2]["id"].string() == "com.webos.app.notificationcenter");

    const Json devices = service::homeCatalogueDevices(Json::parse(
        R"({"devices":[
          {"id":"HDMI_1","connected":false},
          {"id":"HDMI_2","connected":true,"subList":[
            {"id":"SIMPLINK","osdName":"\u00a0AV   Receiver\u00a0","depth":1,"physicalAddress":4096,"uniqueId":5},
            {"id":"SIMPLINK","osdName":"Game\u2003Console ","depth":2,"physicalAddress":8192},
            {"id":"OTHER","osdName":"ignored","depth":2}
          ]},
          {"id":"HDMI_10","connected":true}
        ]})"));
    assert(devices.isArray() && devices.size() == 3);
    assert(devices[0]["id"].string() == "hdmi1" && devices[0]["unused"].boolean());
    // The port as a whole number: the TV app shows its text, which for a double is "1.0".
    assert(devices[0]["port"].string() == "1" && devices[1]["port"].string() == "2");
    assert(devices.dump().find("\"port\":1,") != std::string::npos);
    assert(devices[1]["id"].string() == "hdmi2:av-receiver");
    assert(devices[1]["address"].string() == "1.0.0.0");
    assert(devices[2]["id"].string() == "hdmi2:game-console");
    assert(devices[2]["via"].string() == "AV   Receiver");
    assert(devices[2]["address"].string() == "2.0.0.0");
    // The id LG's input picker selects a device with, kept where the TV reports one.
    assert(devices[1]["uniqueId"].isNumber() && devices[1]["uniqueId"].number() == 5);
    assert(!devices[2].has("uniqueId") && !devices[0].has("uniqueId"));

    // One device listed twice at an address, as a tuner and an audio system, is one tile
    // with the audio system's id; the same name at another address stays its own.
    const Json twins = service::homeCatalogueDevices(Json::parse(
        R"({"devices":[{"id":"HDMI_1","connected":true,"subList":[
            {"id":"SIMPLINK","osdName":"STR-AN1000","depth":1,"physicalAddress":4096,"uniqueId":3},
            {"id":"SIMPLINK","osdName":"STR-AN1000 ","depth":1,"physicalAddress":4096,"uniqueId":5},
            {"id":"SIMPLINK","osdName":"Player","depth":2,"physicalAddress":4352,"uniqueId":4},
            {"id":"SIMPLINK","osdName":"Player","depth":2,"physicalAddress":4608,"uniqueId":8}
          ]}]})"));
    assert(twins.size() == 3 && twins[0]["uniqueId"].number() == 5);
    assert(twins[1]["uniqueId"].number() == 4 && twins[2]["uniqueId"].number() == 8);

    const Json rawDocument = Json::parse(
        R"({"channels":["channel-1","channel-2"],
           "order":{"app":["com.webos.app.netflix"],"dev":["hdmi1"]},
           "profiles":[{"id":"p1","name":"Kids","color":"#F2B8B5"}],"profile":"p1"})");
    const Json document = service::normalizeHomeDocument(rawDocument);
    const Json channels = Json::parse(
        R"([{"id":"channel-1","number":"1","name":"One","radio":false},
            {"id":"unselected","number":"2","name":"Other","radio":false},
            {"id":"channel-2","number":"3","name":"Two","radio":true}])");
    const Json totals = Json::parse(R"({"netflix":10,"youtube":80})");
    const Json catalogue = service::homeCatalogue(document, apps, devices, channels,
                                                   true, totals, true);
    assert(catalogue["apps"][0]["id"].string() == "com.webos.app.youtube");
    assert(catalogue["order"]["app"][0].string() == "com.webos.app.netflix");
    assert(catalogue["order"]["app"][1].string() == "com.webos.app.youtube");
    assert(catalogue["order"]["app"][3].string() == "lg-home");
    assert(catalogue["order"]["dev"][0].string() == "hdmi1");
    assert(catalogue["order"]["dev"][1].string() == "hdmi2:av-receiver");
    assert(catalogue["order"]["ch"][0].string() == "channel-1");
    assert(catalogue["order"]["ch"][1].string() == "channel-2");
    assert(catalogue["channels"].size() == 2);
    assert(catalogue["sources"]["apps"].boolean());
    assert(catalogue["sources"]["devices"].boolean());
    assert(catalogue["sources"]["channels"].number() == 3);
    // Every app has a kind, and the kinds come in the layout's order with their labels.
    for (const Json &app : catalogue["apps"].items())
        assert(!app["kind"].string().empty());
    assert(catalogue["kinds"].size() == 7 && catalogue["kinds"][0]["key"].string() == "video" &&
           catalogue["kinds"][0]["label"].string() == "Movies & TV" &&
           catalogue["kinds"][6]["key"].string() == "other");

    const Json withoutChannels = service::homeCatalogue(
        document, apps, devices, Json::parse("null"), false, totals, false);
    assert(withoutChannels["channels"].size() == 0);
    assert(!withoutChannels["sources"]["channels"].valid());

    // The tuner is one more input after the HDMI ports while the TV has channels, opened as
    // com.webos.app.livetv; the daemon's cached list it is added to stays as it was.
    assert(catalogue["devices"].size() == 4);
    const Json liveTv = catalogue["devices"][3];
    assert(liveTv["id"].string() == "livetv" && liveTv["name"].string() == "Live TV" &&
           liveTv["input"].string() == "livetv" && !liveTv.has("port") &&
           !liveTv["unused"].boolean());
    assert(catalogue["order"]["dev"].size() == 4 &&
           catalogue["order"]["dev"][3].string() == "livetv");
    assert(devices.size() == 3);
    assert(withoutChannels["devices"].size() == 3 && withoutChannels["order"]["dev"].size() == 3);
    assert(service::homeDevicesWithLiveTv(devices, Json::array()).size() == 3);
    assert(!service::homeDevicesWithLiveTv(Json::parse("null"), channels).valid());
    // The owner's order places it like any other input.
    const Json liveFirst = service::homeCatalogue(
        service::normalizeHomeDocument(Json::parse(R"({"order":{"dev":["livetv","hdmi1"]}})")),
        apps, devices, channels, true, totals, false);
    assert(liveFirst["order"]["dev"][0].string() == "livetv" &&
           liveFirst["order"]["dev"][1].string() == "hdmi1");

    return 0;
}
