#include <doctest.h>

#include <string>
#include <string_view>
#include <vector>

#include "ChunkBuilder.hpp"
#include "SimsEngine/Formats/FameTuning.hpp"
#include "TestSupport.hpp"

using namespace SimsEngine::Formats;
using namespace SimsEngine::Tests;

namespace {
Base::Bytes StringTableBody(const std::vector<std::string>& values) {
    ChunkBuilder chunk;
    chunk.S16(-1).S16(static_cast<std::int16_t>(values.size()));
    for (const auto& value : values) chunk.CString(value);
    return chunk.ToArray();
}

IffFile FameIff(const std::vector<std::string>& scores, const std::vector<std::string>& friends,
                const std::vector<std::string>& skills) {
    return IffFile(ChunkBuilder::File({{"STR#", 5, StringTableBody(scores)},
                                       {"STR#", 4, StringTableBody(friends)},
                                       {"STR#", 6, StringTableBody(skills)}}),
                   "fame.iff");
}
}  // namespace

TEST_SUITE("FameTuningTests") {
    // The C# test also checks GenericSimsCallRecordTarget; that part belongs with the simulation.
    TEST_CASE("ReadsTheThreeOriginalStringTablesAndTransposesSkillRows") {
        std::vector<std::string> scores, friends, skills;
        std::vector<int> expectedScores, expectedFriends;
        for (int star = 0; star < 11; star++) {
            scores.push_back(std::to_string(star));
            friends.push_back(std::to_string(100 + star));
            expectedScores.push_back(star);
            expectedFriends.push_back(100 + star);
            std::string row;
            for (int skill = 0; skill < 6; skill++) row += (skill ? "," : "") + std::to_string(star * 10 + skill);
            skills.push_back(row);
        }

        const auto tuning = FameTuning::Read(FameIff(scores, friends, skills));

        CHECK(tuning.FameStarThresholds == expectedScores);
        CHECK(tuning.FameFriendThresholds == expectedFriends);
        CHECK(tuning.FameSkillThresholds[0][0] == 0);
        CHECK(tuning.FameSkillThresholds[5][0] == 5);
        CHECK(tuning.FameSkillThresholds[0][10] == 100);
        CHECK(tuning.FameSkillThresholds[5][10] == 105);
    }

    TEST_CASE("RejectsRowsThatDoNotContainAllSixSkillThresholds") {
        const std::vector<std::string> zeros(11, "0"), rows(11, "1,2,3,4,5");
        const auto iff = FameIff(zeros, zeros, rows);

        try {
            FameTuning::Read(iff);
            FAIL("no error");
        } catch (const Base::InvalidDataException& error) {
            CHECK(std::string_view(error.what()).find("STR# 6 row 0") != std::string_view::npos);
        }
    }
}
