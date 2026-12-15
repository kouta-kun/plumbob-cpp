// C++ half of the small self-contained checks (mode `sort`): same generator and output as MiscDump.cs.
#include <cstdint>
#include <cstdio>
#include <vector>

#include <cstdlib>
#include <cstring>

#include "Base/Sort.hpp"
#include "SimsSimulation/BitmapCodec.hpp"
#include "SimsSimulation/LotCamera.hpp"
#include "SimsSimulation/SceneDepth.hpp"
#include "SimsSimulation/SpriteArt.hpp"
#include "SimsSimulation/TerrainColors.hpp"

void DumpSort() {
    std::uint64_t state = 0x2545F4914F6CDD1DULL;
    const auto next = [&](int bound) {
        state ^= state << 13;
        state ^= state >> 7;
        state ^= state << 17;
        return static_cast<int>(state % static_cast<std::uint64_t>(bound));
    };
    struct Item {
        int Key;
        int Id;
    };
    for (int size = 0; size <= 300; size += (size < 40 ? 1 : 7)) {
        for (const int keys : {2, 5, 50, 100000}) {
            std::vector<Item> items;
            for (int i = 0; i < size; i++) items.push_back({next(keys), i});
            Base::DotNetSort(std::span<Item>(items), [](const Item& a, const Item& b) { return a.Key < b.Key ? -1 : a.Key > b.Key ? 1 : 0; });
            std::printf("%d %d:", size, keys);
            for (const auto& item : items) std::printf(" %d", item.Id);
            std::printf("\n");
        }
    }
}

namespace {
std::uint64_t Hash = 14695981039346656037ULL;
void Mix(std::uint64_t value) { Hash = (Hash ^ value) * 1099511628211ULL; }
void MixBytes(const Base::Bytes& bytes) {
    Mix(bytes.size());
    for (const auto b : bytes) Mix(b);
}
bool Raw = false;
void MixFloat(float value) {
    std::uint32_t bits;
    std::memcpy(&bits, &value, sizeof bits);
    Mix(bits);
    if (Raw) std::printf("%08x\n", bits);
}
void Line(const std::string& name) {
    std::printf("%s %016llx\n", name.c_str(), static_cast<unsigned long long>(Hash));
    Hash = 14695981039346656037ULL;
}
}  // namespace

void DumpLeaf() {
    using SimsSimulation::SpriteArt;
    std::uint64_t state = 0x9E3779B97F4A7C15ULL;
    const auto next = [&](int bound) {
        state ^= state << 13;
        state ^= state >> 7;
        state ^= state << 17;
        return static_cast<int>(state % static_cast<std::uint64_t>(bound));
    };
    for (int round = 0; round < 40; round++) {
        std::vector<SpriteArt::Frame> frames;
        struct Color { int R, G, B; };
        std::vector<Color> colors;
        const int colorCount = 3 + next(200);
        for (int i = 0; i < colorCount; i++) {
            const int r = next(256);
            const int g = next(256);
            const int b = next(256);
            colors.push_back({r, g, b});
        }
        const int frameCount = 1 + next(3);
        for (int f = 0; f < frameCount; f++) {
            const int w = 1 + next(24);
            const int h = 1 + next(24);
            SpriteArt::Frame frame;
            frame.Width = w;
            frame.Height = h;
            frame.X = static_cast<std::int16_t>(next(100) - 50);
            frame.Y = static_cast<std::int16_t>(next(100) - 50);
            frame.Rgba.assign(static_cast<std::size_t>(w * h * 4), 0);
            frame.Depth.assign(static_cast<std::size_t>(w * h), 0);
            for (int i = 0; i < w * h; i++) {
                const int kind = next(10);
                const Color c = colors[static_cast<std::size_t>(next(static_cast<int>(colors.size())))];
                const auto at = static_cast<std::size_t>(i) * 4;
                frame.Rgba[at] = static_cast<std::uint8_t>(c.R);
                frame.Rgba[at + 1] = static_cast<std::uint8_t>(c.G);
                frame.Rgba[at + 2] = static_cast<std::uint8_t>(c.B);
                frame.Rgba[at + 3] = kind < 3 ? 0 : kind < 5 ? static_cast<std::uint8_t>(1 + next(254)) : 255;
                frame.Depth[static_cast<std::size_t>(i)] = kind < 3 ? 255 : static_cast<std::uint8_t>(next(255));
            }
            frames.push_back(std::move(frame));
        }
        std::vector<const SpriteArt::Frame*> pointers;
        for (const auto& frame : frames) pointers.push_back(&frame);
        const auto palette = SpriteArt::Quantize(pointers);
        MixBytes(palette);
        const auto encoded = SpriteArt::EncodeSprite(frames, 7, palette);
        MixBytes(encoded);
        const auto decoded = SpriteArt::DecodeSprite(encoded, [&](std::uint16_t id) -> std::optional<Base::Bytes> {
            if (id == 7) return palette;
            return std::nullopt;
        });
        Mix(decoded.DefaultPalette);
        for (const auto& frame : decoded.Frames) {
            Mix(static_cast<std::uint64_t>(frame.Width));
            Mix(static_cast<std::uint64_t>(frame.Height));
            Mix(static_cast<std::uint16_t>(frame.X));
            Mix(static_cast<std::uint16_t>(frame.Y));
            MixBytes(frame.Rgba);
            MixBytes(frame.Depth);
        }
        SpriteArt::Frame fill;
        fill.Width = frames[0].Width;
        fill.Height = frames[0].Height;
        fill.Rgba = frames[0].Rgba;
        fill.Depth.assign(frames[0].Depth.size(), 0);
        SpriteArt::FillDepth(fill, frames[0].Depth, frames[0].Rgba);
        MixBytes(fill.Depth);
        const auto png = SpriteArt::WritePng(frames[0].Width, frames[0].Height, frames[0].Rgba, false);
        const auto read = SpriteArt::ReadPng(png, "test");
        Mix(static_cast<std::uint64_t>(read.Width));
        Mix(static_cast<std::uint64_t>(read.Height));
        MixBytes(read.Rgba);
        const auto gray = SpriteArt::WritePng(frames[0].Width, frames[0].Height, frames[0].Depth, true);
        MixBytes(SpriteArt::ReadPng(gray, "gray").Rgba);
        const auto bmp = SimsSimulation::BitmapCodec::Write(frames[0].Width, frames[0].Height, frames[0].Rgba);
        MixBytes(bmp);
        const auto bitmap = SimsSimulation::BitmapCodec::Read(bmp);
        Mix(static_cast<std::uint64_t>(bitmap.Width));
        Mix(static_cast<std::uint64_t>(bitmap.Height));
        MixBytes(bitmap.Rgba);
        Line("sprite" + std::to_string(round));
    }
    for (int orientation = -1; orientation < 6; orientation++) {
        const SimsSimulation::LotCamera camera(orientation, 64, 48);
        Mix(static_cast<std::uint64_t>(camera.Orientation()));
        for (int i = 0; i < 50; i++) {
            const float x = static_cast<float>(next(6400)) / 100.0f;
            const float y = static_cast<float>(next(4800)) / 100.0f;
            const float z = static_cast<float>(next(500)) / 100.0f;
            auto p = camera.CameraPoint(x, y);
            MixFloat(p.X); MixFloat(p.Y);
            p = camera.SourcePoint(x, y);
            MixFloat(p.X); MixFloat(p.Y);
            p = camera.SourceVector(x, y);
            MixFloat(p.X); MixFloat(p.Y);
            p = camera.Project(x, y, z);
            MixFloat(p.X); MixFloat(p.Y);
            p = camera.TexturePoint(x / 64, y / 48);
            MixFloat(p.X); MixFloat(p.Y);
            const auto n = camera.CameraNormal({x, y, z});
            MixFloat(n.X); MixFloat(n.Y); MixFloat(n.Z);
            MixFloat(camera.DepthOrder(x, y));
            MixFloat(camera.Depth(x, y, z));
            const auto depth = camera.SpriteDepth(x, y, z);
            MixFloat(depth.first); MixFloat(depth.second);
            const auto tile = camera.SourceTile(static_cast<int>(x), static_cast<int>(y));
            Mix(static_cast<std::uint64_t>(tile.first));
            Mix(static_cast<std::uint64_t>(tile.second));
            Mix(static_cast<std::uint64_t>(camera.SourceWallDirection(i % 4)));
            const int flags = next(256);
            Mix(static_cast<std::uint64_t>(camera.RotateJunction(flags)));
            Mix(static_cast<std::uint64_t>(camera.UnrotateJunction(flags)));
            Mix(static_cast<std::uint64_t>(camera.CameraJunction(flags)));
        }
        Line("camera" + std::to_string(orientation));
    }
    for (int i = 0; i < 200; i++) {
        const auto channel = [&] { return static_cast<std::uint8_t>(next(256)); };
        SimsSimulation::TerrainColor a;
        a.R = channel(); a.G = channel(); a.B = channel();
        SimsSimulation::TerrainColor b;
        b.R = channel(); b.G = channel(); b.B = channel();
        const float t = static_cast<float>(next(1400)) / 1000.0f - 0.2f;
        const auto c = SimsSimulation::TerrainColor::Lerp(a, b, t);
        Mix(c.R); Mix(c.G); Mix(c.B);
        const float px = static_cast<float>(next(300));
        const float py = static_cast<float>(next(300));
        const float pz = static_cast<float>(next(10));
        MixFloat(SimsSimulation::SceneDepth::Project(px, py, pz));
    }
    Line("terrain");

    using namespace Base;
    Raw = std::getenv("NUM_RAW") != nullptr;
    const auto f = [&] { return static_cast<float>(next(200001) - 100000) / 7919.0f; };
    const auto v3 = [&](Vector3 v) { MixFloat(v.X); MixFloat(v.Y); MixFloat(v.Z); };
    const auto v2 = [&](Vector2 v) { MixFloat(v.X); MixFloat(v.Y); };
    const auto q4 = [&](Quaternion q) { MixFloat(q.X); MixFloat(q.Y); MixFloat(q.Z); MixFloat(q.W); };
    const auto mat = [&](const Matrix4x4& m) {
        for (const float v : {m.M11, m.M12, m.M13, m.M14, m.M21, m.M22, m.M23, m.M24, m.M31, m.M32, m.M33, m.M34, m.M41, m.M42, m.M43, m.M44}) MixFloat(v);
    };
    for (int i = 0; i < 400; i++) {
        Vector3 a, b;
        a.X = f(); a.Y = f(); a.Z = f();
        b.X = f(); b.Y = f(); b.Z = f();
        Vector2 a2, b2;
        a2.X = f(); a2.Y = f();
        b2.X = f(); b2.Y = f();
        const float t = static_cast<float>(next(1001)) / 1000.0f;
        v3(a + b); v3(a - b); v3(-a); v3(a * t); v3(a / (t + 0.5f)); MixFloat(Dot(a, b)); MixFloat(LengthSquared(a)); MixFloat(Length(a));
        MixFloat(Distance(a, b)); MixFloat(DistanceSquared(a, b)); v3(Normalize(a)); v3(Cross(a, b)); v3(Lerp(a, b, t));
        v2(a2 + b2); v2(a2 - b2); v2(a2 * t); MixFloat(Dot(a2, b2)); MixFloat(Distance(a2, b2)); MixFloat(DistanceSquared(a2, b2)); v2(Normalize(a2));
        Quaternion qa, qb;
        qa.X = f(); qa.Y = f(); qa.Z = f(); qa.W = f();
        qb.X = f(); qb.Y = f(); qb.Z = f(); qb.W = f();
        q4(qa * qb); q4(Conjugate(qa)); q4(Normalize(qa)); MixFloat(Length(qa));
        const Quaternion qn = Normalize(qb);
        const Matrix4x4 rot = Matrix4x4::CreateFromQuaternion(qn);
        mat(rot);
        const float angle = f() / 50.0f;
        const float angleY = f() / 50.0f;
        const float angleZ = f() / 50.0f;
        const Matrix4x4 m1 = Matrix4x4::CreateRotationX(angle) * Matrix4x4::CreateRotationY(angleY) * Matrix4x4::CreateRotationZ(angleZ);
        mat(m1);
        Vector3 scale;
        scale.X = f(); scale.Y = f(); scale.Z = f();
        const Matrix4x4 m2 = Matrix4x4::CreateScale(scale) * Matrix4x4::CreateTranslation(a) * rot;
        mat(m2); mat(Matrix4x4::Transpose(m2)); mat(Matrix4x4::CreateScale(t));
        v3(Transform(a, m2)); v3(TransformNormal(b, m1));
    }
    Line("numerics");
}
