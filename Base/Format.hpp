#pragma once

// std::format where the standard library has it (GCC 13 and later), otherwise {fmt}, which has the same syntax.
#if __has_include(<format>)
#include <format>
namespace Base {
using std::format;
}
#else
#define FMT_HEADER_ONLY
#include <fmt/format.h>
namespace Base {
using fmt::format;
}
#endif
