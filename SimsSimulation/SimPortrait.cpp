#include "Base/FloatClass.hpp"
#include "Base/GsImage.hpp"
#include "SimsSimulation/SimPortrait.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <numbers>

#include "Base/Exceptions.hpp"
#include "Base/Numerics.hpp"
#include "SimsEngine/Formats/IffFile.hpp"
#include "SimsSimulation/BitmapCodec.hpp"

namespace SimsSimulation {

using Base::Matrix4x4;
using Base::Vector2;
using Base::Vector3;

namespace {

struct Rgb {
    int R, G, B;
};
struct Px {
    int R = 0, G = 0, B = 0, A = 0;
};
struct Image {
    int Width, Height;
    Base::Bytes Rgba;
};
struct Triangle {
    Vector3 A, B, C;
    Vector2 Ta, Tb, Tc;
    Vector3 Na, Nb, Nc;
    std::shared_ptr<const Image> Texture;
};
using Shot = std::function<std::vector<Px>(int, int)>;
using Meshes = SimPortrait::Meshes;

constexpr Rgb RelationshipColours[] = {{208, 0, 0}, {136, 44, 40}, {64, 92, 88}, {32, 144, 72}, {0, 200, 56}};
constexpr Rgb Navy{0, 0, 82}, Speech{248, 252, 248}, Black{0, 0, 0}, Edge{0, 0, 248};

constexpr float BufferSize = 200.f;
constexpr float BufferCenter = 100.f;
constexpr float BufferPixelsPerBoneUnit = 118.35f;
constexpr int PortraitHeadWindow[4] = {76, 45, 122, 125};

constexpr float Pi = std::numbers::pi_v<float>;

// Math.Min / Math.Max on floats propagate NaN.
float MinF(float a, float b) { return a != a ? a : b != b ? b : (a < b ? a : b); }
float MaxF(float a, float b) { return a != a ? a : b != b ? b : (a > b ? a : b); }
// .NET 9 float-to-int conversion saturates and maps NaN to 0.
int ToInt(float value) {
    if (value != value) return 0;
    if (value >= 2147483648.f) return std::numeric_limits<int>::max();
    if (value <= -2147483648.f) return std::numeric_limits<int>::min();
    return static_cast<int>(value);
}

void Put(Base::Bytes& rgba, int width, int x, int y, Px pixel, Rgb back) {
    const std::size_t offset = (static_cast<std::size_t>(y) * static_cast<std::size_t>(width) + static_cast<std::size_t>(x)) * 4;
    rgba[offset] = static_cast<std::uint8_t>((pixel.R * pixel.A + back.R * (255 - pixel.A)) / 255);
    rgba[offset + 1] = static_cast<std::uint8_t>((pixel.G * pixel.A + back.G * (255 - pixel.A)) / 255);
    rgba[offset + 2] = static_cast<std::uint8_t>((pixel.B * pixel.A + back.B * (255 - pixel.A)) / 255);
    rgba[offset + 3] = 255;
}

std::shared_ptr<const Image> Decode(const Base::Bytes& data) {
    if (Base::GsImage::Is(data) || (data.size() >= 2 && data[0] == 'B' && data[1] == 'M')) {
        auto bitmap = BitmapCodec::Read(data);
        return std::make_shared<const Image>(Image{bitmap.Width, bitmap.Height, std::move(bitmap.Rgba)});
    }
    if (data.size() < 18 || !(data[2] == 2 || data[2] == 10) || !(data[16] == 24 || data[16] == 32))
        return std::make_shared<const Image>(Image{1, 1, {160, 160, 160, 255}});
    const int w = data[12] | data[13] << 8, h = data[14] | data[15] << 8, bytes = data[16] / 8;
    const bool topDown = (data[17] & 0x20) != 0;
    Base::Bytes output(static_cast<std::size_t>(w) * static_cast<std::size_t>(h) * 4);
    std::size_t position = 18 + data[0];
    int pixel = 0;
    const auto emit = [&](std::size_t at) {
        if (pixel >= w * h || at + static_cast<std::size_t>(bytes) > data.size()) {
            pixel++;
            return;
        }
        const int x = pixel % w, y = pixel / w, row = topDown ? y : h - 1 - y;
        const std::size_t target = (static_cast<std::size_t>(row) * static_cast<std::size_t>(w) + static_cast<std::size_t>(x)) * 4;
        output[target] = data[at + 2];
        output[target + 1] = data[at + 1];
        output[target + 2] = data[at];
        output[target + 3] = 255;
        pixel++;
    };
    while (pixel < w * h && position < data.size()) {
        if (data[2] == 2) {
            emit(position);
            position += static_cast<std::size_t>(bytes);
            continue;
        }
        const std::uint8_t header = data[position++];
        const int count = (header & 0x7F) + 1;
        if ((header & 0x80) != 0) {
            for (int i = 0; i < count; i++) emit(position);
            position += static_cast<std::size_t>(bytes);
        } else {
            for (int i = 0; i < count; i++) {
                emit(position);
                position += static_cast<std::size_t>(bytes);
            }
        }
    }
    return std::make_shared<const Image>(Image{w, h, std::move(output)});
}

std::vector<Px> RasterizeProjected(const std::vector<Triangle>& triangles, int width, int height, int w, int h,
                                   const std::function<Vector3(Vector3)>& screen) {
    const int samplesX = std::max(1, w / std::max(1, width));
    const int samplesY = std::max(1, h / std::max(1, height));
    const int sampleCount = samplesX * samplesY;
    const Vector3 light = Base::Normalize(Vector3{-0.35f, 0.45f, 1.f});
    struct Colour {
        float X = 0, Y = 0, Z = 0, W = 0;
    };
    std::vector<Colour> colour(static_cast<std::size_t>(w) * static_cast<std::size_t>(h));
    std::vector<float> depth(colour.size(), -std::numeric_limits<float>::infinity());
    for (const Triangle& triangle : triangles) {
        const Vector3 a = screen(triangle.A), b = screen(triangle.B), c = screen(triangle.C);
        const float area = (b.X - a.X) * (c.Y - a.Y) - (b.Y - a.Y) * (c.X - a.X);
        if (std::fabs(area) < 1e-6f) continue;
        const int minX = std::max(0, ToInt(std::floor(MinF(a.X, MinF(b.X, c.X)))));
        const int maxX = std::min(w - 1, ToInt(std::ceil(MaxF(a.X, MaxF(b.X, c.X)))));
        const int minY = std::max(0, ToInt(std::floor(MinF(a.Y, MinF(b.Y, c.Y)))));
        const int maxY = std::min(h - 1, ToInt(std::ceil(MaxF(a.Y, MaxF(b.Y, c.Y)))));
        for (int y = minY; y <= maxY; y++)
            for (int x = minX; x <= maxX; x++) {
                const float px = static_cast<float>(x) + 0.5f, py = static_cast<float>(y) + 0.5f;
                const float wa = ((b.X - px) * (c.Y - py) - (b.Y - py) * (c.X - px)) / area;
                const float wb = ((c.X - px) * (a.Y - py) - (c.Y - py) * (a.X - px)) / area;
                const float wc = 1 - wa - wb;
                if (wa < 0 || wb < 0 || wc < 0) continue;
                const float z = wa * a.Z + wb * b.Z + wc * c.Z;
                const std::size_t at = static_cast<std::size_t>(y) * static_cast<std::size_t>(w) + static_cast<std::size_t>(x);
                if (z <= depth[at]) continue;
                const Vector2 uv = triangle.Ta * wa + triangle.Tb * wb + triangle.Tc * wc;
                const Image& image = *triangle.Texture;
                const int tx = std::clamp(ToInt(uv.X * static_cast<float>(image.Width)), 0, image.Width - 1);
                const int ty = std::clamp(ToInt(uv.Y * static_cast<float>(image.Height)), 0, image.Height - 1);
                const std::size_t texel = (static_cast<std::size_t>(ty) * static_cast<std::size_t>(image.Width) + static_cast<std::size_t>(tx)) * 4;
                const Vector3 mixed = triangle.Na * wa + triangle.Nb * wb + triangle.Nc * wc;
                const Vector3 normal = Base::Normalize(mixed);
                const float shade = MinF(1.1f, 0.7f + 0.45f * MaxF(0.f, Base::Dot(normal, light)));
                depth[at] = z;
                colour[at] = Colour{static_cast<float>(image.Rgba[texel]) * shade, static_cast<float>(image.Rgba[texel + 1]) * shade,
                                    static_cast<float>(image.Rgba[texel + 2]) * shade, 1.f};
            }
    }
    std::vector<Px> result(static_cast<std::size_t>(width) * static_cast<std::size_t>(height));
    for (int y = 0; y < height; y++)
        for (int x = 0; x < width; x++) {
            Colour sum;
            for (int sy = 0; sy < samplesY; sy++)
                for (int sx = 0; sx < samplesX; sx++) {
                    const Colour sample = colour[static_cast<std::size_t>((y * samplesY + sy) * w + x * samplesX + sx)];
                    sum.X += sample.X * sample.W;
                    sum.Y += sample.Y * sample.W;
                    sum.Z += sample.Z * sample.W;
                    sum.W += sample.W;
                }
            const float coverage = sum.W / static_cast<float>(sampleCount);
            result[static_cast<std::size_t>(y * width + x)] =
                sum.W > 0 ? Px{ToInt(MinF(255.f, sum.X / sum.W)), ToInt(MinF(255.f, sum.Y / sum.W)), ToInt(MinF(255.f, sum.Z / sum.W)),
                               ToInt(coverage * 255.f)}
                          : Px{};
        }
    return result;
}

std::vector<Vector3> ExtractHeadPoints(const Meshes& meshes) {
    std::vector<Vector3> head;
    for (const auto& mesh : meshes)
        for (std::size_t index = 0; index < mesh.Positions.size(); index++)
            if (mesh.OnHead[index]) head.push_back(mesh.Positions[index]);
    if (head.empty()) throw Base::InvalidDataException("The Sim has no head geometry");
    return head;
}

Vector3 ComputeBoundsCenter(const std::vector<Vector3>& points) {
    float left = points[0].X, right = points[0].X, top = points[0].Y, chin = points[0].Y, front = points[0].Z, back = points[0].Z;
    for (const auto& p : points) {
        left = MinF(left, p.X);
        right = MaxF(right, p.X);
        top = MaxF(top, p.Y);
        chin = MinF(chin, p.Y);
        front = MaxF(front, p.Z);
        back = MinF(back, p.Z);
    }
    return Vector3{(left + right) * 0.5f, (top + chin) * 0.5f, (front + back) * 0.5f};
}

// Adds every triangle of the meshes; head vertices are collected into headPoints when it is given.
void BuildTriangles(const Meshes& meshes, const std::function<Vector3(Vector3)>& place, const Matrix4x4& view, std::vector<Triangle>& triangles,
                    std::vector<Vector3>* headPoints) {
    for (const auto& mesh : meshes) {
        const auto texture = Decode(*mesh.Texture);
        std::vector<Vector3> points(mesh.Positions.size()), normals(mesh.Positions.size());
        for (std::size_t index = 0; index < points.size(); index++) {
            points[index] = Base::Transform(place(mesh.Positions[index]), view);
            normals[index] = Base::TransformNormal(mesh.Normals[index], view);
            if (headPoints != nullptr && mesh.OnHead[index]) headPoints->push_back(points[index]);
        }
        for (const auto& [a, b, c] : mesh.Faces) {
            const auto ia = static_cast<std::size_t>(a), ib = static_cast<std::size_t>(b), ic = static_cast<std::size_t>(c);
            triangles.push_back(Triangle{points.at(ia), points.at(ib), points.at(ic), mesh.UVs.at(ia), mesh.UVs.at(ib), mesh.UVs.at(ic),
                                         normals.at(ia), normals.at(ib), normals.at(ic), texture});
        }
    }
}

Shot RasterizeFixedHeadWindow(std::vector<Triangle> triangles, float headScale) {
    const float worldToBuffer = (BufferPixelsPerBoneUnit * 3.f) / MaxF(1e-4f, headScale);
    return [triangles = std::move(triangles), worldToBuffer](int width, int height) {
        constexpr int Samples = 4;
        const int w = width * Samples, h = height * Samples;
        int left = PortraitHeadWindow[0], top = PortraitHeadWindow[1], right = PortraitHeadWindow[2], bottom = PortraitHeadWindow[3];
        const float targetAspect = static_cast<float>(width) / static_cast<float>(std::max(1, height));
        const int cropWidth = right - left;
        const int cropHeight = bottom - top;
        const float cropAspect = static_cast<float>(cropWidth) / static_cast<float>(cropHeight);
        if (cropAspect < targetAspect) {
            const int expandedWidth = std::min(static_cast<int>(BufferSize), ToInt(static_cast<float>(cropHeight) * targetAspect));
            int remaining = expandedWidth - cropWidth;
            while (remaining > 1 && left > 0 && right < static_cast<int>(BufferSize)) {
                left--;
                right++;
                remaining -= 2;
            }
            while (remaining > 0 && right < static_cast<int>(BufferSize)) {
                right++;
                remaining--;
            }
        } else if (cropAspect > targetAspect) {
            const int expandedHeight = std::min(static_cast<int>(BufferSize), ToInt(static_cast<float>(cropWidth) / targetAspect));
            int remaining = expandedHeight - cropHeight;
            while (remaining > 1 && top > 0 && bottom < static_cast<int>(BufferSize)) {
                top--;
                bottom++;
                remaining -= 2;
            }
            while (remaining > 0 && bottom < static_cast<int>(BufferSize)) {
                bottom++;
                remaining--;
            }
        }
        const float scaleX = static_cast<float>(w) / static_cast<float>(std::max(1, right - left));
        const float scaleY = static_cast<float>(h) / static_cast<float>(std::max(1, bottom - top));
        return RasterizeProjected(triangles, width, height, w, h, [&](Vector3 p) {
            const float bufX = BufferCenter + p.X * worldToBuffer;
            const float bufY = BufferCenter - p.Y * worldToBuffer;
            return Vector3{(bufX - static_cast<float>(left)) * scaleX, (bufY - static_cast<float>(top)) * scaleY, p.Z};
        });
    };
}

Shot Rasterize(std::vector<Triangle> triangles, const std::vector<Vector3>& headPoints) {
    if (headPoints.empty()) throw Base::InvalidDataException("The Sim has no head geometry");
    float left = headPoints[0].X, right = headPoints[0].X, top = headPoints[0].Y, chin = headPoints[0].Y;
    for (const auto& p : headPoints) {
        left = MinF(left, p.X);
        right = MaxF(right, p.X);
        top = MaxF(top, p.Y);
        chin = MinF(chin, p.Y);
    }
    return [triangles = std::move(triangles), left, right, top, chin](int width, int height) {
        constexpr int Samples = 4;
        const int w = width * Samples, h = height * Samples;
        // Top-align human heads, but vertically center width-clamped heads (e.g. pets).
        const float heightSpan = MaxF(1e-4f, top - chin);
        const float widthSpan = MaxF(1e-4f, right - left);
        const float scale = MinF(static_cast<float>(h) / (heightSpan * 1.04f), static_cast<float>(w) / (widthSpan * 1.08f));
        const float offsetY = MaxF(static_cast<float>(h) * 0.01f, (static_cast<float>(h) - heightSpan * scale) * 0.5f);
        const float centreX = (left + right) / 2;
        return RasterizeProjected(triangles, width, height, w, h, [&](Vector3 p) {
            return Vector3{static_cast<float>(w) / 2.f + (p.X - centreX) * scale, offsetY + (top - p.Y) * scale, p.Z};
        });
    };
}

Matrix4x4 ViewMatrix(float yaw, float pitch) {
    const float yawRad = yaw * Pi / 180.f;
    const float pitchRad = pitch * Pi / 180.f;
    return Matrix4x4::CreateRotationX(-pitchRad) * Matrix4x4::CreateRotationY(yawRad);
}

Shot PrepareShot(const Meshes& meshes, float yaw, float pitch, bool useFixedHeadWindow) {
    const auto unrotatedHead = ExtractHeadPoints(meshes);
    std::optional<Vector3> headOrigin;
    if (useFixedHeadWindow)
        for (const auto& mesh : meshes)
            if (mesh.HeadOrigin) {
                headOrigin = mesh.HeadOrigin;
                break;
            }
    float headScale = 0.f;
    for (const auto& mesh : meshes)
        if (mesh.HeadScale > 0.f) {
            headScale = mesh.HeadScale;
            break;
        }
    if (headScale <= 0.f) headScale = 1.f;
    const Vector3 pivot = headOrigin ? *headOrigin : ComputeBoundsCenter(unrotatedHead);
    const Matrix4x4 view = ViewMatrix(yaw, pitch);
    std::vector<Triangle> triangles;
    std::vector<Vector3> headPoints;
    BuildTriangles(meshes, [&](Vector3 p) { return p - pivot; }, view, triangles, &headPoints);
    return headOrigin ? RasterizeFixedHeadWindow(std::move(triangles), headScale) : Rasterize(std::move(triangles), headPoints);
}

Base::Bytes Strip(const Shot& shot, int width, int height, int frames, const std::function<Rgb(int)>& background) {
    const auto pixels = shot(width, height);
    Base::Bytes rgba(static_cast<std::size_t>(width) * static_cast<std::size_t>(frames) * static_cast<std::size_t>(height) * 4);
    for (int frame = 0; frame < frames; frame++) {
        const Rgb back = background(frame);
        for (int y = 0; y < height; y++)
            for (int x = 0; x < width; x++)
                Put(rgba, width * frames, frame * width + x, y, pixels[static_cast<std::size_t>(y * width + x)], back);
    }
    return BitmapCodec::Write(width * frames, height, rgba);
}

Base::Bytes Bordered(const Shot& shot, int size) {
    const auto pixels = shot(size - 2, size - 2);
    Base::Bytes rgba(static_cast<std::size_t>(size) * static_cast<std::size_t>(size) * 4);
    for (int y = 0; y < size; y++)
        for (int x = 0; x < size; x++) {
            const bool edge = x == 0 || y == 0 || x == size - 1 || y == size - 1;
            Put(rgba, size, x, y, edge ? Px{} : pixels[static_cast<std::size_t>((y - 1) * (size - 2) + x - 1)], edge ? Edge : Black);
        }
    return BitmapCodec::Write(size, size, rgba);
}

std::vector<Px> RenderPieHeadMeshes(const Meshes& meshes, float yaw, float pitch, int width, int height, int resolutionScale) {
    const auto unrotatedHead = ExtractHeadPoints(meshes);
    std::optional<Vector3> bonePivot;
    for (const auto& mesh : meshes)
        if (mesh.HeadPivot) {
            bonePivot = mesh.HeadPivot;
            break;
        }
    float boneHeight = 0.f;
    for (const auto& mesh : meshes)
        if (mesh.HeadHeight > 0.f) {
            boneHeight = mesh.HeadHeight;
            break;
        }
    const Vector3 pivot = bonePivot ? *bonePivot : ComputeBoundsCenter(unrotatedHead);
    float headHeight = boneHeight;
    if (!(boneHeight > 0.f)) {
        float maxY = unrotatedHead[0].Y, minY = unrotatedHead[0].Y;
        for (const auto& p : unrotatedHead) {
            maxY = MaxF(maxY, p.Y);
            minY = MinF(minY, p.Y);
        }
        headHeight = maxY - minY;
    }
    const Matrix4x4 view = ViewMatrix(yaw, pitch);
    std::vector<Triangle> triangles;
    BuildTriangles(meshes, [&](Vector3 p) { return p - pivot; }, view, triangles, nullptr);

    const int samples = resolutionScale >= 2 ? 2 : 4;
    constexpr float NominalHeadFrameHeight = 58.f;
    const int w = width * samples, h = height * samples;
    const float scale = (NominalHeadFrameHeight * static_cast<float>(resolutionScale) * static_cast<float>(samples)) / (headHeight * 1.04f);
    return RasterizeProjected(triangles, width, height, w, h, [&](Vector3 p) {
        return Vector3{static_cast<float>(w) * 0.5f + p.X * scale, static_cast<float>(h) * 0.5f - p.Y * scale, p.Z};
    });
}

std::vector<Px> RenderHeadMeshes(const Meshes& meshes, float yaw, float pitch, int width, int height) {
    const auto unrotatedHead = ExtractHeadPoints(meshes);
    const Vector3 pivot = ComputeBoundsCenter(unrotatedHead);
    const Matrix4x4 view = ViewMatrix(yaw, pitch);
    std::vector<Triangle> triangles;
    std::vector<Vector3> headPoints;
    BuildTriangles(meshes, [&](Vector3 p) { return p - pivot; }, view, triangles, &headPoints);
    return Rasterize(std::move(triangles), headPoints)(width, height);
}

}  // namespace

Base::Bytes SimPortrait::FaceBitmap(const Meshes& meshes) {
    return Strip(PrepareShot(meshes, 0, 0, true), 35, 41, 1, [](int) { return Navy; });
}

SimsEngine::Formats::IffFile SimPortrait::WithPortraits(SimsEngine::Formats::IffFile iff, const Meshes& meshes) {
    const Shot front = PrepareShot(meshes, 0, 0, true);
    const Shot turned = PrepareShot(meshes, -5, 18, false);
    struct Chunk {
        std::uint16_t Id;
        const char* Label;
        Base::Bytes Data;
    };
    std::vector<Chunk> chunks;
    chunks.push_back({2002, "faces", Strip(front, 35, 41, 3, [](int) { return Navy; })});
    chunks.push_back({2003, "rel. images", Strip(front, 40, 40, 5, [](int frame) { return RelationshipColours[frame]; })});
    chunks.push_back({2004, "thumbnail", Bordered(front, 25)});
    chunks.push_back({2005, "speech_med", Strip(turned, 16, 16, 1, [](int) { return Speech; })});
    chunks.push_back({2006, "speech_large", Strip(turned, 32, 32, 1, [](int) { return Speech; })});
    const auto bmpType = SimsEngine::Formats::ResourceType::Parse("BMP_");
    for (auto& chunk : chunks) iff = iff.WithAddedOrReplacedChunk(bmpType, chunk.Id, Base::ReadOnlyMemory(std::move(chunk.Data)), 0, chunk.Label);
    return iff;
}

Base::Bytes SimPortrait::PieHeadPreview(const Meshes& meshes, float yaw, float pitch, int resolutionScale) {
    if (!Base::IsFinite(yaw) || !Base::IsFinite(pitch) || std::fabs(yaw) > 60 || std::fabs(pitch) > 75)
        throw Base::ArgumentException("Invalid pie head orientation");
    const int clampedScale = std::clamp(resolutionScale, 1, 2);
    const int outW = PieHeadWidth * clampedScale;
    const int outH = PieHeadHeight * clampedScale;
    const auto pixels = RenderPieHeadMeshes(meshes, yaw, pitch, outW, outH, clampedScale);
    Base::Bytes rgba(pixels.size() * 4);
    for (std::size_t index = 0; index < pixels.size(); index++) {
        rgba[index * 4] = static_cast<std::uint8_t>(pixels[index].R);
        rgba[index * 4 + 1] = static_cast<std::uint8_t>(pixels[index].G);
        rgba[index * 4 + 2] = static_cast<std::uint8_t>(pixels[index].B);
        rgba[index * 4 + 3] = static_cast<std::uint8_t>(pixels[index].A);
    }
    return rgba;
}

std::tuple<int, int, Base::Bytes> SimPortrait::SpeechIcon(const Meshes& meshes, int size) {
    if (size < 1 || size > 128) throw Base::ArgumentException("Invalid speech image size");
    const auto pixels = RenderHeadMeshes(meshes, -5, 18, size, size);
    Base::Bytes rgba(static_cast<std::size_t>(size) * static_cast<std::size_t>(size) * 4);
    for (std::size_t index = 0; index < pixels.size(); index++)
        Put(rgba, size, static_cast<int>(index % static_cast<std::size_t>(size)), static_cast<int>(index / static_cast<std::size_t>(size)), pixels[index],
            Rgb{255, 255, 255});
    return {size, size, std::move(rgba)};
}

}  // namespace SimsSimulation
