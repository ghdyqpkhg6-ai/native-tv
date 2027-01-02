#pragma once

#include "core/json.hpp"
#include "daemon/json_file.hpp"
#include <mutex>
#include <string>

namespace nativetv {
namespace daemon {

/*
 * The apps, the inputs and the TV's model as the TV last gave them, kept in home-last.json. For
 * half a minute after power-on the TV's answers queue behind everything the server asks at start
 * (10 to 30 s on a NANO81), and Home would be empty that long. It shows these at once instead, and
 * the TV's own answer replaces them as soon as it is there.
 *
 * Written only when something in it changed, so a start writes nothing. Safe from any thread: the
 * lists are held as text, as two threads may not share one json-c object.
 */
class HomeLastAnswer {
  public:
    explicit HomeLastAnswer(std::string path);

    // Not an array while none was kept.
    Json apps();
    Json devices();
    // Empty while none was kept.
    std::string model();

    void keepApps(const Json &apps);
    void keepDevices(const Json &devices);
    void keepModel(const std::string &model);

  private:
    void load();
    void keep(std::string &held, const std::string &value);

    JsonFile file_;
    std::mutex mutex_;
    bool loaded_ = false;
    std::string apps_, devices_, model_;
};
} // namespace daemon
} // namespace nativetv
