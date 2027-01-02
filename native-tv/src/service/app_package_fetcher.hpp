#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>

namespace nativetv {
namespace service {

using AppPackageDownloadSink = std::function<bool(const char *, size_t)>;
using AppPackageDownloadCancelled = std::function<bool()>;
struct AppPackageDownloadFailure {
    std::string message;
    bool offline = false;
    bool timedOut = false;
};
using AppPackageDownload = std::function<bool(
    const std::string &, const std::string &, const std::string &, uint64_t,
    const AppPackageDownloadSink &, long &, AppPackageDownloadFailure &,
    const AppPackageDownloadCancelled &)>;

class AppPackageFetcher {
  public:
    static bool download(const std::string &url, const std::string &userAgent,
                         const std::string &ipPreference, uint64_t maximumBytes,
                         const AppPackageDownloadSink &sink,
                         long &httpStatus, AppPackageDownloadFailure &failure,
                         const AppPackageDownloadCancelled &cancelled = {});
    // For Native Tv's own update, whose package is installed as root: only https is
    // fetched (http only to this computer, for the tests), a redirect may not leave
    // https, and at most five are followed.
    static bool downloadHttps(const std::string &url, const std::string &userAgent,
                              const std::string &ipPreference, uint64_t maximumBytes,
                              const AppPackageDownloadSink &sink,
                              long &httpStatus, AppPackageDownloadFailure &failure,
                              const AppPackageDownloadCancelled &cancelled = {});
    // Root certificates a download that fails its certificate check is tried once more
    // with, for a TV whose own list is too old. Set once at start.
    static void setFallbackRoots(const std::string &pemPath);
    static bool validUrl(const std::string &url, std::string &error);
};

} // namespace service
} // namespace nativetv
