#pragma once

#include <string>

#include "Base/Memory.hpp"

namespace Base {

// Convert.ToBase64String
std::string ToBase64(ByteSpan data);

}  // namespace Base
