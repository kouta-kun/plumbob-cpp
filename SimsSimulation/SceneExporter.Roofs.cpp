// SceneExporter.Roofs.cs
#include <algorithm>
#include <cmath>
#include <cstring>
#include <numeric>

#include "SimsEngine/Simulation/LotGeometry.hpp"
#include "SimsEngine/World/RoomMap.hpp"
#include "SimsSimulation/SceneExporter.hpp"

namespace SimsSimulation {

using namespace SimsEngine;

namespace {

std::uint8_t ClampByte(float value) { return static_cast<std::uint8_t>(std::min(std::max(value, 0.0f), 255.0f)); }

}  // namespace

std::vector<std::uint8_t> SceneExporter::RoofStories(const Formats::IffFile& lot, int lotSize, int stories) {
    std::vector<std::uint8_t> top(static_cast<std::size_t>(lotSize * lotSize), 1);
    const int span = std::min(lotSize, World::LotWalls::Size);
    for (int level = 2; level <= std::min(stories, Simulation::LotGeometry::MaxSupportedStories); level++) {
        const auto rooms = World::RoomMap::Build(lot, level, World::LotWalls::Size, World::LotWalls::Size);
        for (int y = 0; y < span; y++)
            for (int x = 0; x < span; x++) {
                const auto room = rooms.RoomAt(x, y);
                if (room != World::RoomMap::NoRoom && !rooms.IsOutside(room)) top[static_cast<std::size_t>(y * lotSize + x)] = static_cast<std::uint8_t>(level);
            }
    }
    return top;
}

std::optional<SceneExporter::FlatWallFace> SceneExporter::FlattenWallFace(const std::vector<std::uint8_t>& rgba, int width, int height,
                                                                          std::optional<bool> descending) {
    if (width < 2 || height < 2 || static_cast<long long>(rgba.size()) < static_cast<long long>(width) * height * 4) return std::nullopt;
    std::vector<int> top(static_cast<std::size_t>(width)), bottom(static_cast<std::size_t>(width));
    std::vector<int> runs;
    runs.reserve(static_cast<std::size_t>(width));
    for (int x = 0; x < width; x++) {
        top[static_cast<std::size_t>(x)] = -1;
        bottom[static_cast<std::size_t>(x)] = -1;
        for (int y = 0; y < height; y++) {
            if (rgba[static_cast<std::size_t>((y * width + x) * 4 + 3)] == 0) continue;
            if (top[static_cast<std::size_t>(x)] < 0) top[static_cast<std::size_t>(x)] = y;
            bottom[static_cast<std::size_t>(x)] = y;
        }
        if (top[static_cast<std::size_t>(x)] >= 0) runs.push_back(bottom[static_cast<std::size_t>(x)] - top[static_cast<std::size_t>(x)] + 1);
    }
    if (static_cast<int>(runs.size()) < width / 2) return std::nullopt;
    int first = -1, last = -1;
    for (int x = 0; x < width; x++)
        if (top[static_cast<std::size_t>(x)] >= 0) {
            if (first < 0) first = x;
            last = x;
        }
    if (descending && (top[static_cast<std::size_t>(last)] > top[static_cast<std::size_t>(first)]) != *descending) return std::nullopt;
    std::sort(runs.begin(), runs.end());
    const int run = runs[runs.size() / 2];
    const int skipBottom = run / 25;
    const int rows = std::max(1, run * 22 / 25);
    FlatWallFace face;
    face.Width = width;
    face.Height = rows;
    face.Bytes.resize(static_cast<std::size_t>(width * rows * 4));
    face.Feet.resize(static_cast<std::size_t>(width));
    for (int x = 0; x < width; x++) {
        int source = x;
        for (int step = 1; bottom[static_cast<std::size_t>(source)] < 0 && step < width; step++)
            source = x - step >= 0 && bottom[static_cast<std::size_t>(x - step)] >= 0 ? x - step : std::min(width - 1, x + step);
        face.Feet[static_cast<std::size_t>(x)] = bottom[static_cast<std::size_t>(source)];
        for (int y = 0; y < rows; y++) {
            const int sourceY = std::clamp(bottom[static_cast<std::size_t>(source)] - skipBottom - rows + 1 + y, 0, height - 1);
            const auto from = static_cast<std::size_t>((sourceY * width + source) * 4);
            const auto to = static_cast<std::size_t>((y * width + x) * 4);
            face.Bytes[to] = rgba[from];
            face.Bytes[to + 1] = rgba[from + 1];
            face.Bytes[to + 2] = rgba[from + 2];
            face.Bytes[to + 3] = 255;
        }
    }
    face.StoryFraction = static_cast<float>(rows) / static_cast<float>(run);
    return face;
}

std::vector<std::uint8_t> SceneExporter::SeamlessSiding(const std::vector<std::uint8_t>& rgba, int width, int rows) {
    struct Score {
        int Period;
        float Value;
    };
    std::vector<Score> scores;
    for (int period = rows / 12 * 4 + 4; period <= rows - 24; period += 4) {
        long long difference = 0;
        for (int at = 0, below = period * width * 4; below < rows * width * 4; at += 4, below += 4)
            for (int channel = 0; channel < 3; channel++)
                difference += std::abs(static_cast<int>(rgba[static_cast<std::size_t>(at + channel)]) -
                                       static_cast<int>(rgba[static_cast<std::size_t>(below + channel)]));
        scores.push_back({period, static_cast<float>(difference) / static_cast<float>((rows - period) * width * 3)});
    }
    const auto bottom = [&](int kept) {
        return std::vector<std::uint8_t>(rgba.begin() + (rows - kept) * width * 4, rgba.end());
    };
    if (scores.empty()) return bottom(rows / 4 * 4);
    std::vector<float> ordered;
    for (const auto& entry : scores) ordered.push_back(entry.Value);
    std::sort(ordered.begin(), ordered.end());
    const float typical = ordered[scores.size() / 2];
    float best = scores[0].Value;
    for (const auto& entry : scores) best = std::min(best, entry.Value);
    if (best > typical * SeamlessMatch) return bottom(rows / 4 * 4);
    int period = 0;
    for (const auto& entry : scores)
        if (entry.Value <= best * 1.05f) period = entry.Period;
    return bottom(period);
}

// The slant is baked in so a gable steps on the same pixels as the wall sprites below it; it repeats once the rise
// returns to a whole number of rows.
std::pair<int, std::vector<std::uint8_t>> SceneExporter::SlantSiding(const std::vector<std::uint8_t>& siding, int width, int rows,
                                                                     const std::vector<int>& feet, bool descending) {
    const int rise = width / 2;
    const int across = width * (rows / std::gcd(rows, rise));
    std::vector<std::uint8_t> output(static_cast<std::size_t>(across * rows * 4));
    for (int x = 0; x < across; x++) {
        const int foot = feet[static_cast<std::size_t>(x % width)] - feet[0] + (descending ? rise : -rise) * (x / width);
        for (int y = 0; y < rows; y++) {
            const int above = ((foot - 1 - y) % rows + rows) % rows;
            std::memcpy(&output[static_cast<std::size_t>((y * across + x) * 4)], &siding[static_cast<std::size_t>(((rows - 1 - above) * width + x % width) * 4)], 4);
        }
    }
    return {across, std::move(output)};
}

std::vector<SceneExporter::OutlineVertex> SceneExporter::RoofFootprintOutline(const World::DrawnRoof& roof, float altitude) {
    std::vector<OutlineVertex> result;
    result.reserve(48);
    const auto strip = [&](float x0, float y0, float x1, float y1) {
        const Base::Vector3 a(x0, altitude, y0), b(x1, altitude, y0), c(x1, altitude, y1), d(x0, altitude, y1);
        for (const auto& corner : {a, b, c, c, d, a, a, c, b, c, a, d}) result.push_back({corner, 0.5f, 0.5f});
    };
    const float left = static_cast<float>(roof.X), top = static_cast<float>(roof.Y), right = static_cast<float>(roof.Right()),
                bottom = static_cast<float>(roof.Bottom()), half = RoofOutlineWidth;
    strip(left - half, top - half, right + half, top + half);
    strip(left - half, bottom - half, right + half, bottom + half);
    strip(left - half, top + half, left + half, bottom - half);
    strip(right - half, top + half, right + half, bottom - half);
    return result;
}

float SceneExporter::RoofShadeV(float occlusion) {
    return (1.5f + occlusion * static_cast<float>(RoofShadeRows - 3)) / static_cast<float>(RoofShadeRows);
}

std::vector<std::uint8_t> SceneExporter::RoofShadeBytes() {
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(2 * RoofShadeRows * 4));
    for (int row = 0; row < RoofShadeRows; row++) {
        const float occlusion = std::min(std::max((static_cast<float>(row) + 0.5f - 1.5f) / static_cast<float>(RoofShadeRows - 3), 0.0f), 1.0f);
        const auto alpha = static_cast<std::uint8_t>(std::nearbyint(255 * RoofShadeDarkest * occlusion * (2.0f - occlusion)));
        for (int column = 0; column < 2; column++) bytes[static_cast<std::size_t>((row * 2 + column) * 4 + 3)] = alpha;
    }
    return bytes;
}

std::optional<SceneExporter::Rgb> SceneExporter::AverageBmpColor(const std::vector<std::uint8_t>& bmp) {
    if (bmp.size() < 54 || bmp[0] != 'B' || bmp[1] != 'M') return std::nullopt;
    const auto int32 = [&](std::size_t at) {
        std::int32_t value;
        std::memcpy(&value, &bmp[at], 4);
        return value;
    };
    const int offset = int32(10);
    const int header = int32(14);
    const int width = int32(18);
    const int height = std::abs(int32(22));
    std::uint16_t bits;
    std::memcpy(&bits, &bmp[28], 2);
    const int compression = int32(30);
    if (compression != 0 || width < 1 || height < 1 || !(bits == 8 || bits == 24 || bits == 32)) return std::nullopt;
    const int stride = (width * bits / 8 + 3) & ~3;
    if (static_cast<long long>(offset) + static_cast<long long>(stride) * height > static_cast<long long>(bmp.size())) return std::nullopt;
    double r = 0, g = 0, b = 0;
    for (int y = 0; y < height; y++)
        for (int x = 0; x < width; x++) {
            int at;
            if (bits == 8)
                at = 14 + header + bmp[static_cast<std::size_t>(offset + y * stride + x)] * 4;
            else
                at = offset + y * stride + x * (bits / 8);
            if (at + 2 >= static_cast<int>(bmp.size())) return std::nullopt;
            b += bmp[static_cast<std::size_t>(at)];
            g += bmp[static_cast<std::size_t>(at + 1)];
            r += bmp[static_cast<std::size_t>(at + 2)];
        }
    const double count = static_cast<double>(width) * height;
    return Rgb{static_cast<float>(r / count), static_cast<float>(g / count), static_cast<float>(b / count)};
}

void SceneExporter::TintRoofBoard(std::vector<std::uint8_t>& band, Rgb roof) {
    double sum = 0;
    for (std::size_t at = 0; at < band.size(); at += 4) sum += (band[at] + band[at + 1] + band[at + 2]) / 3.0;
    const float mean = static_cast<float>(std::max(1.0, sum / static_cast<double>(band.size() / 4)));
    for (std::size_t at = 0; at < band.size(); at += 4) {
        const float shape = static_cast<float>(band[at] + band[at + 1] + band[at + 2]) / 3.0f / mean * RoofBoardShade;
        band[at] = ClampByte(roof.R * shape);
        band[at + 1] = ClampByte(roof.G * shape);
        band[at + 2] = ClampByte(roof.B * shape);
    }
}

std::optional<std::vector<std::uint8_t>> SceneExporter::RoofBoardBand(const std::vector<std::uint8_t>& rgba, int width, int height) {
    if (width < 1 || height < RoofBoardRows || static_cast<long long>(rgba.size()) < static_cast<long long>(width) * height * 4) return std::nullopt;
    std::vector<std::uint8_t> output(static_cast<std::size_t>(width * RoofBoardRows * 4));
    for (int x = 0; x < width; x++) {
        int bottom = -1;
        for (int y = height - 1; y >= 0 && bottom < 0; y--)
            if (rgba[static_cast<std::size_t>((y * width + x) * 4 + 3)] != 0) bottom = y;
        if (bottom < RoofBoardRows - 1) return std::nullopt;
        for (int row = 0; row < RoofBoardRows; row++) {
            const auto from = static_cast<std::size_t>(((bottom - RoofBoardRows + 1 + row) * width + x) * 4);
            const auto to = static_cast<std::size_t>((row * width + x) * 4);
            output[to] = rgba[from];
            output[to + 1] = rgba[from + 1];
            output[to + 2] = rgba[from + 2];
            output[to + 3] = 255;
        }
    }
    return output;
}

std::optional<SceneExporter::FlatImage> SceneExporter::FlattenWallObject(const std::vector<std::uint8_t>& rgba, int width, int height) {
    if (width < 2 || height < 2 || static_cast<long long>(rgba.size()) < static_cast<long long>(width) * height * 4) return std::nullopt;
    std::vector<int> tops(static_cast<std::size_t>(width));
    for (int x = 0; x < width; x++) {
        tops[static_cast<std::size_t>(x)] = -1;
        for (int y = 0; y < height; y++)
            if (rgba[static_cast<std::size_t>((y * width + x) * 4 + 3)] > 32) {
                tops[static_cast<std::size_t>(x)] = y;
                break;
            }
    }
    const auto shift = [](int x, int sign) { return sign * x / 2; };
    const auto spread = [&](int sign) {
        int low = INT32_MAX, high = INT32_MIN;
        for (int x = 0; x < width; x++) {
            if (tops[static_cast<std::size_t>(x)] < 0) continue;
            const int y = tops[static_cast<std::size_t>(x)] - shift(x, sign);
            low = std::min(low, y);
            high = std::max(high, y);
        }
        return static_cast<int>(static_cast<std::uint32_t>(high) - static_cast<std::uint32_t>(low));
    };
    const int direction = spread(1) <= spread(-1) ? 1 : -1;
    int lift = INT32_MIN;
    for (int x = 0; x < width; x++) lift = std::max(lift, -shift(x, direction));
    const int tall = height + width / 2 + 1;
    std::vector<std::uint8_t> flat(static_cast<std::size_t>(width * tall * 4));
    int minY = tall, maxY = -1, minX = width, maxX = -1;
    for (int x = 0; x < width; x++)
        for (int y = 0; y < height; y++) {
            const auto from = static_cast<std::size_t>((y * width + x) * 4);
            if (rgba[from + 3] == 0) continue;
            const int ty = y - shift(x, direction) - lift + width / 2;
            if (ty < 0 || ty >= tall) continue;
            std::memcpy(&flat[static_cast<std::size_t>((ty * width + x) * 4)], &rgba[from], 4);
            minY = std::min(minY, ty);
            maxY = std::max(maxY, ty);
            minX = std::min(minX, x);
            maxX = std::max(maxX, x);
        }
    if (maxY < 0) return std::nullopt;
    const int cropWidth = maxX - minX + 1, cropHeight = maxY - minY + 1;
    FlatImage image;
    image.Width = cropWidth;
    image.Height = cropHeight;
    image.Bytes.resize(static_cast<std::size_t>(cropWidth * cropHeight * 4));
    for (int y = 0; y < cropHeight; y++)
        std::memcpy(&image.Bytes[static_cast<std::size_t>(y * cropWidth * 4)], &flat[static_cast<std::size_t>(((minY + y) * width + minX) * 4)],
                    static_cast<std::size_t>(cropWidth * 4));
    return image;
}

std::pair<std::vector<std::uint8_t>, int> SceneExporter::ComposeDormerFront(const std::vector<std::uint8_t>& siding, int width, int height,
                                                                            const FlatImage& window, int sill) {
    const int composedHeight = std::max(height, sill + window.Height + 2);
    const int extra = composedHeight - height;
    std::vector<std::uint8_t> output(static_cast<std::size_t>(width * composedHeight * 4));
    for (int y = 0; y < composedHeight; y++) {
        const int sourceY = ((y - extra) % height + height) % height;
        std::memcpy(&output[static_cast<std::size_t>(y * width * 4)], &siding[static_cast<std::size_t>(sourceY * width * 4)], static_cast<std::size_t>(width * 4));
    }
    const int left = (width - window.Width) / 2;
    const int top = composedHeight - sill - window.Height;
    const std::uint8_t interior[3] = {34, 38, 48};
    for (int y = 0; y < window.Height; y++) {
        int first = -1, last = -1;
        for (int x = 0; x < window.Width; x++) {
            if (window.Bytes[static_cast<std::size_t>((y * window.Width + x) * 4 + 3)] <= 32) continue;
            if (first < 0) first = x;
            last = x;
        }
        for (int x = 0; x < window.Width; x++) {
            const int column = left + x;
            if (column < 0 || column >= width) continue;
            const auto to = static_cast<std::size_t>(((top + y) * width + column) * 4);
            if (first >= 0 && x > first && x < last)
                for (int c = 0; c < 3; c++) output[to + static_cast<std::size_t>(c)] = interior[c];
            const auto from = static_cast<std::size_t>((y * window.Width + x) * 4);
            const float alpha = static_cast<float>(window.Bytes[from + 3]) / 255.0f;
            for (int c = 0; c < 3; c++)
                output[to + static_cast<std::size_t>(c)] = static_cast<std::uint8_t>(
                    std::nearbyint(static_cast<float>(output[to + static_cast<std::size_t>(c)]) * (1 - alpha) +
                                   static_cast<float>(window.Bytes[from + static_cast<std::size_t>(c)]) * alpha));
        }
    }
    return {std::move(output), composedHeight};
}

}  // namespace SimsSimulation
