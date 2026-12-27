// The PS2's region for large blocks (ps2/big.hpp), which knows nothing of the PS2.
#include <doctest.h>

#include <cstdint>
#include <memory>

#include "ps2/big.hpp"

TEST_CASE("BigRegion takes the smallest gap that fits and reuses what is given back") {
    const auto region = std::make_unique<ps2::BigRegion<1024 * 64, 4>>();
    auto* a = static_cast<std::uint8_t*>(region->Take(64 * 100));
    auto* b = static_cast<std::uint8_t*>(region->Take(1));
    auto* c = static_cast<std::uint8_t*>(region->Take(64 * 50));
    REQUIRE(a);
    REQUIRE(b);
    REQUIRE(c);
    CHECK(b == a + 64 * 100);
    CHECK(c == b + 64);
    CHECK(region->SizeOf(b) == 64);
    CHECK(region->Used() == 64 * 151);
    CHECK(region->Owns(c));
    CHECK(region->Take(1024 * 64) == nullptr);
    CHECK(region->Largest() == 1024 * 64 - 64 * 151);

    region->Give(a);
    CHECK(region->Take(64 * 10) == a);  // the 100 units at the start, not the larger rest
    CHECK(region->Take(64 * 90) == a + 64 * 10);
    CHECK(region->Take(64) == nullptr);  // four blocks are out
    CHECK(region->Largest() == 0);  // no block to spare
    region->Give(b);
    CHECK(region->Take(64) == b);
}
