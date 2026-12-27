#include <doctest.h>

#include <limits>

#include "Base/FloatClass.hpp"

TEST_CASE("Float classes are read from the bits") {
    CHECK(Base::IsNaN(std::numeric_limits<float>::quiet_NaN()));
    CHECK_FALSE(Base::IsNaN(std::numeric_limits<float>::infinity()));
    CHECK(Base::IsInf(-std::numeric_limits<float>::infinity()));
    CHECK_FALSE(Base::IsFinite(std::numeric_limits<float>::quiet_NaN()));
    CHECK(Base::IsFinite(std::numeric_limits<float>::max()));
    CHECK(Base::IsNaN(std::numeric_limits<double>::quiet_NaN()));
    CHECK(Base::IsFinite(3));
}
