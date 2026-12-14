#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// The InvariantCulture number parsing and string trimming the C# uses on game text.
namespace Base {

// char.IsWhiteSpace
bool IsWhiteSpace(char32_t code);
// string.Trim()
std::string_view Trim(std::string_view text);
// string.Split(separator)
std::vector<std::string_view> Split(std::string_view text, char separator);

// int.TryParse with NumberStyles.Integer (surrounding white space allowed) or AllowLeadingSign (not allowed).
std::optional<std::int32_t> TryParseInt32(std::string_view text, bool allowWhite = true);
// int.Parse with NumberStyles.Integer
std::int32_t ParseInt32(std::string_view text);
// float.TryParse with NumberStyles.Float
std::optional<float> TryParseSingle(std::string_view text);

}  // namespace Base
