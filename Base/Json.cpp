#include "Base/FloatClass.hpp"
#include "Base/Json.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdlib>
#include <memory>

namespace Base {

namespace {

constexpr int MaxDepth = 64;

// Shortest digits and decimal exponent for a finite non-zero positive value, via to_chars.
template <typename T>
std::string FormatShortest(T value) {
    if (value == 0) return std::signbit(value) ? "-0" : "0";
    if (!Base::IsFinite(value)) throw ArgumentException("JSON cannot represent a non-finite number");
    char buffer[64];
    const bool negative = value < 0;
    const auto result = std::to_chars(buffer, buffer + sizeof buffer, negative ? -value : value, std::chars_format::scientific);
    std::string scientific(buffer, result.ptr);
    // d[.ddd]e[+-]XX
    const auto e = scientific.find('e');
    std::string digits = scientific.substr(0, e);
    const int exponent = std::atoi(scientific.c_str() + e + 1);
    digits.erase(std::remove(digits.begin(), digits.end(), '.'), digits.end());
    std::string out = negative ? "-" : "";
    const int count = static_cast<int>(digits.size());
    if (exponent >= 15 || exponent < -4) {
        out += digits[0];
        if (count > 1) out += "." + digits.substr(1);
        out += exponent < 0 ? "E-" : "E+";
        const int magnitude = std::abs(exponent);
        if (magnitude < 10) out += '0';
        out += std::to_string(magnitude);
    } else if (exponent < 0) {
        out += "0." + std::string(static_cast<std::size_t>(-exponent - 1), '0') + digits;
    } else if (count <= exponent + 1) {
        out += digits + std::string(static_cast<std::size_t>(exponent + 1 - count), '0');
    } else {
        out += digits.substr(0, static_cast<std::size_t>(exponent + 1)) + "." + digits.substr(static_cast<std::size_t>(exponent + 1));
    }
    return out;
}

void AppendUtf16Escape(std::string& out, unsigned unit) {
    static constexpr char hex[] = "0123456789ABCDEF";
    out += "\\u";
    out += hex[(unit >> 12) & 0xf];
    out += hex[(unit >> 8) & 0xf];
    out += hex[(unit >> 4) & 0xf];
    out += hex[unit & 0xf];
}

void AppendUtf8(std::string& out, char32_t code) {
    if (code < 0x80) {
        out += static_cast<char>(code);
    } else if (code < 0x800) {
        out += static_cast<char>(0xC0 | (code >> 6));
        out += static_cast<char>(0x80 | (code & 0x3F));
    } else if (code < 0x10000) {
        out += static_cast<char>(0xE0 | (code >> 12));
        out += static_cast<char>(0x80 | ((code >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (code & 0x3F));
    } else {
        out += static_cast<char>(0xF0 | (code >> 18));
        out += static_cast<char>(0x80 | ((code >> 12) & 0x3F));
        out += static_cast<char>(0x80 | ((code >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (code & 0x3F));
    }
}

class Parser {
public:
    explicit Parser(std::string_view text) : text_(text) {}

    Json Run() {
        SkipSpace();
        Json value = ParseValue(0);
        SkipSpace();
        if (position_ != text_.size()) Fail("Expected end of data");
        return value;
    }

private:
    [[noreturn]] void Fail(const std::string& message) const {
        throw JsonException(message + " at byte " + std::to_string(position_));
    }

    void SkipSpace() {
        while (position_ < text_.size()) {
            const char c = text_[position_];
            if (c != ' ' && c != '\t' && c != '\n' && c != '\r') break;
            position_++;
        }
    }

    bool Consume(std::string_view word) {
        if (text_.substr(position_, word.size()) != word) return false;
        position_ += word.size();
        return true;
    }

    Json ParseValue(int depth) {
        if (position_ >= text_.size()) Fail("Unexpected end of data");
        const char c = text_[position_];
        switch (c) {
            case '{': return ParseObject(depth);
            case '[': return ParseArray(depth);
            case '"': return Json(ParseString());
            case 't':
                if (!Consume("true")) Fail("Invalid literal");
                return Json(true);
            case 'f':
                if (!Consume("false")) Fail("Invalid literal");
                return Json(false);
            case 'n':
                if (!Consume("null")) Fail("Invalid literal");
                return Json();
            default:
                if (c == '-' || (c >= '0' && c <= '9')) return ParseNumber();
                Fail("Invalid value start");
        }
    }

    Json ParseObject(int depth) {
        if (depth >= MaxDepth) Fail("Maximum depth exceeded");
        position_++;
        Json object = Json::Object();
        SkipSpace();
        if (position_ < text_.size() && text_[position_] == '}') {
            position_++;
            return object;
        }
        for (;;) {
            SkipSpace();
            if (position_ >= text_.size() || text_[position_] != '"') Fail("Expected property name");
            std::string name = ParseString();
            SkipSpace();
            if (position_ >= text_.size() || text_[position_] != ':') Fail("Expected ':'");
            position_++;
            SkipSpace();
            Json value = ParseValue(depth + 1);
            // Duplicates are kept in order; Find returns the last one.
            object.Members().emplace_back(std::move(name), std::move(value));
            SkipSpace();
            if (position_ >= text_.size()) Fail("Unexpected end of data");
            if (text_[position_] == ',') {
                position_++;
                continue;
            }
            if (text_[position_] == '}') {
                position_++;
                return object;
            }
            Fail("Expected ',' or '}'");
        }
    }

    Json ParseArray(int depth) {
        if (depth >= MaxDepth) Fail("Maximum depth exceeded");
        position_++;
        Json array = Json::Array();
        SkipSpace();
        if (position_ < text_.size() && text_[position_] == ']') {
            position_++;
            return array;
        }
        for (;;) {
            SkipSpace();
            array.Items().push_back(ParseValue(depth + 1));
            SkipSpace();
            if (position_ >= text_.size()) Fail("Unexpected end of data");
            if (text_[position_] == ',') {
                position_++;
                continue;
            }
            if (text_[position_] == ']') {
                position_++;
                return array;
            }
            Fail("Expected ',' or ']'");
        }
    }

    unsigned ParseHex4() {
        if (position_ + 4 > text_.size()) Fail("Invalid escape");
        unsigned value = 0;
        for (int i = 0; i < 4; i++) {
            const char c = text_[position_++];
            value <<= 4;
            if (c >= '0' && c <= '9') value |= static_cast<unsigned>(c - '0');
            else if (c >= 'a' && c <= 'f') value |= static_cast<unsigned>(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') value |= static_cast<unsigned>(c - 'A' + 10);
            else Fail("Invalid escape");
        }
        return value;
    }

    std::string ParseString() {
        position_++;  // opening quote
        std::string out;
        for (;;) {
            if (position_ >= text_.size()) Fail("Unterminated string");
            const unsigned char c = static_cast<unsigned char>(text_[position_++]);
            if (c == '"') return out;
            if (c < 0x20) Fail("Invalid control character in string");
            if (c != '\\') {
                out += static_cast<char>(c);
                continue;
            }
            if (position_ >= text_.size()) Fail("Unterminated string");
            const char escape = text_[position_++];
            switch (escape) {
                case '"': out += '"'; break;
                case '\\': out += '\\'; break;
                case '/': out += '/'; break;
                case 'b': out += '\b'; break;
                case 'f': out += '\f'; break;
                case 'n': out += '\n'; break;
                case 'r': out += '\r'; break;
                case 't': out += '\t'; break;
                case 'u': {
                    unsigned unit = ParseHex4();
                    char32_t code = unit;
                    if (unit >= 0xD800 && unit <= 0xDBFF) {
                        if (text_.substr(position_, 2) == "\\u") {
                            position_ += 2;
                            const unsigned low = ParseHex4();
                            if (low >= 0xDC00 && low <= 0xDFFF) code = 0x10000 + ((unit - 0xD800) << 10) + (low - 0xDC00);
                            else Fail("Invalid surrogate pair");
                        } else {
                            Fail("Invalid surrogate pair");
                        }
                    } else if (unit >= 0xDC00 && unit <= 0xDFFF) {
                        Fail("Invalid surrogate pair");
                    }
                    AppendUtf8(out, code);
                    break;
                }
                default: Fail("Invalid escape");
            }
        }
    }

    Json ParseNumber() {
        const std::size_t start = position_;
        if (text_[position_] == '-') position_++;
        if (position_ >= text_.size()) Fail("Invalid number");
        if (text_[position_] == '0') {
            position_++;
        } else if (text_[position_] >= '1' && text_[position_] <= '9') {
            while (position_ < text_.size() && text_[position_] >= '0' && text_[position_] <= '9') position_++;
        } else {
            Fail("Invalid number");
        }
        if (position_ < text_.size() && text_[position_] == '.') {
            position_++;
            const std::size_t digits = position_;
            while (position_ < text_.size() && text_[position_] >= '0' && text_[position_] <= '9') position_++;
            if (position_ == digits) Fail("Invalid number");
        }
        if (position_ < text_.size() && (text_[position_] == 'e' || text_[position_] == 'E')) {
            position_++;
            if (position_ < text_.size() && (text_[position_] == '+' || text_[position_] == '-')) position_++;
            const std::size_t digits = position_;
            while (position_ < text_.size() && text_[position_] >= '0' && text_[position_] <= '9') position_++;
            if (position_ == digits) Fail("Invalid number");
        }
        return Json::RawNumber(std::string(text_.substr(start, position_ - start)));
    }

    std::string_view text_;
    std::size_t position_ = 0;
};

template <typename T>
std::optional<T> ParseInteger(const std::string& text) {
    T value{};
    const auto result = std::from_chars(text.data(), text.data() + text.size(), value);
    if (result.ec != std::errc() || result.ptr != text.data() + text.size()) return std::nullopt;
    return value;
}

}  // namespace

Json::Json(const Json& other) : kind_(other.kind_), unescaped_(other.unescaped_), raw_(other.raw_) {
    switch (other.Holds()) {
        case Held::Text: new (&text_) std::string(other.text_); break;
        case Held::Items: new (&items_) std::vector<Json>(other.items_); break;
        case Held::Members: new (&members_) std::vector<std::pair<std::string, Json>>(other.members_); break;
    }
}

Json::Json(Json&& other) noexcept { MoveFrom(other); }

// `other` is a copy or was moved from the argument before this is torn down, so assigning a child of itself is safe.
Json& Json::operator=(Json other) noexcept {
    Destroy();
    MoveFrom(other);
    return *this;
}

void Json::Destroy() noexcept {
    switch (Holds()) {
        case Held::Text: std::destroy_at(&text_); break;
        case Held::Items: std::destroy_at(&items_); break;
        case Held::Members: std::destroy_at(&members_); break;
    }
}

void Json::MoveFrom(Json& other) noexcept {
    kind_ = other.kind_;
    unescaped_ = other.unescaped_;
    raw_ = other.raw_;
    switch (other.Holds()) {
        case Held::Text: new (&text_) std::string(std::move(other.text_)); break;
        case Held::Items: new (&items_) std::vector<Json>(std::move(other.items_)); break;
        case Held::Members: new (&members_) std::vector<std::pair<std::string, Json>>(std::move(other.members_)); break;
    }
}

Json Json::Array(std::vector<Json> items) {
    Json json;
    json.Destroy();
    json.kind_ = Kind::Array;
    new (&json.items_) std::vector<Json>(std::move(items));
    return json;
}

Json Json::Object() {
    Json json;
    json.Destroy();
    json.kind_ = Kind::Object;
    new (&json.members_) std::vector<std::pair<std::string, Json>>();
    return json;
}

Json Json::RawArray(std::string text) {
    Json json;
    json.kind_ = Kind::Array;
    json.raw_ = true;
    json.text_ = std::move(text);
    return json;
}

void Json::Materialize() const {
    Json parsed = Parse(text_);
    Json& self = const_cast<Json&>(*this);
    self = std::move(parsed);
}

const std::string& Json::RawText() const {
    static const std::string none;
    return Holds() == Held::Text && !raw_ ? text_ : none;
}

const std::vector<Json>& Json::Items() const {
    static const std::vector<Json> none;
    if (raw_) Materialize();
    return kind_ == Kind::Array ? items_ : none;
}

const std::vector<std::pair<std::string, Json>>& Json::Members() const {
    static const std::vector<std::pair<std::string, Json>> none;
    return kind_ == Kind::Object ? members_ : none;
}

Json::Json(long long value) : kind_(Kind::Number), text_(std::to_string(value)) {}
Json::Json(unsigned long long value) : kind_(Kind::Number), text_(std::to_string(value)) {}
Json::Json(double value) : kind_(Kind::Number), text_(FormatDouble(value)) {}
Json::Json(float value) : kind_(Kind::Number), text_(FormatSingle(value)) {}

Json Json::Object(std::initializer_list<std::pair<std::string, Json>> members) {
    Json json = Object();
    for (const auto& member : members) json.Set(member.first, member.second);
    return json;
}

Json Json::RawString(std::string text) {
    Json json(std::move(text));
    json.unescaped_ = true;
    return json;
}

Json Json::RawNumber(std::string text) {
    Json json;
    json.kind_ = Kind::Number;
    json.text_ = std::move(text);
    return json;
}

Json Json::Parse(std::string_view text) {
    // A UTF-8 byte order mark is not valid JSON text for JsonDocument.Parse(string) callers' data.
    return Parser(text).Run();
}

Json& Json::Set(std::string name, Json value) {
    if (kind_ != Kind::Object) throw InvalidOperationException("Not a JSON object");
    for (auto& member : members_) {
        if (member.first == name) {
            member.second = std::move(value);
            return *this;
        }
    }
    members_.emplace_back(std::move(name), std::move(value));
    return *this;
}

Json& Json::Add(Json value) {
    if (kind_ != Kind::Array) throw InvalidOperationException("Not a JSON array");
    if (raw_) Materialize();
    items_.push_back(std::move(value));
    return *this;
}

const Json* Json::Find(std::string_view name) const {
    if (kind_ != Kind::Object) return nullptr;
    for (auto it = members_.rbegin(); it != members_.rend(); ++it)
        if (it->first == name) return &it->second;
    return nullptr;
}

const Json& Json::operator[](std::string_view name) const {
    if (const Json* found = Find(name)) return *found;
    throw KeyNotFoundException("JSON property not found: " + std::string(name));
}

const std::string& Json::GetString() const {
    if (kind_ != Kind::String) throw InvalidOperationException("The JSON value is not a string");
    return text_;
}

bool Json::GetBoolean() const {
    if (kind_ == Kind::True) return true;
    if (kind_ == Kind::False) return false;
    throw InvalidOperationException("The JSON value is not a boolean");
}

std::optional<std::int64_t> Json::TryInt64() const {
    return kind_ == Kind::Number ? ParseInteger<std::int64_t>(text_) : std::nullopt;
}
std::optional<std::uint64_t> Json::TryUInt64() const {
    return kind_ == Kind::Number ? ParseInteger<std::uint64_t>(text_) : std::nullopt;
}
std::optional<std::int32_t> Json::TryInt32() const {
    return kind_ == Kind::Number ? ParseInteger<std::int32_t>(text_) : std::nullopt;
}
std::optional<std::uint32_t> Json::TryUInt32() const {
    return kind_ == Kind::Number ? ParseInteger<std::uint32_t>(text_) : std::nullopt;
}
std::optional<std::int16_t> Json::TryInt16() const {
    return kind_ == Kind::Number ? ParseInteger<std::int16_t>(text_) : std::nullopt;
}
std::optional<std::uint16_t> Json::TryUInt16() const {
    return kind_ == Kind::Number ? ParseInteger<std::uint16_t>(text_) : std::nullopt;
}
std::optional<std::uint8_t> Json::TryByte() const {
    return kind_ == Kind::Number ? ParseInteger<std::uint8_t>(text_) : std::nullopt;
}

std::optional<double> Json::TryDouble() const {
    if (kind_ != Kind::Number) return std::nullopt;
    double value = 0;
    const auto result = std::from_chars(text_.data(), text_.data() + text_.size(), value);
    if (result.ec == std::errc::result_out_of_range) return std::nullopt;
    return value;
}

std::optional<float> Json::TrySingle() const {
    if (kind_ != Kind::Number) return std::nullopt;
    float value = 0;
    const auto result = std::from_chars(text_.data(), text_.data() + text_.size(), value);
    if (result.ec == std::errc::result_out_of_range) return std::nullopt;
    return value;
}

std::string Json::FormatDouble(double value) { return FormatShortest(value); }
std::string Json::FormatSingle(float value) { return FormatShortest(value); }

void Json::WriteString(std::string& out, std::string_view value) {
    out += '"';
    for (std::size_t i = 0; i < value.size();) {
        const unsigned char c = static_cast<unsigned char>(value[i]);
        if (c < 0x80) {
            i++;
            switch (c) {
                case '\b': out += "\\b"; break;
                case '\t': out += "\\t"; break;
                case '\n': out += "\\n"; break;
                case '\f': out += "\\f"; break;
                case '\r': out += "\\r"; break;
                case '\\': out += "\\\\"; break;
                case '"': case '<': case '>': case '&': case '\'': case '+': case '`':
                    AppendUtf16Escape(out, c);
                    break;
                default:
                    if (c < 0x20 || c == 0x7F) AppendUtf16Escape(out, c);
                    else out += static_cast<char>(c);
            }
            continue;
        }
        char32_t code = 0xFFFD;
        std::size_t length = 1;
        if (c >= 0xC2 && c <= 0xDF && i + 1 < value.size()) {
            code = (static_cast<char32_t>(c & 0x1F) << 6) | (value[i + 1] & 0x3F);
            length = 2;
        } else if (c >= 0xE0 && c <= 0xEF && i + 2 < value.size()) {
            code = (static_cast<char32_t>(c & 0x0F) << 12) | (static_cast<char32_t>(value[i + 1] & 0x3F) << 6) | (value[i + 2] & 0x3F);
            length = 3;
        } else if (c >= 0xF0 && c <= 0xF4 && i + 3 < value.size()) {
            code = (static_cast<char32_t>(c & 0x07) << 18) | (static_cast<char32_t>(value[i + 1] & 0x3F) << 12) |
                   (static_cast<char32_t>(value[i + 2] & 0x3F) << 6) | (value[i + 3] & 0x3F);
            length = 4;
        }
        i += length;
        if (code >= 0x10000) {
            code -= 0x10000;
            AppendUtf16Escape(out, 0xD800 + static_cast<unsigned>(code >> 10));
            AppendUtf16Escape(out, 0xDC00 + static_cast<unsigned>(code & 0x3FF));
        } else {
            AppendUtf16Escape(out, static_cast<unsigned>(code));
        }
    }
    out += '"';
}

void Json::WriteValue(std::string& out, bool indented, int depth) const {
    const auto newline = [&](int level) {
        if (!indented) return;
        out += '\n';
        out.append(static_cast<std::size_t>(level) * 2, ' ');
    };
    switch (kind_) {
        case Kind::Null: out += "null"; break;
        case Kind::True: out += "true"; break;
        case Kind::False: out += "false"; break;
        case Kind::Number: out += text_; break;
        case Kind::String:
            if (unescaped_) {
                out += '"';
                out += text_;
                out += '"';
            } else {
                WriteString(out, text_);
            }
            break;
        case Kind::Array:
            if (raw_) {
                if (!indented) {
                    out += text_;
                    break;
                }
                Materialize();
            }
            out += '[';
            for (std::size_t i = 0; i < items_.size(); i++) {
                if (i != 0) out += ',';
                newline(depth + 1);
                items_[i].WriteValue(out, indented, depth + 1);
            }
            if (!items_.empty()) newline(depth);
            out += ']';
            break;
        case Kind::Object:
            out += '{';
            for (std::size_t i = 0; i < members_.size(); i++) {
                if (i != 0) out += ',';
                newline(depth + 1);
                WriteString(out, members_[i].first);
                out += indented ? ": " : ":";
                members_[i].second.WriteValue(out, indented, depth + 1);
            }
            if (!members_.empty()) newline(depth);
            out += '}';
            break;
    }
}

void Json::Write(std::string& out, bool indented) const { WriteValue(out, indented, 0); }

std::string Json::ToString(bool indented) const {
    std::string out;
    Write(out, indented);
    return out;
}

}  // namespace Base
