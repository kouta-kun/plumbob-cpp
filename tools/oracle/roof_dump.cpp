// The C++ half of RoofDump.cs: the same pictures (xorshift, same call order) through the C++ image helpers.
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "SimsSimulation/SceneExporter.hpp"

using SimsSimulation::SceneExporter;

namespace {

std::uint64_t State = 0x2545F4914F6CDD1DULL;
std::uint32_t Next() {
    State ^= State << 13;
    State ^= State >> 7;
    State ^= State << 17;
    return static_cast<std::uint32_t>(State >> 16);
}
int I(int range) { return static_cast<int>(Next() % static_cast<std::uint32_t>(range)); }

std::string H(const std::vector<std::uint8_t>& bytes) {
    std::uint64_t hash = 14695981039346656037ULL;
    for (const auto b : bytes) hash = (hash ^ b) * 1099511628211ULL;
    char text[48];
    std::snprintf(text, sizeof text, "%d:%016llx", static_cast<int>(bytes.size()), static_cast<unsigned long long>(hash));
    return text;
}

std::string Hi(const std::vector<int>& values) {
    std::uint64_t hash = 14695981039346656037ULL;
    for (const int v : values) hash = (hash ^ static_cast<std::uint32_t>(v)) * 1099511628211ULL;
    char text[24];
    std::snprintf(text, sizeof text, "%016llx", static_cast<unsigned long long>(hash));
    return text;
}

std::string Bits(float value) {
    std::uint32_t bits;
    std::memcpy(&bits, &value, sizeof bits);
    char text[16];
    std::snprintf(text, sizeof text, "%08x", bits);
    return text;
}

std::vector<std::uint8_t> Picture(int width, int height, int style) {
    std::vector<std::uint8_t> rgba(static_cast<std::size_t>(width * height * 4));
    const int slope = I(3) - 1;
    const int thickness = 3 + I(std::max(1, height - 3));
    for (int x = 0; x < width; x++) {
        const int bottom = std::clamp(height - 1 - (slope < 0 ? x / 2 : 0) - (slope > 0 ? (width - x) / 2 : 0), 0, height - 1);
        for (int y = 0; y < height; y++) {
            const bool inside = style == 0 ? (y <= bottom && y > bottom - thickness) : I(4) != 0;
            const auto at = static_cast<std::size_t>((y * width + x) * 4);
            rgba[at] = static_cast<std::uint8_t>(Next());
            rgba[at + 1] = static_cast<std::uint8_t>(Next());
            rgba[at + 2] = static_cast<std::uint8_t>(Next());
            std::uint8_t alpha = 0;
            if (inside) alpha = I(3) == 0 ? static_cast<std::uint8_t>(20 + I(30)) : static_cast<std::uint8_t>(255);
            rgba[at + 3] = alpha;
        }
    }
    return rgba;
}

}  // namespace

void DumpRoofImages() {
    for (int k = 0; k < 120; k++) {
        const int width = 2 + I(40);
        const int height = 2 + I(50);
        const auto picture = Picture(width, height, k % 3 == 2 ? 1 : 0);
        std::optional<bool> wanted;
        switch (I(3)) {
            case 0: break;
            case 1: wanted = true; break;
            default: wanted = false; break;
        }
        const auto face = SceneExporter::FlattenWallFace(picture, width, height, wanted);
        if (!face) {
            std::printf("face %d null\n", k);
        } else {
            std::printf("face %d %d %d %s %s %s\n", k, face->Width, face->Height, H(face->Bytes).c_str(), Bits(face->StoryFraction).c_str(),
                        Hi(face->Feet).c_str());
            if (face->Height >= 3) {
                const auto slant = SceneExporter::SlantSiding(face->Bytes, face->Width, face->Height, face->Feet, k % 2 == 0);
                std::printf("slant %d %s\n", slant.first, H(slant.second).c_str());
            }
        }
        const auto board = SceneExporter::RoofBoardBand(picture, width, height);
        std::printf("board %s\n", board ? H(*board).c_str() : "null");
        const auto wall = SceneExporter::FlattenWallObject(picture, width, height);
        if (!wall) {
            std::printf("object %d null\n", k);
        } else {
            std::printf("object %d %d %d %s\n", k, wall->Width, wall->Height, H(wall->Bytes).c_str());
            const int sidingRows = 8 + I(20);
            auto siding = Picture(30, sidingRows, 0);
            for (std::size_t p = 0; p < siding.size() / 4; p++) siding[p * 4 + 3] = 255;
            const int sidingHeight = static_cast<int>(siding.size() / 4 / 30);
            const int sill = I(10);
            const auto composed = SceneExporter::ComposeDormerFront(siding, 30, sidingHeight, *wall, sill);
            std::printf("dormer %d %s\n", composed.second, H(composed.first).c_str());
        }
    }
    for (int k = 0; k < 60; k++) {
        const int width = 4 + I(20);
        const int rows = 20 + I(100);
        const auto picture = Picture(width, rows, 1);
        std::printf("seamless %s\n", H(SceneExporter::SeamlessSiding(picture, width, rows)).c_str());
    }
    for (int k = 0; k < 60; k++) {
        const int width = 1 + I(9);
        const int height = 1 + I(9);
        const int bitsChoices[3] = {8, 24, 32};
        const int bits = bitsChoices[I(3)];
        const int stride = (width * bits / 8 + 3) & ~3;
        const int offset = 54 + (bits == 8 ? 1024 : 0);
        std::vector<std::uint8_t> bmp(static_cast<std::size_t>(offset + stride * height));
        bmp[0] = 'B';
        bmp[1] = 'M';
        const auto put32 = [&](std::size_t at, std::int32_t value) { std::memcpy(&bmp[at], &value, 4); };
        put32(10, offset);
        put32(14, 40);
        put32(18, width);
        put32(22, I(2) == 0 ? height : -height);
        const auto bits16 = static_cast<std::uint16_t>(bits);
        std::memcpy(&bmp[28], &bits16, 2);
        put32(30, I(10) == 0 ? 1 : 0);
        for (std::size_t i = 54; i < bmp.size(); i++) bmp[i] = static_cast<std::uint8_t>(Next());
        const auto average = SceneExporter::AverageBmpColor(bmp);
        if (average)
            std::printf("bmp %s %s %s\n", Bits(average->R).c_str(), Bits(average->G).c_str(), Bits(average->B).c_str());
        else
            std::printf("bmp null\n");
        std::vector<std::uint8_t> band(static_cast<std::size_t>(4 * (1 + I(30))));
        for (auto& b : band) b = static_cast<std::uint8_t>(Next());
        const int r = I(256);
        const int g = I(256);
        const int b = I(256);
        SceneExporter::TintRoofBoard(band, {static_cast<float>(r), static_cast<float>(g), static_cast<float>(b)});
        std::printf("tint %s\n", H(band).c_str());
    }
    std::printf("shade %s\n", H(SceneExporter::RoofShadeBytes()).c_str());
    for (int k = 0; k <= 10; k++) std::printf("shadeV %s\n", Bits(SceneExporter::RoofShadeV(static_cast<float>(k) / 10.0f)).c_str());
}
