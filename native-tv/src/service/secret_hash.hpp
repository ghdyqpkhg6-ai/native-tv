#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace nativetv {
namespace service {

// What the admin PIN and the dashboard's password share to keep a secret as a salted slow hash.

std::string toHex(const uint8_t *bytes, size_t size);
bool fromHex(const std::string &text, std::vector<uint8_t> &bytes);
// From /dev/urandom; false when it cannot be read, and the caller makes no secret then.
bool randomBytes(uint8_t *bytes, size_t size);
// PBKDF2-HMAC-SHA256 for one 32-byte block, which is all a hash needs, as hex.
std::string stretchSecret(const std::string &secret, const std::vector<uint8_t> &salt,
                          unsigned iterations);
// In a time that does not depend on where two texts of one length differ.
bool sameSecret(const std::string &left, const std::string &right);
// Mode 0600, written beside the file and renamed over it: a power cut leaves the old or the new.
bool writeOwnerOnly(const std::string &path, const std::string &contents);

} // namespace service
} // namespace nativetv
