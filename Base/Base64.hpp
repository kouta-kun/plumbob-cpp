#pragma once

#include <string>
#include <string_view>

#include "Base/Memory.hpp"

namespace Base {

// Convert.ToBase64String
std::string ToBase64(ByteSpan data);
// Convert.FromBase64String: spaces, tabs and line breaks are skipped; throws FormatException.
Bytes FromBase64(std::string_view text);

}  // namespace Base
