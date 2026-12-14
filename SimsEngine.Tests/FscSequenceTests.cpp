#include <doctest.h>

#include <string>
#include <vector>

#include "SimsEngine/Formats/FscSequence.hpp"
#include "SimsEngine/Formats/ResourceReader.hpp"
#include "TestSupport.hpp"

using namespace SimsEngine::Formats;
using namespace SimsEngine::Tests;

namespace {
const std::string Fixture =
    "FSC V1.0\n"
    "# a comment before the header\n"
    "HEAD\t900\t1\t0\t127\t4\t8\t100\t4\t0\t0\t-\t-\t2\t3\n"
    "# another comment\n"
    "cells\n"
    "0\t800\t1\t512\t256\t0\t10\t20\t5\t0\t3\t0\t2\t8\t-100\t100\t1\t7\t0\tbirds.wav\n"
    "# a comment amid the notes\n"
    "1\t1024\t0\t0\t1024\t1\t0\t0\t0\t1\t0\t1\t0\t0\t0\t0\t0\t0\t1\tNONE\n"
    "too\tfew\n"
    "\n"
    "2\t512\t0\t1024\t0\t0\t0\t0\t0\t0\t1\t0\t0\t16\t0\t0\t0\t0\t0\twater.wav\n";

FscSequence Read() { return FscSequence::Read(Ascii(Fixture)); }
}  // namespace

TEST_SUITE("FscSequenceTests") {
    TEST_CASE("HeaderColumnsLandInOrder") {
        const auto sequence = Read();
        CHECK(sequence.VersionCode() == "FSC V1.0");
        CHECK(sequence.MasterVolume() == 900);
        CHECK(sequence.Priority() == 1);
        CHECK(sequence.Min() == 0);
        CHECK(sequence.Max() == 127);
        CHECK(sequence.Rows() == 4);
        CHECK(sequence.Columns() == 8);
        CHECK(sequence.Tempo() == 100);
        CHECK(sequence.BeatsPerBar() == 4);
        CHECK(sequence.SelX() == 0);
        CHECK(sequence.SelY() == 0);
        CHECK(sequence.QuanX() == 0);
        CHECK(sequence.QuanY() == 0);
        CHECK(sequence.DiffX() == 2);
        CHECK(sequence.DiffY() == 3);
    }

    TEST_CASE("NotesSkipCommentsCellsShortAndBlankLines") {
        const auto sequence = Read();
        REQUIRE(sequence.Notes().size() == 3);
        CHECK(sequence.Notes()[0].Filename == "birds.wav");
        CHECK(sequence.Notes()[1].Filename == "NONE");
        CHECK(sequence.Notes()[2].Filename == "water.wav");
    }

    TEST_CASE("NoteFieldsLandInColumnOrder") {
        const auto sequence = Read();
        REQUIRE(sequence.Notes().size() >= 2);
        const auto& first = sequence.Notes()[0];
        CHECK((first == FscNote{800, true, 512, 256, false, 10, 20, 5, false, 3, false, 2, 8, -100, 100, true, 7, false,
                                "birds.wav"}));
        const auto& second = sequence.Notes()[1];
        CHECK(second.Stereo);
        CHECK_FALSE(second.Rand);
        CHECK(second.Prob == 0);
    }

    TEST_CASE("RandomJumpPointsAreTheRandNoteIndices") { CHECK(Read().RandomJumpPoints() == std::vector<int>{0}); }

    TEST_CASE("ShortHeaderThrows") {
        CHECK_THROWS_AS(FscSequence::Read(Ascii("v\nHEAD\t1\t2")), ResourceFormatException);
    }

    TEST_CASE("BadNoteNumberThrows") {
        auto bad = Fixture;
        const auto at = bad.find("\t800\t");
        REQUIRE(at != std::string::npos);
        bad.replace(at, 5, "\t8x0\t");
        CHECK_THROWS_AS(FscSequence::Read(Ascii(bad)), ResourceFormatException);
    }

    TEST_CASE("MissingHeaderThrows") {
        CHECK_THROWS_AS(FscSequence::Read(Ascii("# only a comment\n")), ResourceFormatException);
    }
}
