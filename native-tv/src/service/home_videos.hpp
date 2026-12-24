#pragma once
// Fork: Home's live wallpapers: video files in <dataRoot>/home-videos, or in a "NativeTV" folder at
// the top of a USB drive plugged into the TV, chosen per profile in the
// Home layout ("liveWallpaper") and played under Home by the TV's own media pipeline
// (daemon/home_video_player.hpp), so the decoding is the TV's hardware decoder's.
//
// A file may come with a "<name>.credit" text file whose first line is shown on Home while the
// video plays: artwork shared on condition of attribution says whose it is.
#include "core/json.hpp"
#include <string>

namespace nativetv {
namespace service {

// Whether the TV has live wallpapers at all: "liveWallpapers": {"enabled": true} in config.json, off
// by default. Off, Home lists no videos or songs and plays none, so its menu has no rows for them and
// the still wallpaper shows, and the live wallpaper screen saver never starts; the files and each
// profile's choice stay for when it is on again.
bool liveWallpapersOn(const Json &config);

// A file name Home may play: letters, digits, '.', '_', '-' and spaces, no leading dot, a video
// extension (.mp4, .m4v, .mov, .mkv, .webm, .ts), at most 120 bytes.
bool homeVideoName(const std::string &name);
// A video's id: a file name of home-videos, or "usb/<device>/<file name>" for one on a USB drive
// ("usb/sda1/aurora.mp4"), the device as the TV names its partition.
bool homeVideoId(const std::string &id);
// [{"id": "black-hole.mp4", "title": "black hole", "credit": "..."}]: the TV's own, sorted by name,
// then each USB drive's ("aurora (USB)"). A drive's videos are listed while it is plugged in.
Json homeVideoList(const std::string &dataRoot);
// The file's full path when `id` is one of the listed videos, else empty (a drive unplugged).
std::string homeVideoPath(const std::string &dataRoot, const std::string &id);
// What plays for the choice `id`: its file, or, for a USB drive's video while the drive is
// unplugged, the first of the TV's own videos; empty when neither is there.
std::string homeVideoPlayPath(const std::string &dataRoot, const std::string &id);

// Fork: songs that may play over a live wallpaper ("liveMusic" in the Home layout), from
// <dataRoot>/home-music or a USB drive's NativeTV folder (.mp3, .m4a, .aac, .wav, .flac, .ogg,
// .opus), named and listed as the videos are. The owner adds their own.
bool homeMusicId(const std::string &id);
Json homeMusicList(const std::string &dataRoot);
// The song's full path when `id` is one of the listed songs, else empty (a drive unplugged).
std::string homeMusicPath(const std::string &dataRoot, const std::string &id);

} // namespace service
} // namespace nativetv
