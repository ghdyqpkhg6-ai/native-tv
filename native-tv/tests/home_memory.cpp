#include "platform/home_memory.hpp"
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <dirent.h>
#include <fstream>
#include <iterator>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

using namespace nativetv;

namespace {
std::vector<std::string> asked;
const HomeMemory::Ask ask = [](const std::string &asset) {
    asked.push_back(asset);
    return true;
};
std::vector<std::pair<std::string, std::string>> given(HomeMemory &memory) {
    std::vector<std::pair<std::string, std::string>> result;
    memory.give([&](const std::string &asset, std::string bytes) { result.emplace_back(asset, std::move(bytes)); });
    return result;
}
size_t files(const std::string &folder) {
    DIR *entries = opendir(folder.c_str());
    size_t count = 0;
    while (entries && readdir(entries))
        ++count;
    if (entries)
        closedir(entries);
    return count < 2 ? 0 : count - 2;
}
void writeAll(HomeMemory &memory) {
    for (int i = 0; i < 200; ++i)
        memory.writeOne();
}
} // namespace

int main() {
    char pattern[] = "/tmp/nativetv-home-memory-XXXXXX";
    const std::string root = mkdtemp(pattern);
    assert(mkdir((root + "/native").c_str(), 0755) == 0);
    const std::string config = root + "/native/client-config.json", folder = homeMemoryFolder(config),
                      data = homeMemoryDataRoot(config);
    assert(folder == root + "/native/client-home");
    const Json answer = Json::parse("{\"ok\":true,\"layout\":{\"wallpaper\":\"g01\"},\"apps\":[{\"id\":\"one\"}]}");

    {   // The first start: nothing is kept, pictures wait for the server instead of failing.
        HomeMemory memory(folder, data);
        assert(!memory.catalogue().valid());
        assert(memory.want("app:one", ask) && memory.want("tmdb:w500:/x.jpg", ask));
        assert(asked.empty() && given(memory).empty());
        memory.answered(ask);
        assert(asked.size() == 2);
        memory.answered(ask);
        assert(asked.size() == 2); // once
        assert(memory.want("app:two", ask) && asked.size() == 3);
        memory.keepCatalogue(answer);
        assert(!memory.keepPicture("app:one", "icon one") && !memory.keepPicture("app:two", "icon two"));
        assert(!memory.keepPicture("tmdb:w500:/x.jpg", "a film") && !memory.keepPicture("app:big", std::string(300000, 'x')));
        assert(files(folder) == 0); // written when nothing is drawn
        memory.keepCatalogue(Json::parse("{\"ok\":false}")); // not an answer to keep
        writeAll(memory);
        assert(files(folder) == 3);
    }
    {   // The next one opens with them, and the wallpaper comes from the server's own folder.
        mkdir((root + "/home-wallpaper-uploads").c_str(), 0755);
        mkdir((root + "/home-wallpaper-uploads/gallery").c_str(), 0755);
        std::ofstream(root + "/home-wallpaper-uploads/gallery/g01-fit.jpg") << "no jpeg";
        std::ifstream fixture(NATIVETV_FIXTURES "/tv/home-wallpaper.jpg", std::ios::binary);
        const std::string jpeg((std::istreambuf_iterator<char>(fixture)), std::istreambuf_iterator<char>());
        std::ofstream(root + "/home-wallpaper-uploads/gallery/g01.jpg", std::ios::binary) << jpeg;
        asked.clear();
        HomeMemory memory(folder, data);
        assert(memory.catalogue().dump() == answer.dump());
        for (const char *asset : {"app:one", "app:two", "app:three", "wallpaper:g01@0123", "wallpaper:../../x@1"})
            assert(memory.want(asset, ask));
        const auto pictures = given(memory);
        assert(pictures.size() == 3 && asked.empty());
        assert(pictures[0].first == "app:one" && pictures[0].second == "icon one");
        assert(pictures[2].first == "wallpaper:g01@0123" && pictures[2].second == jpeg);
        assert(given(memory).empty()); // each once
        memory.answered(ask);
        assert(asked.size() == 5); // all of them are asked for all the same
        assert(!memory.keepPicture("app:one", "icon one")); // as it was
        assert(memory.keepPicture("app:two", "another icon")); // changed meanwhile: to be shown
        writeAll(memory);
    }
    {
        HomeMemory memory(folder, data);
        assert(memory.want("app:two", ask) && given(memory)[0].second == "another icon");
    }
    {   // A file cut short by the plug is no answer.
        std::ofstream(folder + "/catalogue.json", std::ios::trunc) << "{\"layout\":{\"wall";
        assert(!HomeMemory(folder, data).catalogue().valid());
    }
    {   // Icons of apps long gone do not pile up.
        for (int i = 0; i < 120; ++i)
            std::ofstream(folder + "/old" + std::to_string(i)) << "x";
        HomeMemory memory(folder, data);
        assert(files(folder) == 0);
    }
    {   // A bounded run keeps nothing and remembers nothing.
        asked.clear();
        HomeMemory memory("", data);
        assert(memory.want("app:one", ask) && asked.size() == 1 && given(memory).empty());
        memory.keepCatalogue(answer);
        assert(!memory.keepPicture("app:one", "x") && !memory.catalogue().valid());
        writeAll(memory);
    }
    assert(std::system(("rm -rf '" + root + "'").c_str()) == 0);
    std::puts("Home's memory: first start, next start, changed icon, cut file and bounds passed");
}
