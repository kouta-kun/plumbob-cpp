#include <doctest.h>

#include <initializer_list>

#include "ChunkBuilder.hpp"
#include "SimsEngine/Formats/DrawGroup.hpp"
#include "SimsEngine/Formats/Palette.hpp"
#include "SimsEngine/Formats/Sprite.hpp"
#include "TestSupport.hpp"

using namespace SimsEngine::Formats;
using namespace SimsEngine::Tests;

namespace {
Base::Bytes BigEndian(std::initializer_list<std::uint32_t> values) {
    Base::Bytes bytes;
    for (const auto value : values)
        for (int shift = 24; shift >= 0; shift -= 8) bytes.push_back(static_cast<std::uint8_t>(value >> shift));
    return bytes;
}
}  // namespace

TEST_SUITE("SpriteTests") {
    TEST_CASE("PaletteSkipsEightBytesBeforeTheColours") {
        const auto loaded =
            ChunkBuilder().U32(1).U32(2).U32(0).U32(0).Raw(B({10, 20, 30, 40, 50, 60})).InFile("PALT");
        CHECK(Palette::Read(*loaded.File, loaded.Chunk()).Colors() ==
              std::vector<PaletteColor>{{10, 20, 30}, {40, 50, 60}});
    }

    TEST_CASE("PaletteCountPastTheDataIsAnError") {
        const auto loaded = ChunkBuilder().U32(1).U32(256).U32(0).U32(0).Raw(B({1, 2, 3})).InFile("PALT");
        CHECK_THROWS_AS(Palette::Read(*loaded.File, loaded.Chunk()), ResourceFormatException);
    }

    TEST_CASE("SpriteFrameCommandsDrawRowsAndPadLiteralRuns") {
        const auto loaded = ChunkBuilder().U32(504).U32(1).U32(7).U32(16)
            .U16(0xFFFC).U16(6).U16(2).U16(3)
            .U8(4).U8(0).U8(3).U8(1).U8(9).U8(0xEE).U8(1).U8(1).U8(2).U8(1).U8(7).U8(0).U8(5).U8(0)
            .InFile("SPR#");
        const auto sprite = Sprite::Read(*loaded.File, loaded.Chunk());
        CHECK(sprite.PaletteId() == 7);
        CHECK_FALSE(sprite.BigEndian());
        CHECK(sprite.Sets() == 1);
        REQUIRE(sprite.Frames().size() == 1);
        const auto& frame = sprite.Frames()[0];
        CHECK(frame.Width == 3);
        CHECK(frame.Height == 2);
        CHECK(frame.BoundsLeft == -4);
        CHECK(frame.BoundsTop == 6);
        CHECK(frame.Opaque == B({1, 0, 1, 0, 0, 0}));
        CHECK(frame.Indices[0] == 9);
        CHECK(frame.Indices[2] == 7);
        CHECK_FALSE(frame.WritesOutside);
    }

    TEST_CASE("BigEndianSpriteSwapsHeaderOffsetsAndFrameSize") {
        const auto frame = B({0, 7, 0xff, 0xfe, 0, 1, 0, 1, 4, 0, 2, 1, 5, 0, 5, 0});
        const auto loaded = ChunkBuilder().Raw(BigEndian({503, 2, 3, 20, 20})).Raw(frame).InFile("SPR#");
        const auto sprite = Sprite::Read(*loaded.File, loaded.Chunk());
        CHECK(sprite.BigEndian());
        CHECK(sprite.Version() == 503);
        CHECK(sprite.PaletteId() == 3);
        CHECK(sprite.Sets() == 2);
        for (const auto& decoded : sprite.Frames()) {
            CHECK(decoded.BoundsLeft == 7);
            CHECK(decoded.BoundsTop == -2);
            CHECK(decoded.Opaque == B({1}));
        }
    }

    TEST_CASE("SpriteBefore502HasNoPaletteId") {
        const auto loaded = ChunkBuilder().U32(500).U32(1).U32(12).U32(0).U16(0).U16(0).U8(5).U8(0).InFile("SPR#");
        CHECK(Sprite::Read(*loaded.File, loaded.Chunk()).PaletteId() == -1);
    }

    TEST_CASE("DepthSpriteDecodesColourDepthAndAlphaRuns") {
        const auto loaded = ChunkBuilder().U32(1000).U32(1).S32(-1).U32(16)
            .U16(2).U16(2).U32(7).U16(0).U16(255).S16(3).S16(-4)
            .U16(0x0000).U16(0x2001).U8(10).U8(20).U16(0x4001).U8(11).U8(21).U8(15).U8(0)
            .U16(0x0000).U16(0x6001).U16(0xC001).U8(30).U8(0).U16(0xA000)
            .InFile("SPR2");
        const auto sprite = DepthSprite::Read(*loaded.File, loaded.Chunk());
        CHECK(sprite.PaletteId() == -1);
        CHECK(sprite.ReadBySimsExe());
        REQUIRE(sprite.Frames().size() == 1);
        const auto& frame = sprite.Frames()[0];
        CHECK(frame.Flags == 7);
        CHECK(frame.X == -4);
        CHECK(frame.Y == 3);
        CHECK(frame.Indices == B({20, 21, 0, 30}));
        CHECK(frame.Depth == B({10, 11, 0, 0}));
        CHECK(frame.Alpha == B({31, 15, 0, 31}));
    }

    TEST_CASE("DepthSpriteSkipRowsMovesTheNextRow") {
        const auto loaded = ChunkBuilder().U32(1000).U32(1).S32(2).U32(16)
            .U16(1).U16(3).U32(1).U16(0).U16(0).S16(0).S16(0)
            .U16(0x8002).U16(0x0000).U16(0xC001).U8(5).U8(0).U16(0xA000)
            .InFile("SPR2");
        const auto sprite = DepthSprite::Read(*loaded.File, loaded.Chunk());
        REQUIRE(sprite.Frames().size() == 1);
        CHECK(sprite.Frames()[0].Alpha == B({0, 0, 31}));
        CHECK(sprite.Frames()[0].Indices[2] == 5);
    }

    TEST_CASE("OldDrawGroupKeepsOnlyType3Sprites") {
        const auto loaded = ChunkBuilder().S16(20001).S16(1).S16(2).U8(2).U8(1)
            .S16(-3).S16(100).S16(4).S16(1).S16(-5).S16(6).F32(0.5f)
            .S16(-5).S16(101).S16(0).S16(0).S16(0).S16(0).F32(0.0f)
            .InFile("DGRP");
        const auto group = DrawGroup::Read(*loaded.File, loaded.Chunk());
        CHECK(group.DroppedSprites() == 1);
        REQUIRE(group.Images().size() == 1);
        const auto& image = group.Images()[0];
        CHECK(image.Direction == 2);
        CHECK(image.Zoom == 1);
        REQUIRE(image.Sprites.size() == 1);
        CHECK(image.Sprites[0] == DrawGroupSprite{100, 4, -5, 6, 1, 0.5f, 0.0f, 0.0f});
    }

    TEST_CASE("NewDrawGroupReadsThreeOffsetsFrom20004") {
        const auto loaded = ChunkBuilder().S16(20004).U32(1).U32(4).U32(3).U32(1)
            .U32(128).U32(5).S32(-9).S32(4).F32(0.25f).U32(5).F32(1.5f).F32(-2.0f)
            .InFile("DGRP");
        const auto group = DrawGroup::Read(*loaded.File, loaded.Chunk());
        REQUIRE(group.Images().size() == 1);
        const auto& image = group.Images()[0];
        CHECK(image.Direction == 4);
        CHECK(image.Zoom == 3);
        REQUIRE(image.Sprites.size() == 1);
        CHECK(image.Sprites[0] == DrawGroupSprite{128, 5, -9, 4, 5, 0.25f, 1.5f, -2.0f});
    }
}
