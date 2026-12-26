#pragma once

// A JSON value with System.Text.Json's behavior where the protocol can see it: JsonDocument.Parse defaults
// (strict RFC 8259, depth 64), JsonElement-style reads, and the default Utf8JsonWriter / JsonSerializer
// output (compact, `\uXXXX` for non-ASCII and HTML-sensitive characters, shortest round-trip numbers in
// .NET's "R" shape). Object members keep insertion order.
#include <cstdint>
#include <initializer_list>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Base/Exceptions.hpp"

namespace Base {

class JsonException : public Exception {
public:
    using Exception::Exception;
};

// A value holds only what its kind needs (text, items or members, in one union): tile grids make tens of thousands.
class Json {
public:
    enum class Kind : std::uint8_t { Null, False, True, Number, String, Array, Object };

    Json() : text_() {}
    Json(const Json& other);
    Json(Json&& other) noexcept;
    Json& operator=(Json other) noexcept;
    ~Json() { Destroy(); }
    Json(bool value) : kind_(value ? Kind::True : Kind::False), text_() {}
    Json(int value) : Json(static_cast<long long>(value)) {}
    Json(unsigned value) : Json(static_cast<unsigned long long>(value)) {}
    Json(long value) : Json(static_cast<long long>(value)) {}
    Json(unsigned long value) : Json(static_cast<unsigned long long>(value)) {}
    Json(long long value);
    Json(unsigned long long value);
    Json(double value);
    Json(float value);
    Json(const char* value) : kind_(Kind::String), text_(value) {}
    Json(std::string value) : kind_(Kind::String), text_(std::move(value)) {}
    Json(std::string_view value) : kind_(Kind::String), text_(value) {}

    static Json Array() { return Array(std::vector<Json>{}); }
    static Json Array(std::vector<Json> items);
    static Json Object();
    static Json Object(std::initializer_list<std::pair<std::string, Json>> members);
    // A number written exactly as given (it must be valid JSON number text).
    static Json RawNumber(std::string text);
    // A string written without escaping (Utf8JsonWriter.WriteBase64StringValue: the text must need none).
    static Json RawString(std::string text);
    // An array kept as its compact JSON text (which must be what writing its items would give): large grids that are
    // only written out. Items() parses it on first use, which is not safe against a concurrent reader.
    static Json RawArray(std::string text);

    // JsonDocument.Parse: throws JsonException.
    static Json Parse(std::string_view text);

    Kind kind() const { return kind_; }
    bool IsNull() const { return kind_ == Kind::Null; }
    bool IsObject() const { return kind_ == Kind::Object; }
    bool IsArray() const { return kind_ == Kind::Array; }
    bool IsString() const { return kind_ == Kind::String; }
    bool IsNumber() const { return kind_ == Kind::Number; }
    bool IsBool() const { return kind_ == Kind::True || kind_ == Kind::False; }

    // Building. Set replaces an existing member of the same name.
    Json& Set(std::string name, Json value);
    Json& Add(Json value);

    // JsonElement.TryGetProperty (the last duplicate wins); null when absent or when this is not an object.
    const Json* Find(std::string_view name) const;
    const Json& operator[](std::string_view name) const;  // throws KeyNotFoundException

    const std::string& GetString() const;  // throws InvalidOperationException unless a string
    bool GetBoolean() const;               // throws unless true/false
    std::optional<std::string> TryString() const { return IsString() ? std::optional<std::string>(text_) : std::nullopt; }
    // Integer reads accept only plain integer text in range, like Utf8Parser.
    std::optional<std::int64_t> TryInt64() const;
    std::optional<std::uint64_t> TryUInt64() const;
    std::optional<std::int32_t> TryInt32() const;
    std::optional<std::uint32_t> TryUInt32() const;
    std::optional<std::int16_t> TryInt16() const;
    std::optional<std::uint16_t> TryUInt16() const;
    std::optional<std::uint8_t> TryByte() const;
    std::optional<double> TryDouble() const;
    std::optional<float> TrySingle() const;
    // The number text or string value; empty for other kinds.
    const std::string& RawText() const;

    // Empty (and not to be added to) unless this is an array or object.
    const std::vector<Json>& Items() const;
    std::vector<Json>& Items() { return const_cast<std::vector<Json>&>(static_cast<const Json*>(this)->Items()); }
    const std::vector<std::pair<std::string, Json>>& Members() const;
    std::vector<std::pair<std::string, Json>>& Members() {
        return const_cast<std::vector<std::pair<std::string, Json>>&>(static_cast<const Json*>(this)->Members());
    }

    // Compact output, or two-space indented output like WriteIndented.
    std::string ToString(bool indented = false) const;
    void Write(std::string& out, bool indented = false) const;

    // The text of a JSON string literal for `value`.
    static void WriteString(std::string& out, std::string_view value);
    // .NET's shortest round-trip double / float text ("1E-05", "1.5", "1E+21").
    static std::string FormatDouble(double value);
    static std::string FormatSingle(float value);

private:
    enum class Held { Text, Items, Members };
    Held Holds() const {
        if (kind_ == Kind::Object) return Held::Members;
        return kind_ == Kind::Array && !raw_ ? Held::Items : Held::Text;
    }
    void Destroy() noexcept;
    void MoveFrom(Json& other) noexcept;
    void Materialize() const;
    void WriteValue(std::string& out, bool indented, int depth) const;

    Kind kind_ = Kind::Null;
    bool unescaped_ = false;
    bool raw_ = false;  // an array still held as text
    union {
        std::string text_;  // number text, string value or raw array
        std::vector<Json> items_;
        std::vector<std::pair<std::string, Json>> members_;
    };
};

}  // namespace Base
