#pragma once

// Force-included into every PS2 translation unit (ps2/build.sh): what newlib and this libstdc++ lack.
// The float conversions are for measuring memory on the target; they are not checked against .NET's.
// GCC 15.2 for the EE stops with an internal error on a count of leading zeros of 128 bits (std::format has one), so
// that one is written out here, before anything can instantiate it.
#include <bit>

namespace std {
template <>
constexpr int __countl_zero<unsigned __int128>(unsigned __int128 value) noexcept {
    const auto high = static_cast<unsigned long long>(value >> 64);
    return high ? __countl_zero(high) : 64 + __countl_zero(static_cast<unsigned long long>(value));
}
}  // namespace std

#include <charconv>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <format>
#include <malloc.h>
#include <mutex>
#include <string>
#include <sys/types.h>
#include <system_error>
#include <unistd.h>

#include "Base/FloatClass.hpp"

namespace std {

namespace ps2compat {

template <typename T>
from_chars_result Parse(const char* first, const char* last, T& value) {
    if (first == last || *first == '+' || *first == ' ' || (*first >= '\t' && *first <= '\r')) return {first, errc::invalid_argument};
    const std::string text(first, last);
    char* end = nullptr;
    errno = 0;
    const double parsed = std::strtod(text.c_str(), &end);
    if (end == text.c_str()) return {first, errc::invalid_argument};
    const char* stop = first + (end - text.c_str());
    if (errno == ERANGE || (Base::IsFinite(parsed) && !Base::IsFinite(static_cast<T>(parsed)))) return {stop, errc::result_out_of_range};
    value = static_cast<T>(parsed);
    return {stop, errc()};
}

inline to_chars_result Put(char* first, char* last, const char* text) {
    const auto length = std::strlen(text);
    if (length > static_cast<std::size_t>(last - first)) return {last, errc::value_too_large};
    std::memcpy(first, text, length);
    return {first + length, errc()};
}

// The shortest text that reads back as the same value.
template <typename T>
to_chars_result Shortest(char* first, char* last, T value, const char* pattern, int most) {
    char buffer[400];
    for (int precision = 0; precision <= most; precision++) {
        std::snprintf(buffer, sizeof buffer, pattern, precision, static_cast<double>(value));
        if (static_cast<T>(std::strtod(buffer, nullptr)) == value) break;
    }
    return Put(first, last, buffer);
}

}  // namespace ps2compat

inline from_chars_result from_chars(const char* first, const char* last, float& value) { return ps2compat::Parse(first, last, value); }
inline from_chars_result from_chars(const char* first, const char* last, double& value) { return ps2compat::Parse(first, last, value); }
inline from_chars_result from_chars(const char* first, const char* last, long double& value) { return ps2compat::Parse(first, last, value); }

#define PS2_TO_CHARS(T)                                                                                               \
    inline to_chars_result to_chars(char* first, char* last, T value, chars_format format) {                          \
        return format == chars_format::scientific ? ps2compat::Shortest(first, last, value, "%.*e", 17)              \
                                                  : ps2compat::Shortest(first, last, value, "%.*f", 60);             \
    }                                                                                                                 \
    inline to_chars_result to_chars(char* first, char* last, T value, chars_format format, int precision) {           \
        char buffer[400];                                                                                             \
        std::snprintf(buffer, sizeof buffer, format == chars_format::scientific ? "%.*e" : "%.*f", precision,        \
                      static_cast<double>(value));                                                                    \
        return ps2compat::Put(first, last, buffer);                                                                   \
    }                                                                                                                 \
    inline to_chars_result to_chars(char* first, char* last, T value) {                                               \
        return ps2compat::Shortest(first, last, value, "%.*g", 17);                                                   \
    }
PS2_TO_CHARS(float)
PS2_TO_CHARS(double)
#undef PS2_TO_CHARS

// Without float charconv the library leaves std::format of floats out; only "{}" is used.
template <>
struct formatter<float, char> {
    constexpr auto parse(format_parse_context& context) { return context.begin(); }
    auto format(float value, format_context& context) const {
        char buffer[64];
        const auto end = to_chars(buffer, buffer + sizeof buffer, value).ptr;
        return copy(buffer, end, context.out());
    }
};

}  // namespace std

// newlib declares pread but the EE libraries have none. The lock keeps the seek and the read together. One read of a few
// hundred KB from the host drive fails, so a caller gets at most 32 KB at a time and asks again for the rest.
inline ssize_t pread(int descriptor, void* buffer, std::size_t count, off_t offset) {
    static std::mutex lock;
    const std::lock_guard guard(lock);
    if (lseek(descriptor, offset, SEEK_SET) < 0) return -1;
    return read(descriptor, buffer, count < 32768 ? count : 32768);
}

inline struct mallinfo mallinfo2() { return mallinfo(); }
