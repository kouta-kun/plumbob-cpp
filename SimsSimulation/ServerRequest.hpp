#pragma once

// The JsonElement reads the server's request handling uses, with their exceptions.
#include <cstdint>
#include <string>

#include "Base/Exceptions.hpp"
#include "Base/Json.hpp"

namespace SimsSimulation::Request {

// JsonElement.GetProperty.
inline const Base::Json& Required(const Base::Json& request, const char* name) {
    if (!request.IsObject()) throw Base::InvalidOperationException("The requested operation requires an element of type 'Object'.");
    return request[name];
}

inline std::int64_t Int64(const Base::Json& value) {
    if (!value.IsNumber()) throw Base::InvalidOperationException("The requested operation requires an element of type 'Number'.");
    const auto number = value.TryInt64();
    if (!number) throw Base::FormatException("One of the identified items was in an invalid format.");
    return *number;
}

inline std::int32_t Int32(const Base::Json& value) {
    const auto number = Int64(value);
    if (number < INT32_MIN || number > INT32_MAX) throw Base::FormatException("One of the identified items was in an invalid format.");
    return static_cast<std::int32_t>(number);
}

inline std::int16_t Int16(const Base::Json& value) {
    const auto number = Int64(value);
    if (number < INT16_MIN || number > INT16_MAX) throw Base::FormatException("One of the identified items was in an invalid format.");
    return static_cast<std::int16_t>(number);
}

inline float Single(const Base::Json& value) {
    if (!value.IsNumber()) throw Base::InvalidOperationException("The requested operation requires an element of type 'Number'.");
    const auto number = value.TrySingle();
    if (!number) throw Base::FormatException("One of the identified items was in an invalid format.");
    return *number;
}

// JsonElement.ToString().
inline std::string ToText(const Base::Json& value) {
    switch (value.kind()) {
        case Base::Json::Kind::Null: return "";
        case Base::Json::Kind::True: return "True";
        case Base::Json::Kind::False: return "False";
        case Base::Json::Kind::String: return value.GetString();
        case Base::Json::Kind::Number: return value.RawText();
        default: return value.ToString();
    }
}

// RuntimeInformation.ProcessArchitecture.
inline const char* Architecture() {
#if defined(__x86_64__) || defined(_M_X64)
    return "X64";
#elif defined(__aarch64__) || defined(_M_ARM64)
    return "Arm64";
#elif defined(__powerpc64__)
    return "Ppc64le";
#else
    return "X86";
#endif
}

}  // namespace SimsSimulation::Request
