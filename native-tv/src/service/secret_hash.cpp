#include "service/secret_hash.hpp"
#include "core/sha256.hpp"
#include <algorithm>
#include <array>
#include <cerrno>
#include <cstdio>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace nativetv {
namespace service {
namespace {
typedef std::array<uint8_t, 32> Digest;

Digest hmacSha256(const std::string &key, const uint8_t *data, size_t size) {
    uint8_t block[64] = {0};
    if (key.size() > sizeof(block)) {
        crypto::Sha256 shortened;
        shortened.update(key.data(), key.size());
        const Digest digest = shortened.finish();
        std::copy(digest.begin(), digest.end(), block);
    } else {
        std::copy(key.begin(), key.end(), block);
    }
    uint8_t inner[64], outer[64];
    for (size_t index = 0; index < sizeof(block); ++index) {
        inner[index] = block[index] ^ 0x36;
        outer[index] = block[index] ^ 0x5c;
    }
    crypto::Sha256 first;
    first.update(inner, sizeof(inner));
    first.update(data, size);
    const Digest innerDigest = first.finish();
    crypto::Sha256 second;
    second.update(outer, sizeof(outer));
    second.update(innerDigest.data(), innerDigest.size());
    return second.finish();
}
} // namespace

std::string toHex(const uint8_t *bytes, size_t size) {
    static const char digits[] = "0123456789abcdef";
    std::string text;
    for (size_t index = 0; index < size; ++index) {
        text += digits[bytes[index] >> 4];
        text += digits[bytes[index] & 15];
    }
    return text;
}

bool fromHex(const std::string &text, std::vector<uint8_t> &bytes) {
    bytes.clear();
    if (text.size() % 2 != 0)
        return false;
    for (size_t index = 0; index < text.size(); index += 2) {
        int value = 0;
        for (size_t half = 0; half < 2; ++half) {
            const char c = text[index + half];
            const int digit = c >= '0' && c <= '9'   ? c - '0'
                              : c >= 'a' && c <= 'f' ? c - 'a' + 10
                                                     : -1;
            if (digit < 0)
                return false;
            value = value * 16 + digit;
        }
        bytes.push_back(static_cast<uint8_t>(value));
    }
    return true;
}

bool randomBytes(uint8_t *bytes, size_t size) {
    const int device = open("/dev/urandom", O_RDONLY | O_CLOEXEC);
    if (device < 0)
        return false;
    size_t done = 0;
    while (done < size) {
        const ssize_t count = read(device, bytes + done, size - done);
        if (count < 0 && errno == EINTR)
            continue;
        if (count <= 0)
            break;
        done += static_cast<size_t>(count);
    }
    close(device);
    return done == size;
}

std::string stretchSecret(const std::string &secret, const std::vector<uint8_t> &salt,
                          unsigned iterations) {
    std::vector<uint8_t> first(salt);
    const uint8_t blockOne[4] = {0, 0, 0, 1};
    first.insert(first.end(), blockOne, blockOne + 4);
    Digest round = hmacSha256(secret, first.data(), first.size());
    Digest result = round;
    for (unsigned index = 1; index < iterations; ++index) {
        round = hmacSha256(secret, round.data(), round.size());
        for (size_t byte = 0; byte < result.size(); ++byte)
            result[byte] ^= round[byte];
    }
    return toHex(result.data(), result.size());
}

bool sameSecret(const std::string &left, const std::string &right) {
    unsigned difference = static_cast<unsigned>(left.size() ^ right.size());
    for (size_t index = 0; index < left.size() && index < right.size(); ++index)
        difference |= static_cast<unsigned char>(left[index] ^ right[index]);
    return difference == 0;
}

bool writeOwnerOnly(const std::string &path, const std::string &contents) {
    const std::string temporary = path + ".tmp";
    const int descriptor = open(temporary.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (descriptor < 0)
        return false;
    bool ok = fchmod(descriptor, 0600) == 0; // a leftover file keeps the mode it had
    size_t done = 0;
    while (ok && done < contents.size()) {
        const ssize_t count = write(descriptor, contents.data() + done, contents.size() - done);
        if (count < 0 && errno == EINTR)
            continue;
        ok = count > 0;
        if (ok)
            done += static_cast<size_t>(count);
    }
    ok = ok && fsync(descriptor) == 0;
    close(descriptor);
    if (!ok || rename(temporary.c_str(), path.c_str()) != 0) {
        unlink(temporary.c_str());
        return false;
    }
    return true;
}

} // namespace service
} // namespace nativetv
