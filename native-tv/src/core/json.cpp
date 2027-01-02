#include "core/json.hpp"
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <stdexcept>
#include <utility>

namespace nativetv {
namespace {
// json-c counts references with plain integers unless it was built with threading
// (the usual build is not), and keeps scratch buffers inside its objects. An answer
// cached for the next request is copied, read and dropped by several request
// threads at once, which corrupted the heap on a TV ("double free detected"). Every
// access to a json-c object takes this one lock; recursive, as the accessors call each other.
// Never destroyed: a static Json (the HA discovery templates) is released at exit after a
// function-local mutex first used later would be gone, and locking it then aborts on macOS.
std::recursive_mutex &objectLock() {
    static std::recursive_mutex *const lock = new std::recursive_mutex;
    return *lock;
}

// json-c 0.18's strict mode rejects valid strings: its control-character test (`c <= 0x1f`) runs
// on a signed char, so on x86 every byte of a UTF-8 character fails it, and it runs on what an
// escape decodes to, so "\n" and "\u00e9" fail on every CPU. With that version the grammar is
// checked here, as strict mode checks it (RFC 8259, no trailing text, json-c's number ranges), and
// json-c parses in its default mode. Older versions (the TV's) keep json-c's own strict mode.
#if defined(JSON_C_VERSION_NUM) && JSON_C_VERSION_NUM >= ((0 << 16) | (18 << 8))
constexpr bool kOwnStrictCheck = true;
#else
constexpr bool kOwnStrictCheck = false;
#endif
class StrictGrammar {
  public:
    explicit StrictGrammar(const std::string &text) : at_(text.c_str()), end_(at_ + text.size()) {}
    bool valid() {
        space();
        if (!value(0))
            return false;
        space();
        return at_ == end_;
    }

  private:
    const char *at_;
    const char *end_;
    // Only guards the recursion: json-c still enforces its own depth (json_tokener_new_ex(48)).
    static constexpr int kDepth = 64;

    void space() {
        while (at_ < end_ && (*at_ == ' ' || *at_ == '\t' || *at_ == '\n' || *at_ == '\r'))
            ++at_;
    }
    bool literal(const char *word) {
        size_t size = std::strlen(word);
        if (static_cast<size_t>(end_ - at_) < size || std::strncmp(at_, word, size) != 0)
            return false;
        at_ += size;
        return true;
    }
    static bool hex(char c) {
        return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
    }
    bool string() {
        ++at_; // the opening quote
        while (at_ < end_) {
            unsigned char c = static_cast<unsigned char>(*at_++);
            if (c == '"')
                return true;
            if (c < 0x20)
                return false;
            if (c != '\\')
                continue;
            if (at_ >= end_)
                return false;
            char escape = *at_++;
            if (escape == 'u') {
                for (int i = 0; i < 4; ++i)
                    if (at_ >= end_ || !hex(*at_++))
                        return false;
            } else if (!std::strchr("\"\\/bfnrt", escape) || escape == '\0') {
                return false;
            }
        }
        return false;
    }
    bool digits() {
        const char *start = at_;
        while (at_ < end_ && *at_ >= '0' && *at_ <= '9')
            ++at_;
        return at_ > start;
    }
    bool number() {
        const char *start = at_;
        if (*at_ == '-')
            ++at_;
        if (at_ < end_ && *at_ == '0')
            ++at_;
        else if (!digits())
            return false;
        bool integer = true;
        if (at_ < end_ && *at_ == '.') {
            ++at_;
            integer = false;
            if (!digits())
                return false;
        }
        if (at_ < end_ && (*at_ == 'e' || *at_ == 'E')) {
            ++at_;
            integer = false;
            if (at_ < end_ && (*at_ == '+' || *at_ == '-'))
                ++at_;
            if (!digits())
                return false;
        }
        // json-c's strict ranges: a negative integer within int64, any other within uint64, and a
        // double that neither overflows nor underflows.
        std::string token(start, at_);
        errno = 0;
        if (integer && token[0] == '-')
            std::strtoll(token.c_str(), nullptr, 10);
        else if (integer)
            std::strtoull(token.c_str(), nullptr, 10);
        else
            std::strtod(token.c_str(), nullptr);
        return errno != ERANGE;
    }
    bool value(int depth) {
        if (at_ >= end_)
            return false;
        switch (*at_) {
        case '{':
            return container(depth, '}', true);
        case '[':
            return container(depth, ']', false);
        case '"':
            return string();
        case 't':
            return literal("true");
        case 'f':
            return literal("false");
        case 'n':
            return literal("null");
        default:
            return (*at_ == '-' || (*at_ >= '0' && *at_ <= '9')) && number();
        }
    }
    bool container(int depth, char close, bool keyed) {
        if (depth + 1 >= kDepth)
            return false;
        ++at_;
        space();
        if (at_ < end_ && *at_ == close) {
            ++at_;
            return true;
        }
        while (true) {
            if (keyed) {
                if (at_ >= end_ || *at_ != '"' || !string())
                    return false;
                space();
                if (at_ >= end_ || *at_++ != ':')
                    return false;
                space();
            }
            if (!value(depth + 1))
                return false;
            space();
            if (at_ >= end_)
                return false;
            char next = *at_++;
            if (next == close)
                return true;
            if (next != ',')
                return false;
            space();
        }
    }
};
} // namespace

Json::Json() : value_(nullptr) {}
Json::Json(json_object *value, bool retain) : value_(value) {
    if (retain && value_) {
        std::lock_guard<std::recursive_mutex> lock(objectLock());
        json_object_get(value_);
    }
}
Json::Json(const Json &other) : Json(other.value_) {}
Json::Json(Json &&other) noexcept : value_(other.value_) {
    other.value_ = nullptr;
}
Json &Json::operator=(Json other) {
    std::swap(value_, other.value_);
    return *this;
}
Json::~Json() {
    if (value_) {
        std::lock_guard<std::recursive_mutex> lock(objectLock());
        json_object_put(value_);
    }
}
Json Json::parse(const std::string &text) {
    if (text.empty() || text.size() > 8 * 1024 * 1024)
        return Json();
    json_tokener *tokener = json_tokener_new_ex(48);
    if (!tokener)
        return Json();
    if (kOwnStrictCheck && !StrictGrammar(text).valid()) {
        json_tokener_free(tokener);
        return Json();
    }
    json_tokener_set_flags(tokener, kOwnStrictCheck ? 0 : JSON_TOKENER_STRICT);
    json_object *object =
        json_tokener_parse_ex(tokener, text.c_str(), static_cast<int>(text.size()) + 1);
    size_t parsed = json_tokener_get_parse_end(tokener);
    while (parsed < text.size() &&
           (text[parsed] == ' ' || text[parsed] == '\t' ||
            text[parsed] == '\n' || text[parsed] == '\r'))
        ++parsed;
    bool ok = json_tokener_get_error(tokener) == json_tokener_success && parsed == text.size();
    json_tokener_free(tokener);
    if (!ok) {
        if (object)
            json_object_put(object);
        return Json();
    }
    return Json(object, false);
}
Json Json::object() {
    return Json(json_object_new_object(), false);
}
Json Json::array() {
    return Json(json_object_new_array(), false);
}
Json Json::text(const std::string &value) {
    return Json(json_object_new_string_len(value.data(), static_cast<int>(value.size())), false);
}
Json Json::numeric(double value) {
    return Json(json_object_new_double(value), false);
}
Json Json::integer(long long value) {
    return Json(json_object_new_int64(static_cast<int64_t>(value)), false);
}
Json Json::flag(bool value) {
    return Json(json_object_new_boolean(value), false);
}
Json Json::operator[](const std::string &key) const {
    std::lock_guard<std::recursive_mutex> lock(objectLock());
    if (!isObject())
        return Json();
    json_object *result = nullptr;
    return json_object_object_get_ex(value_, key.c_str(), &result) ? Json(result) : Json();
}
Json Json::operator[](size_t index) const {
    std::lock_guard<std::recursive_mutex> lock(objectLock());
    return isArray() && index < size() ? Json(json_object_array_get_idx(value_, index)) : Json();
}
bool Json::has(const std::string &key) const {
    std::lock_guard<std::recursive_mutex> lock(objectLock());
    if (!isObject())
        return false;
    json_object *ignored = nullptr;
    return json_object_object_get_ex(value_, key.c_str(), &ignored);
}
bool Json::valid() const {
    std::lock_guard<std::recursive_mutex> lock(objectLock());
    return value_ != nullptr;
}
bool Json::isArray() const {
    std::lock_guard<std::recursive_mutex> lock(objectLock());
    return value_ && json_object_get_type(value_) == json_type_array;
}
bool Json::isObject() const {
    std::lock_guard<std::recursive_mutex> lock(objectLock());
    return value_ && json_object_get_type(value_) == json_type_object;
}
bool Json::isBoolean() const {
    std::lock_guard<std::recursive_mutex> lock(objectLock());
    return value_ && json_object_get_type(value_) == json_type_boolean;
}
bool Json::isNumber() const {
    std::lock_guard<std::recursive_mutex> lock(objectLock());
    if (!value_)
        return false;
    json_type type = json_object_get_type(value_);
    return type == json_type_int || type == json_type_double;
}
bool Json::isString() const {
    std::lock_guard<std::recursive_mutex> lock(objectLock());
    return value_ && json_object_get_type(value_) == json_type_string;
}
bool Json::boolean(bool fallback) const {
    std::lock_guard<std::recursive_mutex> lock(objectLock());
    return value_ ? json_object_get_boolean(value_) != 0 : fallback;
}
double Json::number(double fallback) const {
    std::lock_guard<std::recursive_mutex> lock(objectLock());
    return value_ ? json_object_get_double(value_) : fallback;
}
std::string Json::string(const std::string &fallback) const {
    std::lock_guard<std::recursive_mutex> lock(objectLock());
    if (json_object_is_type(value_, json_type_double)) {
        // A whole number reads as one: json-c writes numeric(1) as "1.0".
        const double number = json_object_get_double(value_);
        if (std::fabs(number) < 1e15 && number == std::floor(number))
            return compactNumber(number);
    }
    return value_ ? json_object_get_string(value_) : fallback;
}
std::string Json::dump(bool escapeSlashes) const {
    // json-c writes the text into a buffer kept inside the object: dumps take turns.
    std::lock_guard<std::recursive_mutex> lock(objectLock());
    int flags = JSON_C_TO_STRING_PLAIN;
    if (!escapeSlashes)
        flags |= JSON_C_TO_STRING_NOSLASHESCAPE;
    return value_ ? json_object_to_json_string_ext(value_, flags) : "null";
}
size_t Json::size() const {
    std::lock_guard<std::recursive_mutex> lock(objectLock());
    return isArray() ? json_object_array_length(value_) : 0;
}
std::vector<std::string> Json::keys() const {
    std::lock_guard<std::recursive_mutex> lock(objectLock());
    std::vector<std::string> result;
    if (!isObject())
        return result;
    json_object_object_foreach(value_, key, item) {
        (void)item;
        result.push_back(key);
    }
    return result;
}
std::vector<Json> Json::items() const {
    std::vector<Json> result;
    for (size_t i = 0; i < size(); ++i)
        result.push_back((*this)[i]);
    return result;
}
void Json::set(const std::string &key, const Json &value) {
    std::lock_guard<std::recursive_mutex> lock(objectLock());
    if (isObject())
        json_object_object_add(value_, key.c_str(),
                               value.value_ ? json_object_get(value.value_) : nullptr);
}
void Json::add(const Json &value) {
    std::lock_guard<std::recursive_mutex> lock(objectLock());
    if (isArray())
        json_object_array_add(value_, value.value_ ? json_object_get(value.value_) : nullptr);
}
std::string encode(const std::string &text) {
    const char hex[] = "0123456789ABCDEF";
    std::string result;
    for (unsigned char c : text) {
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
            c == '-' || c == '_' || c == '.' || c == '~')
            result += c;
        else {
            result += '%';
            result += hex[c >> 4];
            result += hex[c & 15];
        }
    }
    return result;
}
std::string compactNumber(double number, int precision) {
    char text[64];
    std::snprintf(text, sizeof(text), "%.*f", precision, number);
    return text;
}
} // namespace nativetv
