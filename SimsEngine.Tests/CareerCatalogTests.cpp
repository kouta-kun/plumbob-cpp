#include <doctest.h>

#include <algorithm>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "Base/BinaryPrimitives.hpp"
#include "Base/Text.hpp"
#include "SimsEngine/Formats/CareerCatalog.hpp"
#include "TestSupport.hpp"

using namespace SimsEngine::Formats;
using namespace SimsEngine::Tests;
namespace BinaryPrimitives = Base::BinaryPrimitives;

namespace {
class CareerFieldWriter {
public:
    explicit CareerFieldWriter(Base::Bytes& output) : output_(output) {}

    void Write(int value) {
        if (value == 0) {
            Bit(0);
            return;
        }
        const auto [selector, width] = value >= -32 && value <= 31                  ? std::pair{0, 6}
                                       : value >= -1024 && value <= 1023            ? std::pair{1, 11}
                                       : value >= -1'048'576 && value <= 1'048'575 ? std::pair{2, 21}
                                                                                    : std::pair{3, 32};
        Bit(1);
        Bits(static_cast<std::uint32_t>(selector), 2);
        Bits(static_cast<std::uint32_t>(value) & (width == 32 ? UINT32_MAX : (1u << width) - 1), width);
    }

    void WriteString(const std::string& value, bool moreFieldsFollow) {
        FlushBits();
        const auto bytes = Base::Encoding::Latin1().GetBytes(value + '\0');
        output_.insert(output_.end(), bytes.begin(), bytes.end());
        if ((output_.size() & 1) != 0) output_.push_back(0);
        if (moreFieldsFollow)
            bits_ = 0;
        else
            bits_ = 8;
    }

private:
    void Bits(std::uint32_t value, int count) {
        for (int bit = count - 1; bit >= 0; bit--) Bit(static_cast<int>(value >> bit & 1));
    }

    void Bit(int bit) {
        current_ = (current_ << 1) | bit;
        if (++bits_ != 8) return;
        output_.push_back(static_cast<std::uint8_t>(current_));
        current_ = 0;
        bits_ = 0;
    }

    void FlushBits() {
        if (bits_ == 0 || bits_ == 8) return;
        output_.push_back(static_cast<std::uint8_t>(current_ << (8 - bits_)));
        current_ = 0;
        bits_ = 0;
    }

    Base::Bytes& output_;
    int current_ = 0;
    int bits_ = 0;
};

std::shared_ptr<const IffFile> CareerFile(std::uint16_t id, const std::vector<int>& requirements,
                                          const std::vector<int>& motives, int salary, int start, int end, int car) {
    // 12 zero bytes, then 1. Sized at once: GCC 16 reports a false -Warray-bounds for a push_back after body(12).
    Base::Bytes body(13);
    body[12] = 1;
    const auto name = Ascii(std::string("Test\0", 5));
    body.insert(body.end(), name.begin(), name.end());
    CareerFieldWriter bits(body);
    bits.Write(1);
    for (const int value : requirements) bits.Write(value);
    for (const int value : motives) bits.Write(value);
    bits.Write(salary);
    bits.Write(start);
    bits.Write(end);
    bits.Write(car);
    bits.WriteString("Level One", false);
    bits.WriteString("male", false);
    bits.WriteString("female", false);
    bits.WriteString("skin", false);
    bits.WriteString("tail", false);

    Base::Bytes output(IffFile::HeaderSize + IffFile::ChunkHeaderSize + body.size());
    const auto banner = Ascii("IFF FILE");
    std::copy(banner.begin(), banner.end(), output.begin());
    const auto header = std::span(output).subspan(IffFile::HeaderSize, IffFile::ChunkHeaderSize);
    const auto type = Ascii("CARR");
    std::copy(type.begin(), type.end(), header.begin());
    BinaryPrimitives::WriteUInt32BigEndian(header.subspan(4),
                                           static_cast<std::uint32_t>(IffFile::ChunkHeaderSize + body.size()));
    BinaryPrimitives::WriteUInt16BigEndian(header.subspan(8), id);
    std::copy(body.begin(), body.end(), output.begin() + IffFile::HeaderSize + IffFile::ChunkHeaderSize);
    return std::make_shared<const IffFile>(std::move(output), "synthetic-work.iff");
}

std::shared_ptr<const IffFile> WithStrings(const std::shared_ptr<const IffFile>& career, std::uint16_t id,
                                           const std::vector<std::pair<std::string, int>>& entries) {
    std::vector<std::string> strings(24);
    for (const auto& [text, index] : entries) strings.at(static_cast<std::size_t>(index)) = text;
    Base::Bytes data(2);
    BinaryPrimitives::WriteInt16LittleEndian(data, static_cast<std::int16_t>(strings.size()));
    for (const auto& value : strings) {
        const auto bytes = Base::Encoding::Latin1().GetBytes(value);
        data.push_back(static_cast<std::uint8_t>(bytes.size()));
        data.insert(data.end(), bytes.begin(), bytes.end());
    }
    return std::make_shared<const IffFile>(career->WithAddedChunk(ResourceType::Str, id, std::move(data)));
}

using Short = std::optional<std::int16_t>;
using Text = std::optional<std::string>;
}  // namespace

TEST_SUITE("CareerCatalogTests") {
    TEST_CASE("ReadsTheSourceCareerVectorAndJobFields") {
        const auto file = CareerFile(42, {2, 3, 4, 5, 6, 7, 8, 9, 10, 11}, {0, -1, 2, -3, 4, -5, 6}, 120, 9, 17, 3);
        const auto careers = CareerCatalog::Read(file);

        CHECK(careers.CareerTable() == std::vector<int>{42});
        CHECK(careers.CareerExists(42));
        CHECK_FALSE(careers.CareerExists(41));
        CHECK(careers.JobData(42, -1, 0) == Short(1));
        CHECK(careers.JobData(42, 0, 1) == Short(120));
        CHECK(careers.JobData(42, 0, 2) == Short(2));
        CHECK(careers.JobData(42, 0, 11) == Short(11));
        CHECK(careers.JobData(42, 0, 12) == Short(9));
        CHECK(careers.JobData(42, 0, 13) == Short(17));
        CHECK(careers.JobData(42, 0, 19) == Short(-5));
        CHECK(careers.JobData(42, 0, 20) == Short(6));
        CHECK(careers.JobData(42, 0, 21) == Short(3));
        CHECK(careers.JobData(42, 0, 22) == Short(1));
        CHECK_FALSE(careers.JobData(42, 1, 12).has_value());
        CHECK_FALSE(careers.JobData(41, 0, 12).has_value());
    }

    TEST_CASE("JobTextReadsTheSourceStringLayoutAndPicksTheFemaleTitle") {
        const auto careers = CareerCatalog::Read(WithStrings(
            CareerFile(42, {2, 3, 4, 5, 6, 7, 8, 9, 10, 11}, {0, -1, 2, -3, 4, -5, 6}, 120, 9, 17, 3), 42,
            {{"Offer", 1}, {"Offer (f)", 2}, {"Clerk", 3}, {"Clerk desc", 4}, {"Clerkess", 23}}));

        CHECK(careers.JobText(42, 0, JobTextKind::Title, false, 1) == Text("Clerk"));
        CHECK(careers.JobText(42, 0, JobTextKind::Title, true, 1) == Text("Clerkess"));
        CHECK(careers.JobText(42, 0, JobTextKind::Description, true, 1) == Text("Clerk desc"));
        CHECK(careers.JobText(42, 0, JobTextKind::Offer, false, 1) == Text("Offer"));
        CHECK(careers.JobText(42, 0, JobTextKind::Offer, true, 1) == Text("Offer (f)"));
        CHECK_FALSE(careers.JobText(42, 1, JobTextKind::Title, false, 1).has_value());
        CHECK_FALSE(careers.JobText(41, 0, JobTextKind::Title, false, 1).has_value());
    }
}
