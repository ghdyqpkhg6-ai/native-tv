#pragma once

#include "core/json.hpp"
#include <string>
#include <vector>

/*
 * Fork: photographs sent to the TV from Aurelle, the fork's photo app on the phone and the computer.
 *
 * They join the wallpaper gallery (home_wallpapers.cpp) but are kept apart from it, in
 * home-wallpaper-uploads/aurelle with an index of their own: fork-tools/sync-wallpapers.ps1 replaces the
 * gallery's whole folder, and nothing sent from the app may touch the pictures that were there before.
 *
 * A photograph is four JPEGs the app has already made for the screen: fill (1920x1080), fit, blur and
 * thumb, as fork-tools/prepare-wallpapers.py makes them. Its id is "a" and the first eight hex digits of
 * the SHA-256 of the fill picture, so the same photograph sent twice stays one.
 */
namespace nativetv {
namespace service {

constexpr size_t kGalleryLimit = 200; // pictures in the gallery, whichever way they came

// "a" and eight hex digits.
bool sentPhotoId(const std::string &id);
// An id of either kind: the gallery's own ("g07") or a sent photograph's.
bool galleryPhotoId(const std::string &id);
// A picture's file by the name the client asks for, "<id>", "<id>-fit", "<id>-blur" or "<id>-thumb",
// below home-wallpaper-uploads; empty for any other name.
std::string galleryPhotoFile(const std::string &name);

struct JpegInfo {
    bool valid = false;
    unsigned width = 0, height = 0;
    bool metadata = false; // Exif, XMP, IPTC or a comment: where and when it was taken, and with what
};
JpegInfo jpegInfo(const std::string &bytes);

enum class GalleryResult { ok, badRequest, badPicture, metadata, incomplete, full, noSpace, ioError };

// The sent photographs, newest first, as the index has them: id, name, orientation, tone, fitW, fitH.
Json sentPhotos(const std::string &dataRoot);
bool sentPhotoHere(const std::string &dataRoot, const std::string &id);
// Of the index, or "" while there is none.
std::string sentPhotosRevision(const std::string &dataRoot);
struct GalleryCounts {
    size_t all = 0, sent = 0;
};
GalleryCounts galleryCounts(const Json &gallery);
// What the screen saver shows for the source that was chosen: photographs sent from Aurelle, else the whole
// gallery, else the live wallpaper, else "clock", the time on black.
std::string shownSaverSource(const std::string &chosen, const GalleryCounts &pictures, bool liveWallpapers);
// For the app: what the gallery holds and how much more fits.
Json galleryForApp(const std::string &dataRoot);

// One of the four pictures. It is not in the gallery until addSentPhoto names it.
GalleryResult saveSentPhotoPart(const std::string &dataRoot, const std::string &id, const std::string &part,
                                const std::string &bytes, std::string &error);
// {id, name, orientation, tone}: puts a photograph whose four pictures are here into the gallery. "replaces" names
// the one it takes the place of, which the caller removes once nothing refers to it any more.
GalleryResult addSentPhoto(const std::string &dataRoot, const Json &photo, std::string &error);
// Sent photographs only; any other id refuses the whole request.
GalleryResult removeSentPhotos(const std::string &dataRoot, const std::vector<std::string> &ids, std::string &error);

} // namespace service
} // namespace nativetv
