// The PS2's Graphics Synthesizer behind SimsSDL/GL1.hpp: the fixed-function backend of GL1.cpp, drawing with GS
// registers. gsKit sets the video mode up and keeps textures in VRAM (its texture manager); the primitives are written
// here as register packets. LotRenderer is unchanged.
//
// Textures are kept in main memory as 4 or 8 bit indices with a palette (straight alpha). A picture with more than 256
// colours is reduced to 256 by median cut. As in GL1.cpp there is no per-pixel shader: depth sprites draw in list order,
// and their depth is written only under the avatars (a rectangle each), as runs of equal depth, just before those are
// drawn.
#include <gsKit.h>
#include <gsInline.h>
#include <gsTexManager.h>
#include <dmaKit.h>
#include <delaythread.h>
#include <kernel.h>
#include <malloc.h>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <map>
#include <memory>
#include <vector>

#include "SimsSDL/Core/CachedPow.hpp"
#include "SimsSDL/GL1.hpp"
#include "ps2/gs.hpp"
#include "ps2/vu1.hpp"

namespace SimsSDL::GL1 {

namespace {

GSGLOBAL* g_gs = nullptr;
bool g_active = false;
Stats g_stats;

using Program = GPUContext::Program;
using DepthMode = GPUContext::DepthMode;

// --- textures ------------------------------------------------------------------------------------------------------

struct Texture {
    GSTEXTURE Gs{};  // Width and Height are the padded size the indices are laid out in
    int Width = 0, Height = 0;  // of the picture
    std::uint8_t* Indices = nullptr;
    std::uint32_t* Clut = nullptr;
    bool Narrow = false;  // 4 bit
    ~Texture() {
        std::free(Indices);
        std::free(Clut);
    }
};
std::vector<std::unique_ptr<Texture>> g_textures;
std::vector<std::uint32_t> g_freeNames;
std::uint64_t g_textureBytes = 0;

Texture* Find(std::uint32_t name) { return name && name <= g_textures.size() ? g_textures[name - 1].get() : nullptr; }

// The order a 256 entry palette is read in.
constexpr int Swizzled(int i) { return (i & 0xE7) | ((i & 0x08) << 1) | ((i & 0x10) >> 1); }

std::size_t Bytes(const Texture& t) {
    const auto pixels = static_cast<std::size_t>(t.Gs.Width) * t.Gs.Height;
    return t.Narrow ? pixels / 2 : pixels;
}

// Lays indices out for the GS: padded to whole quadwords, 4 bit ones packed with the left pixel in the low half.
void Store(Texture& t, const std::vector<std::uint8_t>& indices, int width, int height, int colours) {
    t.Width = width;
    t.Height = height;
    t.Narrow = colours <= 16;
    const int unit = t.Narrow ? 32 : 16;
    const int padded = (width + unit - 1) / unit * unit;
    t.Gs.Width = static_cast<u32>(padded);
    t.Gs.Height = static_cast<u32>(height);
    t.Gs.PSM = t.Narrow ? GS_PSM_T4 : GS_PSM_T8;
    const std::size_t size = (Bytes(t) + 15) & ~std::size_t{15};
    std::free(t.Indices);
    t.Indices = static_cast<std::uint8_t*>(memalign(128, size));
    if (!t.Indices) throw Base::InvalidOperationException("out of memory for a texture");
    for (int y = 0; y < height; y++) {
        const auto* row = &indices[static_cast<std::size_t>(y) * width];
        if (t.Narrow) {
            auto* out = t.Indices + static_cast<std::size_t>(y) * padded / 2;
            for (int x = 0; x < padded; x += 2) {
                const auto low = row[std::min(x, width - 1)], high = row[std::min(x + 1, width - 1)];
                out[x / 2] = static_cast<std::uint8_t>(low | (high << 4));
            }
        } else {
            auto* out = t.Indices + static_cast<std::size_t>(y) * padded;
            std::memcpy(out, row, static_cast<std::size_t>(width));
            std::memset(out + width, row[width - 1], static_cast<std::size_t>(padded - width));
        }
    }
    SyncDCache(t.Indices, t.Indices + size);
    t.Gs.Mem = reinterpret_cast<u32*>(t.Indices);
    gsKit_setup_tbw(&t.Gs);
}

int IndexAt(const Texture& t, int x, int y) {
    if (t.Narrow) {
        const auto byte = t.Indices[static_cast<std::size_t>(y) * t.Gs.Width / 2 + x / 2];
        return x & 1 ? byte >> 4 : byte & 15;
    }
    return t.Indices[static_cast<std::size_t>(y) * t.Gs.Width + x];
}

// The GS palette entry of a premultiplied pixel: straight colour, alpha up to 0x80.
std::uint32_t Entry(const std::uint8_t* p) {
    const unsigned a = p[3];
    if (a == 0) return 0;
    const auto straight = [a](unsigned c) { return std::min(255u, (c * 255 + a / 2) / a); };
    return straight(p[0]) | (straight(p[1]) << 8) | (straight(p[2]) << 16) | (((a * 128 + 127) / 255) << 24);
}

int Channel(std::uint32_t colour, int c) { return static_cast<int>((colour >> (c * 8)) & 255); }

// Up to 256 colours for a picture that has more: median cut over its colours rounded to 4 bits a channel.
void Quantize(const std::vector<std::uint32_t>& pixels, std::vector<std::uint8_t>& indices, std::uint32_t* palette) {
    struct Bucket {
        std::uint32_t Count, Sum[4];
    };
    std::vector<std::uint16_t> slot(65536, 0);
    std::vector<Bucket> buckets;
    const auto key = [](std::uint32_t c) {
        return ((c >> 4) & 0xF) | ((c >> 8) & 0xF0) | ((c >> 12) & 0xF00) | ((std::min(c >> 24, 127u) >> 3) << 12);
    };
    for (const auto pixel : pixels) {
        auto& at = slot[key(pixel)];
        if (!at) {
            if (buckets.size() == 65535) continue;
            buckets.push_back({});
            at = static_cast<std::uint16_t>(buckets.size());
        }
        auto& bucket = buckets[at - 1];
        bucket.Count++;
        for (int c = 0; c < 4; c++) bucket.Sum[c] += static_cast<std::uint32_t>(Channel(pixel, c));
    }
    const auto value = [&](std::uint16_t b, int c) { return static_cast<int>(buckets[b].Sum[c] / buckets[b].Count); };
    std::vector<std::uint16_t> order(buckets.size());
    for (std::size_t i = 0; i < order.size(); i++) order[i] = static_cast<std::uint16_t>(i);
    struct Box {
        std::size_t First, Last;
        int Widest;
        std::uint64_t Score;
    };
    const auto measure = [&](std::size_t first, std::size_t last) {
        int low[4] = {255, 255, 255, 255}, high[4] = {0, 0, 0, 0};
        std::uint64_t count = 0;
        for (std::size_t i = first; i < last; i++) {
            count += buckets[order[i]].Count;
            for (int c = 0; c < 4; c++) {
                const int v = value(order[i], c);
                low[c] = std::min(low[c], v);
                high[c] = std::max(high[c], v);
            }
        }
        int widest = 0;
        for (int c = 1; c < 4; c++)
            if (high[c] - low[c] > high[widest] - low[widest]) widest = c;
        const std::uint64_t score = last - first > 1 ? count * static_cast<std::uint64_t>(high[widest] - low[widest]) : 0;
        return Box{first, last, widest, score};
    };
    std::vector<Box> boxes{measure(0, order.size())};
    while (boxes.size() < 256) {
        std::size_t best = 0;
        for (std::size_t i = 1; i < boxes.size(); i++)
            if (boxes[i].Score > boxes[best].Score) best = i;
        const Box box = boxes[best];
        if (!box.Score) break;
        std::sort(order.begin() + box.First, order.begin() + box.Last,
                  [&](std::uint16_t a, std::uint16_t b) { return value(a, box.Widest) < value(b, box.Widest); });
        std::uint64_t total = 0, half = 0;
        for (std::size_t i = box.First; i < box.Last; i++) total += buckets[order[i]].Count;
        std::size_t middle = box.First;
        while (middle < box.Last - 1 && (half += buckets[order[middle]].Count) * 2 < total) middle++;
        middle = std::max(middle, box.First + 1);
        boxes[best] = measure(box.First, middle);
        boxes.push_back(measure(middle, box.Last));
    }
    std::vector<std::uint8_t> entryOf(buckets.size(), 0);
    for (std::size_t i = 0; i < boxes.size(); i++) {
        std::uint64_t count = 0, sum[4] = {};
        for (std::size_t j = boxes[i].First; j < boxes[i].Last; j++) {
            count += buckets[order[j]].Count;
            for (int c = 0; c < 4; c++) sum[c] += buckets[order[j]].Sum[c];
            entryOf[order[j]] = static_cast<std::uint8_t>(i);
        }
        std::uint32_t colour = 0;
        for (int c = 0; c < 4; c++) colour |= static_cast<std::uint32_t>(sum[c] / count) << (c * 8);
        palette[i] = colour;
    }
    for (std::size_t i = 0; i < pixels.size(); i++) {
        const auto at = slot[key(pixels[i])];
        indices[i] = at ? entryOf[at - 1] : 0;
    }
}

// --- register packets ----------------------------------------------------------------------------------------------

enum Register : std::uint64_t {
    RegPrim = 0x00, RegRgbaq = 0x01, RegSt = 0x02, RegXyz = 0x05, RegTex0 = 0x06, RegClamp = 0x08, RegTex1 = 0x14,
    RegTexFlush = 0x3F, RegScissor = 0x40, RegAlpha = 0x42, RegTest = 0x47, RegZbuf = 0x4E,
};
constexpr std::size_t MaxPending = 2000;
std::uint64_t g_pending[MaxPending * 2];
std::size_t g_count = 0;

// gsKit's queue (one buffer being filled, one being drawn) and its persistent one, which stays all but empty here.
// Neither checks its own size.
constexpr std::size_t QueueSize = 256 * 1024, PersistentSize = 4 * 1024;
// Past this the queue is drawn. The margin has to hold the largest thing added between two checks (MaxPending
// registers, 32 KB; a texture's upload packets are under 1 KB) and what gsKit_queue_exec appends.
constexpr std::size_t QueueLimit = QueueSize - 64 * 1024;

// Read off the queue itself, so that what gsKit adds (texture uploads) counts as well.
void DrainIfFull() {
    const GSQUEUE* q = g_gs->CurQueue;
    if (static_cast<const char*>(q->pool_cur) - static_cast<const char*>(q->pool[q->dbuf]) >
        static_cast<std::ptrdiff_t>(QueueLimit))
        gsKit_queue_exec(g_gs);
}

void Send() {
    if (!g_count) return;
    auto* out = static_cast<u64*>(gsKit_heap_alloc(g_gs, static_cast<int>(g_count), static_cast<int>(g_count * 16), GIF_AD));
    *out++ = GIF_TAG_AD(g_count);
    *out++ = GIF_AD;
    std::memcpy(out, g_pending, g_count * 16);
    g_count = 0;
    DrainIfFull();
}

void Write(Register reg, std::uint64_t value) {
    if (g_count == MaxPending) Send();
    g_pending[g_count * 2] = value;
    g_pending[g_count * 2 + 1] = reg;
    g_count++;
}

struct Rgba {
    std::uint8_t R, G, B, A;
};
struct Vertex {
    float X, Y, Z, U, V;
    Rgba Color;
};

enum class ZTest { Off, TestWrite, Test, Only, OnlyAlways };

struct State {
    ZTest Z = ZTest::Off;
    bool Blend = false, Textured = false, Sprite = false;
};

void Apply(const State& state) {
    const bool depthOnly = state.Z == ZTest::Only || state.Z == ZTest::OnlyAlways;
    // Alpha test GREATER 0; for depth only, NEVER with "write Z anyway".
    const unsigned atst = depthOnly ? 0 : state.Textured ? 6 : 1;
    const unsigned afail = depthOnly ? 2 : 0;
    const unsigned ztst = state.Z == ZTest::Off || state.Z == ZTest::OnlyAlways ? 1 : 2;
    Write(RegTest, GS_SETREG_TEST(1, atst, 0, afail, 0, 0, 1, ztst));
    const bool write = state.Z == ZTest::TestWrite || depthOnly;
    Write(RegZbuf, GS_SETREG_ZBUF(g_gs->ZBuffer / 8192, g_gs->PSMZ, write ? 0 : 1));
    Write(RegAlpha, GS_SETREG_ALPHA(0, 1, 0, 1, 0));
    Write(RegPrim, (state.Sprite ? 6u : 3u) | (1u << 3) | (state.Textured ? 1u << 4 : 0u) | (state.Blend ? 1u << 6 : 0u));
}

// std::lround without the call (newlib's works on the bits in integers).
std::int32_t Round(float x) { return static_cast<std::int32_t>(x + std::copysign(0.5f, x)); }

void Point(const Vertex& v, bool textured, float su, float sv) {
    std::uint32_t r = v.Color.R, g = v.Color.G, b = v.Color.B;
    if (textured) {  // 0x80 keeps a texel as it is
        r = (r * 128 + 127) / 255;
        g = (g * 128 + 127) / 255;
        b = (b * 128 + 127) / 255;
    }
    const std::uint32_t a = (v.Color.A * 128u + 127) / 255;
    Write(RegRgbaq, r | (g << 8) | (b << 16) | (static_cast<std::uint64_t>(a) << 24) | (std::uint64_t{0x3F800000} << 32));
    if (textured) Write(RegSt, std::bit_cast<std::uint32_t>(v.U * su) |
                                   (static_cast<std::uint64_t>(std::bit_cast<std::uint32_t>(v.V * sv)) << 32));
    // A pixel is sampled at its whole coordinate, so the canvas moves by half of one.
    const auto x = static_cast<std::uint32_t>(Round((v.X - 0.5f) * 16.0f) + g_gs->OffsetX) & 0xFFFF;
    const auto y = static_cast<std::uint32_t>(Round((v.Y - 0.5f) * 16.0f) + g_gs->OffsetY) & 0xFFFF;
    const auto z = static_cast<std::uint32_t>(std::clamp(1.0f - v.Z, 0.0f, 1.0f) * 65535.0f);
    Write(RegXyz, x | (static_cast<std::uint64_t>(y) << 16) | (static_cast<std::uint64_t>(z) << 32));
}

// Puts the texture in VRAM and selects it; sets the factors from picture coordinates to the GS's.
void Select(Texture& t, bool linear, bool repeat, float& su, float& sv) {
    if (repeat && (!std::has_single_bit(static_cast<unsigned>(t.Width)) || !std::has_single_bit(static_cast<unsigned>(t.Height)))) {
        // The GS only repeats powers of two: resample the picture to the next ones.
        const int width = static_cast<int>(std::bit_ceil(static_cast<unsigned>(t.Width)));
        const int height = static_cast<int>(std::bit_ceil(static_cast<unsigned>(t.Height)));
        std::vector<std::uint8_t> indices(static_cast<std::size_t>(width) * height);
        for (int y = 0; y < height; y++)
            for (int x = 0; x < width; x++)
                indices[static_cast<std::size_t>(y) * width + x] =
                    static_cast<std::uint8_t>(IndexAt(t, x * t.Width / width, y * t.Height / height));
        Send();
        gsKit_queue_exec(g_gs);
        dmaKit_wait_fast();
        gsKit_TexManager_free(g_gs, &t.Gs);
        g_textureBytes -= Bytes(t);
        Store(t, indices, width, height, t.Narrow ? 16 : 256);
        g_textureBytes += Bytes(t);
    }
    Send();  // the upload goes into the queue after what is waiting here
    t.Gs.Filter = linear ? GS_FILTER_LINEAR : GS_FILTER_NEAREST;
    gsKit_TexManager_bind(g_gs, &t.Gs);
    DrainIfFull();
    const unsigned tw = std::bit_width(static_cast<unsigned>(t.Width - 1)),
                   th = std::bit_width(static_cast<unsigned>(t.Height - 1));
    su = static_cast<float>(t.Width) / static_cast<float>(1u << tw);
    sv = static_cast<float>(t.Height) / static_cast<float>(1u << th);
    Write(RegTexFlush, 0);
    Write(RegTex0, GS_SETREG_TEX0(t.Gs.Vram / 256, t.Gs.TBW, t.Gs.PSM, tw, th, 1, 0, t.Gs.VramClut / 256, 0, 0, 0, 1));
    const std::uint64_t filter = linear ? 1 : 0;
    Write(RegTex1, (filter << 5) | (filter << 6));
    Write(RegClamp, repeat ? 0
                           : std::uint64_t{2} | (std::uint64_t{2} << 2) | (static_cast<std::uint64_t>(t.Width - 1) << 14) |
                                 (static_cast<std::uint64_t>(t.Height - 1) << 34));
}

// Triangles far off the screen would wrap round the GS's coordinates, so those are cut to near its edges.
void Triangle(const Vertex (&corners)[3], bool textured, float su, float sv) {
    constexpr float Guard = 700.0f;
    const float right = static_cast<float>(g_gs->Width) + Guard, bottom = static_cast<float>(g_gs->Height) + Guard;
    bool inside = true;
    for (const auto& v : corners) inside = inside && v.X > -Guard && v.X < right && v.Y > -Guard && v.Y < bottom;
    if (inside) {
        for (const auto& v : corners) Point(v, textured, su, sv);
        return;
    }
    Vertex in[8], out[8];
    int count = 3;
    std::copy(std::begin(corners), std::end(corners), in);
    for (int edge = 0; edge < 4 && count; edge++) {
        const auto distance = [&](const Vertex& v) {
            return edge == 0 ? v.X + 64.0f : edge == 1 ? static_cast<float>(g_gs->Width) + 64.0f - v.X
                   : edge == 2 ? v.Y + 64.0f : static_cast<float>(g_gs->Height) + 64.0f - v.Y;
        };
        int kept = 0;
        for (int i = 0; i < count; i++) {
            const Vertex &a = in[i], &b = in[(i + 1) % count];
            const float da = distance(a), db = distance(b);
            if (da >= 0) out[kept++] = a;
            if ((da >= 0) != (db >= 0)) {
                const float t = da / (da - db);
                const auto mix = [t](float p, float q) { return p + (q - p) * t; };
                const auto byte = [&](int p, int q) {
                    return static_cast<std::uint8_t>(mix(static_cast<float>(p), static_cast<float>(q)));
                };
                out[kept++] = {mix(a.X, b.X), mix(a.Y, b.Y), mix(a.Z, b.Z), mix(a.U, b.U), mix(a.V, b.V),
                               {byte(a.Color.R, b.Color.R), byte(a.Color.G, b.Color.G), byte(a.Color.B, b.Color.B),
                                byte(a.Color.A, b.Color.A)}};
            }
        }
        count = kept;
        std::copy(out, out + count, in);
    }
    for (int i = 1; i + 1 < count; i++) {
        Point(in[0], textured, su, sv);
        Point(in[i], textured, su, sv);
        Point(in[i + 1], textured, su, sv);
    }
}

// An upright rectangle as one GS sprite, cut to the screen.
void Rectangle(float x, float y, float w, float h, float u0, float v0, float uw, float vh, bool flip, float z, Rgba color,
               bool textured, float su, float sv) {
    if (w <= 0 || h <= 0) return;
    float left = x, top = y, right = x + w, bottom = y + h;
    const float screenW = static_cast<float>(g_gs->Width), screenH = static_cast<float>(g_gs->Height);
    if (right <= 0 || bottom <= 0 || left >= screenW || top >= screenH) return;
    float ul = flip ? u0 + uw : u0, ur = flip ? u0 : u0 + uw, vt = v0, vb = v0 + vh;
    const float du = (ur - ul) / w, dv = vh / h;
    if (left < 0) { ul -= left * du; left = 0; }
    if (top < 0) { vt -= top * dv; top = 0; }
    if (right > screenW) { ur -= (right - screenW) * du; right = screenW; }
    if (bottom > screenH) { vb -= (bottom - screenH) * dv; bottom = screenH; }
    Point({left, top, z, ul, vt, color}, textured, su, sv);
    Point({right, bottom, z, ur, vb, color}, textured, su, sv);
}

// --- the passes ------------------------------------------------------------------------------------------------------

struct PipelineState {
    GPUContext::Program Program;
    GPUContext::DepthMode Depth;
};
struct SamplerState {
    bool Linear, Repeat;
};
std::map<std::pair<int, int>, PipelineState*> g_pipelines;
SamplerState g_samplers[4] = {{false, false}, {false, true}, {true, false}, {true, true}};

struct PassState {
    const PipelineState* Pipeline = nullptr;
    const GPUTexture* Texture = nullptr;
    const GPUTexture* Texture2 = nullptr;  // the depth map of a depth sprite
    const SamplerState* Sampler = nullptr;
    const GPUBuffer* Storage = nullptr;
    Quad Uniform;
};
PassState g_pass;

struct Deferred {
    std::vector<Vertex> Vertices;  // empty when VU1 draws them from the client's buffer
    std::uint32_t Texture;
    const SamplerState* Sampler;
    ps2::vu1::Draw Vu;  // Count 0: not for VU1
    float Box[4] = {1e9f, 1e9f, -1e9f, -1e9f};  // on the screen: left, top, right, bottom
    void Cover(float x, float y) {
        Box[0] = std::min(Box[0], x);
        Box[1] = std::min(Box[1], y);
        Box[2] = std::max(Box[2], x);
        Box[3] = std::max(Box[3], y);
    }
};
std::vector<Deferred> g_deferred;
struct DepthSprite {
    Quad At;
    std::uint32_t Color;
    const GPUTexture* Depth;
};
std::vector<DepthSprite> g_depthSprites;
std::vector<Vertex> g_vertices;

const GPUTexture* AsTexture(SDL_GPUTexture* handle) { return reinterpret_cast<const GPUTexture*>(handle); }

float SrgbOfLinear(float c) {
    c = std::clamp(c, 0.0f, 1.0f);
    return c <= 0.0031308f ? c * 12.92f : 1.055f * std::pow(c, 1.0f / 2.4f) - 0.055f;
}
std::uint8_t Byte(float c) { return static_cast<std::uint8_t>(std::clamp(c, 0.0f, 1.0f) * 255.0f + 0.5f); }

// A tint is a linear multiplier on linear colour; on sRGB colour the same brightness is about its 1/2.2 power.
float Gamma(float t) { return t >= 1.0f ? 1.0f : t <= 0.0f ? 0.0f : CachedPow(t, 1.0f / 2.2f); }

void SetScissorRegister(int x, int y, int w, int h) {
    const int x1 = std::clamp(x + w - 1, 0, g_gs->Width - 1), y1 = std::clamp(y + h - 1, 0, g_gs->Height - 1);
    Write(RegScissor, GS_SETREG_SCISSOR(std::clamp(x, 0, x1), x1, std::clamp(y, 0, y1), y1));
}

// GS sprites of two XYZ2 each, packed one to a quadword (REGLIST).
std::uint64_t g_runs[1024 * 2];
std::size_t g_runCount = 0;

void SendRuns() {
    if (!g_runCount) return;
    Send();
    auto* out = static_cast<u64*>(
        gsKit_heap_alloc(g_gs, static_cast<int>(g_runCount), static_cast<int>(g_runCount * 16), GIF_AD));
    *out++ = GIF_TAG(g_runCount, 1, 0, 0, 1, 2);
    *out++ = RegXyz | (RegXyz << 4);
    std::memcpy(out, g_runs, g_runCount * 16);
    g_runCount = 0;
    DrainIfFull();
}

// The pixels [x0, x1) of row y at one Z.
void Run(int x0, int x1, int y, std::uint16_t z) {
    if (g_runCount == 1024) SendRuns();
    const auto corner = [z](int x, int row) {
        return std::uint64_t{static_cast<std::uint32_t>(x * 16 - 8 + g_gs->OffsetX) & 0xFFFF} |
               (std::uint64_t{static_cast<std::uint32_t>(row * 16 - 8 + g_gs->OffsetY) & 0xFFFF} << 16) |
               (static_cast<std::uint64_t>(z) << 32);
    };
    g_runs[g_runCount * 2] = corner(x0, y);
    g_runs[g_runCount * 2 + 1] = corner(x1, y + 1);
    g_runCount++;
}

struct Area {
    int x0, y0, x1, y1;
};

// The screen rectangles the waiting avatars cover: one for each draw, those that overlap joined, so no two share a
// pixel. One rectangle round them all would take in everything between two Sims who stand apart.
void AvatarAreas(std::vector<Area>& areas) {
    areas.clear();
    for (const auto& item : g_deferred) {
        const auto [minX, minY, maxX, maxY] = item.Box;
        Area a{std::max(static_cast<int>(std::floor(minX)), 0), std::max(static_cast<int>(std::floor(minY)), 0),
               std::min(static_cast<int>(std::ceil(maxX)), g_gs->Width),
               std::min(static_cast<int>(std::ceil(maxY)), g_gs->Height)};
        if (a.x1 <= a.x0 || a.y1 <= a.y0) continue;
        for (std::size_t i = 0; i < areas.size();) {
            const Area& b = areas[i];
            if (a.x0 >= b.x1 || b.x0 >= a.x1 || a.y0 >= b.y1 || b.y0 >= a.y1) {
                i++;
                continue;
            }
            a = {std::min(a.x0, b.x0), std::min(a.y0, b.y0), std::max(a.x1, b.x1), std::max(a.y1, b.y1)};
            areas.erase(areas.begin() + static_cast<std::ptrdiff_t>(i));
            i = 0;  // grown, it may reach one already passed
        }
        areas.push_back(a);
    }
}

// The depth sprites' depth where the waiting avatars are.
void WriteSpriteDepths() {
    static std::vector<Area> areas;
    AvatarAreas(areas);
    bool applied = false;
    std::vector<int> columns, depthColumns;
    for (const auto& sprite : g_depthSprites) {
        const Quad& q = sprite.At;
        const Texture* color = Find(sprite.Color);
        const auto& mask = sprite.Depth->Mask;
        const int dw = sprite.Depth->Width, dh = sprite.Depth->Height;
        if (!color || mask.empty() || q.Rect.Z <= 0 || q.Rect.W <= 0) continue;
        const Area whole{static_cast<int>(std::floor(q.Rect.X)), static_cast<int>(std::floor(q.Rect.Y)),
                         static_cast<int>(std::ceil(q.Rect.X + q.Rect.Z)), static_cast<int>(std::ceil(q.Rect.Y + q.Rect.W))};
        const bool flip = q.CanvasPadding.Z > 0.0f;
        bool opaque[256];
        std::uint16_t z[128];  // by level: the depth map's value halved
        bool met = false;
        for (const Area& box : areas) {
            const int x0 = std::max(whole.x0, box.x0), y0 = std::max(whole.y0, box.y0);
            const int x1 = std::min(whole.x1, box.x1), y1 = std::min(whole.y1, box.y1);
            if (x1 <= x0 || y1 <= y0) continue;
            if (!met) {
                met = true;
                for (int i = 0; i < (color->Narrow ? 16 : 256); i++)
                    opaque[i] = (color->Clut[color->Narrow ? i : Swizzled(i)] >> 24) >= 126;
                const float near = q.DepthInterval.X, step = (q.DepthInterval.Y - near) / 254.0f;
                for (int l = 0; l < 128; l++)
                    z[l] = static_cast<std::uint16_t>(
                        std::clamp(1.0f - (near + step * static_cast<float>(l * 2)), 0.0f, 1.0f) * 65535.0f);
                if (!applied) {
                    Apply({ZTest::Only, false, false, true});
                    applied = true;
                }
            }
            columns.clear();
            depthColumns.clear();
            for (int x = x0; x < x1; x++) {
                float u = (static_cast<float>(x) + 0.5f - q.Rect.X) / q.Rect.Z;
                if (flip) u = 1.0f - u;
                columns.push_back(std::clamp(static_cast<int>(u * static_cast<float>(color->Width)), 0, color->Width - 1));
                depthColumns.push_back(std::clamp(static_cast<int>(u * static_cast<float>(dw)), 0, dw - 1));
            }
            for (int y = y0; y < y1; y++) {
                const float v = (static_cast<float>(y) + 0.5f - q.Rect.Y) / q.Rect.W;
                const int cy = std::clamp(static_cast<int>(v * static_cast<float>(color->Height)), 0, color->Height - 1);
                const int dy = std::clamp(static_cast<int>(v * static_cast<float>(dh)), 0, dh - 1);
                const auto* depths = &mask[static_cast<std::size_t>(dy) * dw];
                int start = x0, level = -1;  // of the run at hand; -1: clear
                for (int x = x0; x < x1; x++) {
                    const int here =
                        opaque[IndexAt(*color, columns[x - x0], cy)] ? depths[depthColumns[x - x0]] >> 1 : -1;
                    if (here == level) continue;
                    if (level >= 0) Run(start, x, y, z[level]);
                    start = x;
                    level = here;
                }
                if (level >= 0) Run(start, x1, y, z[level]);
            }
        }
    }
    SendRuns();
}

// All three corners past the same edge of the screen.
bool OffScreen(const float (&x)[3], const float (&y)[3]) {
    const float screenW = static_cast<float>(g_gs->Width), screenH = static_cast<float>(g_gs->Height);
    return (x[0] < 0 && x[1] < 0 && x[2] < 0) || (x[0] > screenW && x[1] > screenW && x[2] > screenW) ||
           (y[0] < 0 && y[1] < 0 && y[2] < 0) || (y[0] > screenH && y[1] > screenH && y[2] > screenH);
}

void Triangles(const std::vector<Vertex>& vertices, bool textured, float su, float sv) {
    for (std::size_t i = 0; i + 2 < vertices.size(); i += 3) {
        const Vertex corners[3] = {vertices[i], vertices[i + 1], vertices[i + 2]};
        if (OffScreen({corners[0].X, corners[1].X, corners[2].X}, {corners[0].Y, corners[1].Y, corners[2].Y})) continue;
        Triangle(corners, textured, su, sv);
        g_stats.Triangles++;
    }
}

void FlushDeferred() {
    if (g_deferred.empty()) return;
    WriteSpriteDepths();
    for (auto& item : g_deferred) {
        Texture* texture = Find(item.Texture);
        if (!texture) continue;
        float su = 1, sv = 1;
        Select(*texture, item.Sampler ? item.Sampler->Linear : true, item.Sampler && item.Sampler->Repeat, su, sv);
        Apply({ZTest::TestWrite, true, true, false});
        if (item.Vu.Count) {
            // VU1 reaches the GS by its own path: the state and the depths queued here have to be there first.
            Send();
            gsKit_queue_exec(g_gs);
            dmaKit_wait_fast();
            item.Vu.TextureScale[0] = su;
            item.Vu.TextureScale[1] = sv;
            ps2::vu1::Submit(item.Vu);
            g_stats.Triangles += item.Vu.Count / 3;
        } else {
            Triangles(item.Vertices, true, su, sv);
        }
        g_stats.DrawCalls++;
    }
    g_deferred.clear();
}

}  // namespace

bool Active() { return g_active; }
void SetActive(bool active) { g_active = active; }
void SetDepthBits(int) {}
Stats& GetStats() { return g_stats; }

SDL_GPUGraphicsPipeline* PipelineHandle(Program program, DepthMode depth) {
    auto& slot = g_pipelines[{static_cast<int>(program), static_cast<int>(depth)}];
    if (!slot) slot = new PipelineState{program, depth};
    return reinterpret_cast<SDL_GPUGraphicsPipeline*>(slot);
}

SDL_GPUSampler* SamplerHandle(bool linear, bool repeat) {
    return reinterpret_cast<SDL_GPUSampler*>(&g_samplers[(linear ? 2 : 0) + (repeat ? 1 : 0)]);
}

// Puts an indexed picture where the GS reads it from, under a new name.
static std::uint32_t Keep(const std::vector<std::uint8_t>& indices, int w, int h, const std::uint32_t* palette, int colours) {
    auto texture = std::make_unique<Texture>();
    Store(*texture, indices, w, h, colours);
    texture->Clut = static_cast<std::uint32_t*>(memalign(128, texture->Narrow ? 64 : 1024));
    if (!texture->Clut) throw Base::InvalidOperationException("out of memory for a palette");
    if (texture->Narrow) {
        std::memcpy(texture->Clut, palette, 64);
    } else {
        for (int i = 0; i < 256; i++) texture->Clut[Swizzled(i)] = palette[i];
    }
    SyncDCache(texture->Clut, texture->Clut + (texture->Narrow ? 16 : 256));
    texture->Gs.Clut = reinterpret_cast<u32*>(texture->Clut);
    texture->Gs.ClutPSM = GS_PSM_CT32;
    texture->Gs.ClutStorageMode = GS_CLUT_STORAGE_CSM1;

    g_textureBytes += Bytes(*texture);
    g_stats.Textures++;
    g_stats.TextureBytes = g_textureBytes;
    g_stats.PeakTextureBytes = std::max(g_stats.PeakTextureBytes, g_textureBytes);
    if (!g_freeNames.empty()) {
        const auto name = g_freeNames.back();
        g_freeNames.pop_back();
        g_textures[name - 1] = std::move(texture);
        return name;
    }
    g_textures.push_back(std::move(texture));
    return static_cast<std::uint32_t>(g_textures.size());
}

std::uint32_t CreateTexture(int width, int height, const std::uint8_t* rgba) {
    if (width <= 0 || height <= 0) return 0;
    // The GS takes 1024 a side at most.
    int stride = 1;
    while (width / stride > 1024 || height / stride > 1024) stride *= 2;
    const int w = std::max(1, width / stride), h = std::max(1, height / stride);
    const std::size_t count = static_cast<std::size_t>(w) * h;
    const auto entry = [&](std::size_t i) {
        return Entry(rgba + (i / w * stride * width + i % w * stride) * 4);
    };

    std::vector<std::uint8_t> indices(count);
    std::uint32_t palette[256] = {};
    int colours = 0;
    {
        std::uint16_t table[1024] = {};  // index + 1
        std::uint32_t last = ~entry(0);
        std::uint8_t lastIndex = 0;
        for (std::size_t i = 0; i < count; i++) {
            const auto value = entry(i);
            if (value != last) {
                std::uint32_t slot = (value * 2654435761u) >> 22;
                while (table[slot] && palette[table[slot] - 1] != value) slot = (slot + 1) & 1023;
                if (!table[slot]) {
                    if (colours == 256) {
                        colours = 257;
                        break;
                    }
                    palette[colours++] = value;
                    table[slot] = static_cast<std::uint16_t>(colours);
                }
                last = value;
                lastIndex = static_cast<std::uint8_t>(table[slot] - 1);
            }
            indices[i] = lastIndex;
        }
    }
    if (colours > 256) {
        // Only now is the whole picture wanted as palette entries.
        std::vector<std::uint32_t> pixels(count);
        for (std::size_t i = 0; i < count; i++) pixels[i] = entry(i);
        Quantize(pixels, indices, palette);
        colours = 256;
    }

    return Keep(indices, w, h, palette, colours);
}

std::uint32_t CreateIndexedTexture(int width, int height, const std::uint8_t* indices, const std::uint8_t* rgb,
                                   int colours) {
    if (width <= 0 || height <= 0 || width > 1024 || height > 1024) return 0;
    // Renumbered to the colours used, in the order they are first met, as CreateTexture would number them.
    std::vector<std::uint8_t> mapped(static_cast<std::size_t>(width) * height);
    std::uint32_t palette[256] = {};
    std::int16_t number[256];
    std::fill(std::begin(number), std::end(number), std::int16_t{-1});
    int used = 0;
    for (std::size_t i = 0; i < mapped.size(); i++) {
        const int index = std::min<int>(indices[i], colours - 1);
        if (number[index] < 0) {
            const std::uint8_t pixel[4] = {rgb[index * 3], rgb[index * 3 + 1], rgb[index * 3 + 2], 255};
            const auto value = Entry(pixel);
            int found = 0;
            while (found < used && palette[found] != value) found++;
            if (found == used) palette[used++] = value;
            number[index] = static_cast<std::int16_t>(found);
        }
        mapped[i] = static_cast<std::uint8_t>(number[index]);
    }
    return Keep(mapped, width, height, palette, used);
}

// Textures go away between frames or before the first draw of one, so no queued packet still points at them.
void DeleteTexture(std::uint32_t name) {
    Texture* texture = Find(name);
    if (!texture) return;
    dmaKit_wait_fast();
    gsKit_TexManager_free(g_gs, &texture->Gs);
    g_textureBytes -= Bytes(*texture);
    g_stats.Textures--;
    g_stats.TextureBytes = g_textureBytes;
    g_textures[name - 1].reset();
    g_freeNames.push_back(name);
}

Base::Bytes ReadFramebuffer(int width, int height) { return Base::Bytes(static_cast<std::size_t>(width) * height * 4); }

SDL_GPURenderPass* BeginPass(const SDL_GPUColorTargetInfo* colors, Uint32 colorCount,
                             const SDL_GPUDepthStencilTargetInfo* depth) {
    g_pass = PassState{};
    SetScissorRegister(0, 0, g_gs->Width, g_gs->Height);
    const float w = static_cast<float>(g_gs->Width), h = static_cast<float>(g_gs->Height);
    if (colorCount && colors[0].load_op == SDL_GPU_LOADOP_CLEAR) {
        const auto& c = colors[0].clear_color;
        Apply({ZTest::Off, false, false, true});
        Rectangle(0, 0, w, h, 0, 0, 0, 0, false, 1.0f,
                  {Byte(SrgbOfLinear(c.r)), Byte(SrgbOfLinear(c.g)), Byte(SrgbOfLinear(c.b)), 255}, false, 0, 0);
    }
    if (depth && depth->load_op == SDL_GPU_LOADOP_CLEAR) {
        Apply({ZTest::OnlyAlways, false, false, true});
        Rectangle(0, 0, w, h, 0, 0, 0, 0, false, 1.0f, {}, false, 0, 0);
        g_depthSprites.clear();
    }
    return reinterpret_cast<SDL_GPURenderPass*>(&g_pass);
}

void EndPass(SDL_GPURenderPass*) {
    FlushDeferred();
    SetScissorRegister(0, 0, g_gs->Width, g_gs->Height);
}

void SetScissor(SDL_GPURenderPass*, const SDL_Rect* rect) { SetScissorRegister(rect->x, rect->y, rect->w, rect->h); }

void BindPipeline(SDL_GPURenderPass*, SDL_GPUGraphicsPipeline* pipeline) {
    const auto* next = reinterpret_cast<const PipelineState*>(pipeline);
    // Avatars wait until the sprites and walls are drawn; they go before anything that covers the whole lot.
    const bool overlay = next->Program == Program::Placement || next->Program == Program::Ghost ||
                         next->Program == Program::SpriteBatch || next->Program == Program::SpriteDepthBatch ||
                         next->Program == Program::Censor ||
                         (next->Program == Program::Avatar && next->Depth != DepthMode::Mesh) ||
                         next->Depth == DepthMode::DepthReset;
    if (overlay) FlushDeferred();
    g_pass.Pipeline = next;
    g_pass.Texture = nullptr;
    g_pass.Texture2 = nullptr;
}

void BindSamplers(SDL_GPURenderPass*, const SDL_GPUTextureSamplerBinding* bindings, Uint32 count) {
    if (!count) return;
    g_pass.Texture = AsTexture(bindings[0].texture);
    g_pass.Texture2 = count > 1 ? AsTexture(bindings[1].texture) : nullptr;
    g_pass.Sampler = reinterpret_cast<const SamplerState*>(bindings[0].sampler);
}

void BindStorage(SDL_GPURenderPass*, SDL_GPUBuffer* const* buffers, Uint32 count) {
    if (count) g_pass.Storage = reinterpret_cast<const GPUBuffer*>(buffers[0]);
}

void PushUniform(const void* data, Uint32 size) { std::memcpy(&g_pass.Uniform, data, std::min<Uint32>(size, sizeof(Quad))); }

void Draw(SDL_GPURenderPass*, Uint32 vertexCount) {
    const PipelineState* pipeline = g_pass.Pipeline;
    if (!pipeline || vertexCount == 0) return;
    const Quad& q = g_pass.Uniform;
    if (q.CanvasPadding.X <= 0 || q.CanvasPadding.Y <= 0) return;
    const Program program = pipeline->Program;
    const bool blended = GPUContext::ProgramLayout(program).Blended;
    const bool linear = g_pass.Sampler ? g_pass.Sampler->Linear : true;
    const bool repeat = g_pass.Sampler && g_pass.Sampler->Repeat;
    Texture* texture = g_pass.Texture ? Find(g_pass.Texture->GLName) : nullptr;
    float su = 1, sv = 1;

    switch (program) {
        case Program::Sprite:
        case Program::Ghost:
        case Program::SpriteDepth:
        case Program::SurfaceInfoSprite: {
            if (pipeline->Depth == DepthMode::MeshEdge || !texture) return;
            // The soft edge pass (its interval's cutoff is negative) draws the same sprites again: their depth is
            // listed already.
            if (program == Program::SpriteDepth && g_pass.Texture2 && q.DepthInterval.Z >= 0)
                g_depthSprites.push_back({q, g_pass.Texture->GLName, g_pass.Texture2});
            const Rgba color = program == Program::Ghost
                                   ? Rgba{255, 255, 255, Byte(q.CanvasPadding.W)}
                                   : Rgba{Byte(Gamma(q.Tint.X)), Byte(Gamma(q.Tint.Y)), Byte(Gamma(q.Tint.Z)), Byte(q.Tint.W)};
            Select(*texture, linear, repeat, su, sv);
            Apply({ZTest::Off, blended, true, true});
            Rectangle(q.Rect.X, q.Rect.Y, q.Rect.Z, q.Rect.W, q.UvRect.X, q.UvRect.Y, q.UvRect.Z, q.UvRect.W,
                      q.CanvasPadding.Z > 0.0f, 0.0f, color, true, su, sv);
            break;
        }
        case Program::SpriteBatch:
        case Program::SpriteDepthBatch: {
            if (!g_pass.Storage || !texture) return;
            struct Instance {
                float Rect[4], Uv[4], Tint[4], Params[4];
            };
            const auto* instances = reinterpret_cast<const Instance*>(g_pass.Storage->Cpu.data());
            const auto first = std::bit_cast<std::uint32_t>(q.DepthInterval.X);
            const auto available = g_pass.Storage->Cpu.size() / sizeof(Instance);
            Select(*texture, linear, repeat, su, sv);
            Apply({ZTest::Off, blended, true, true});
            for (Uint32 i = 0; i < vertexCount / 6; i++) {
                if (first + i >= available) break;
                const Instance& in = instances[first + i];
                if (in.Params[1] < -0.5f) continue;
                Rectangle(in.Rect[0], in.Rect[1], in.Rect[2], in.Rect[3], in.Uv[0], in.Uv[1], in.Uv[2], in.Uv[3],
                          in.Params[0] > 0.0f, 0.0f,
                          {Byte(in.Tint[0]), Byte(in.Tint[1]), Byte(in.Tint[2]), Byte(in.Tint[3])}, true, su, sv);
            }
            break;
        }
        case Program::Terrain:
        case Program::Placement: {
            if (!g_pass.Storage) return;
            using Terrain = SimsSDL::PackedTerrainVertex;
            const auto* vertices = reinterpret_cast<const Terrain*>(g_pass.Storage->Cpu.data());
            const auto& indices = g_pass.Storage->Indices;
            const auto available = indices.empty() ? g_pass.Storage->Cpu.size() / sizeof(Terrain) : indices.size();
            const auto vertex = [&](std::size_t i) -> const Terrain& { return vertices[indices.empty() ? i : indices[i]]; };
            const bool terrain = program == Program::Terrain;
            const float tint[3] = {Gamma(q.Tint.X), Gamma(q.Tint.Y), Gamma(q.Tint.Z)};
            Apply({ZTest::Off, blended, false, false});
            const std::size_t count = std::min<std::size_t>(vertexCount, available);
            // Most of the ground, what is around the lot above all, is nowhere near the screen: a box round each run of
            // eight tiles (in buffer coordinates, so panning keeps them) passes over the lot of them at once.
            constexpr std::size_t Block = 48;
            auto& bounds = g_pass.Storage->Bounds;
            if (bounds.empty()) {
                bounds.reserve((available + Block - 1) / Block * 4);
                for (std::size_t at = 0; at < available; at += Block) {
                    float low[2] = {vertex(at).Position[0], vertex(at).Position[1]}, high[2] = {low[0], low[1]};
                    for (std::size_t i = at + 1; i < std::min(at + Block, available); i++)
                        for (int axis = 0; axis < 2; axis++) {
                            low[axis] = std::min(low[axis], vertex(i).Position[axis]);
                            high[axis] = std::max(high[axis], vertex(i).Position[axis]);
                        }
                    bounds.insert(bounds.end(), {low[0], low[1], high[0], high[1]});
                }
            }
            for (std::size_t i = 0; i + 2 < count; i += 3) {
                if (i % Block == 0) {
                    const float* box = &bounds[i / Block * 4];
                    const float ax = q.Rect.X + box[0] * q.Rect.Z, bx = q.Rect.X + box[2] * q.Rect.Z;
                    const float ay = q.Rect.Y + box[1] * q.Rect.W, by = q.Rect.Y + box[3] * q.Rect.W;
                    if (OffScreen({ax, bx, ax}, {ay, by, ay})) {
                        i += Block - 3;
                        continue;
                    }
                }
                // Most of the lot is off the screen: position the corners before converting any colour.
                float x[3], y[3];
                for (int k = 0; k < 3; k++) {
                    x[k] = q.Rect.X + vertex(i + k).Position[0] * q.Rect.Z;
                    y[k] = q.Rect.Y + vertex(i + k).Position[1] * q.Rect.W;
                }
                if (OffScreen(x, y)) continue;
                Vertex corners[3];
                for (int k = 0; k < 3; k++) {
                    const Terrain& v = vertex(i + k);
                    constexpr float Unit = 1.0f / 255.0f;
                    const Rgba c = terrain ? Rgba{Byte(v.Color[0] * Unit * tint[0]), Byte(v.Color[1] * Unit * tint[1]),
                                                  Byte(v.Color[2] * Unit * tint[2]), Byte(v.Color[3] * Unit * q.Tint.W)}
                                           : Rgba{v.Color[0], v.Color[1], v.Color[2], v.Color[3]};
                    corners[k] = {x[k], y[k], 0, 0, 0, c};
                }
                Triangle(corners, false, 0, 0);
                g_stats.Triangles++;
            }
            break;
        }
        case Program::Avatar:
        case Program::Surface: {
            if (!g_pass.Storage || pipeline->Depth == DepthMode::MeshDepthPrepass ||
                pipeline->Depth == DepthMode::MeshDepthBack)
                return;
            using Avatar = SimsSDL::PackedAvatarVertex;
            const auto* vertices = reinterpret_cast<const Avatar*>(g_pass.Storage->Cpu.data());
            const auto available = g_pass.Storage->Cpu.size() / sizeof(Avatar);
            const auto base = std::bit_cast<std::uint32_t>(q.DepthInterval.X);
            const float yaw = q.DepthInterval.Y;
            const Rgba color{Byte(Gamma(q.Tint.X)), Byte(Gamma(q.Tint.Y)), Byte(Gamma(q.Tint.Z)), Byte(q.Tint.W)};
            // Sims standing as posed go to VU1, which reads the buffer itself (by DMA, so it has to be on a quadword).
            if (program == Program::Avatar && pipeline->Depth == DepthMode::Mesh && yaw == 0.0f && texture &&
                base < available) {
                const Avatar* first = vertices + base;
                const int count = static_cast<int>(std::min<std::size_t>(vertexCount, available - base) / 3 * 3);
                if (count && reinterpret_cast<std::uintptr_t>(first) % 16 == 0) {
                    Deferred item{{}, g_pass.Texture->GLName, g_pass.Sampler, {}};
                    for (int i = 0; i < count; i++)
                        item.Cover(q.Rect.X + first[i].Position[0] * q.Rect.Z, q.Rect.Y + first[i].Position[1] * q.Rect.W);
                    auto& vu = item.Vu;
                    vu.Vertices = first;
                    vu.Count = count;
                    // As Point() does it: sixteenths, half a pixel back (and a half to round), depth reversed.
                    vu.Scale[0] = q.Rect.Z * 16.0f;
                    vu.Scale[1] = q.Rect.W * 16.0f;
                    vu.Scale[2] = -65535.0f;
                    vu.Offset[0] = (q.Rect.X - 0.5f) * 16.0f + static_cast<float>(g_gs->OffsetX) + 0.5f;
                    vu.Offset[1] = (q.Rect.Y - 0.5f) * 16.0f + static_cast<float>(g_gs->OffsetY) + 0.5f;
                    vu.Offset[2] = 65535.0f;
                    for (int c = 0; c < 3; c++)
                        vu.Colour[c] = (static_cast<std::uint32_t>((&color.R)[c]) * 128 + 127) / 255;
                    vu.Colour[3] = (color.A * 128u + 127) / 255;
                    const float half[2] = {static_cast<float>(g_gs->Width) / 2, static_cast<float>(g_gs->Height) / 2};
                    vu.Centre[0] = static_cast<float>(g_gs->OffsetX) + half[0] * 16.0f;
                    vu.Centre[1] = static_cast<float>(g_gs->OffsetY) + half[1] * 16.0f;
                    vu.HalfExtent[0] = (half[0] + 700.0f) * 16.0f;
                    vu.HalfExtent[1] = (half[1] + 700.0f) * 16.0f;
                    g_deferred.push_back(std::move(item));
                    break;
                }
            }
            const float cosine = std::cos(yaw), sine = std::sin(yaw);
            g_vertices.clear();
            for (Uint32 i = 0; i < vertexCount && base + i < available; i++) {
                const Avatar& v = vertices[base + i];
                float x = v.Position[0], y = v.Position[1], z = v.Position[2];
                if (yaw != 0.0f && v.Padding[1] > 0.0f) {
                    const float su0 = x - 0.5f, sv0 = v.Padding[0];
                    const float suRot = su0 * cosine - sv0 * sine, svRot = sv0 * cosine + su0 * sine;
                    const float dv = (svRot - sv0) / (32.0f * v.Padding[1]);
                    x = 0.5f + suRot;
                    y += 0.5f * (svRot - sv0);
                    z = std::clamp(z - dv * 0.003f, 0.001f, 0.999f);
                }
                g_vertices.push_back({q.Rect.X + x * q.Rect.Z, q.Rect.Y + y * q.Rect.W, z, v.Uv[0], v.Uv[1], color});
            }
            if (pipeline->Depth == DepthMode::DepthReset) {
                Apply({ZTest::OnlyAlways, false, false, false});
                Triangles(g_vertices, false, 0, 0);
                break;
            }
            if (!texture || g_vertices.empty()) return;
            if (program == Program::Avatar && pipeline->Depth == DepthMode::Mesh) {
                Deferred item{g_vertices, g_pass.Texture->GLName, g_pass.Sampler, {}};
                for (const auto& v : g_vertices) item.Cover(v.X, v.Y);
                g_deferred.push_back(std::move(item));
                return;
            }
            const ZTest z = pipeline->Depth == DepthMode::Mesh   ? ZTest::TestWrite
                            : pipeline->Depth == DepthMode::Flat ? ZTest::Off
                                                                 : ZTest::Test;
            Select(*texture, linear, repeat, su, sv);
            Apply({z, blended, true, false});
            Triangles(g_vertices, true, su, sv);
            break;
        }
        default: return;  // censor blocks, masks and depth-only passes have no equivalent here
    }
    g_stats.DrawCalls++;
}

void BeginFrame() {
    g_stats.DrawCalls = g_stats.Triangles = 0;
    g_depthSprites.clear();
}

void EndFrame() {
    FlushDeferred();
    Send();
    g_stats.Frames++;
}

void PrintReport(std::FILE* out, int, int) {
    std::fprintf(out,
                 "GS textures %llu, %.1f MB indexed in RAM; depth maps %llu, %.1f MB; vertex buffers %.1f MB; last frame "
                 "%llu draws, %llu triangles\n",
                 static_cast<unsigned long long>(g_stats.Textures), g_textureBytes / 1048576.0,
                 static_cast<unsigned long long>(g_stats.DepthMaps), g_stats.DepthMapBytes / 1048576.0,
                 g_stats.BufferBytes / 1048576.0, static_cast<unsigned long long>(g_stats.DrawCalls),
                 static_cast<unsigned long long>(g_stats.Triangles));
}

}  // namespace SimsSDL::GL1

namespace ps2 {

namespace {

int g_blank = -1;
int Blank(int) {
    iSignalSema(g_blank);
    ExitHandler();
    return 0;
}

}  // namespace

GSGLOBAL* InitScreen() {
    using namespace SimsSDL::GL1;
    dmaKit_init(D_CTRL_RELE_OFF, D_CTRL_MFD_OFF, D_CTRL_STS_UNSPEC, D_CTRL_STD_OFF, D_CTRL_RCYC_8, 1 << DMA_CHANNEL_GIF);
    dmaKit_chan_init(DMA_CHANNEL_GIF);
    dmaKit_chan_init(DMA_CHANNEL_VIF1);
    ps2::vu1::Init();
    g_gs = gsKit_init_global_custom(QueueSize, PersistentSize);
    g_gs->Mode = GS_MODE_NTSC;
    g_gs->Interlace = GS_INTERLACED;
    g_gs->Field = GS_FIELD;
    g_gs->Width = 640;
    g_gs->Height = 448;
    // 16 bit buffers leave about 2.3 of the 4 MB of VRAM for textures.
    g_gs->PSM = GS_PSM_CT16S;
    g_gs->PSMZ = GS_PSMZ_16S;
    g_gs->Dithering = GS_SETTING_ON;
    g_gs->DoubleBuffering = GS_SETTING_ON;
    g_gs->ZBuffering = GS_SETTING_ON;
    g_gs->PrimAlphaEnable = GS_SETTING_ON;
    gsKit_init_screen(g_gs);
    gsKit_TexManager_init(g_gs);
    gsKit_mode_switch(g_gs, GS_ONESHOT);
    ee_sema_t sema{};
    sema.max_count = 1;
    g_blank = CreateSema(&sema);
    gsKit_add_vsync_handler(Blank);
    return g_gs;
}

void DropDrawBuffers() {
    using namespace SimsSDL::GL1;
    // Nothing queued may still name a texture about to go.
    Send();
    gsKit_queue_exec(g_gs);
    dmaKit_wait_fast();
    std::vector<Deferred>().swap(g_deferred);
    std::vector<DepthSprite>().swap(g_depthSprites);
    std::vector<Vertex>().swap(g_vertices);
}

void DrawCursor(float x, float y) {
    using namespace SimsSDL::GL1;
    SetScissorRegister(0, 0, g_gs->Width, g_gs->Height);
    Apply({ZTest::Off, false, false, false});
    const auto arrow = [&](float grow, Rgba color) {
        const Vertex corners[3] = {{x - grow, y - 2 * grow, 0, 0, 0, color},
                                   {x + 13 + 2 * grow, y + 12 + grow, 0, 0, 0, color},
                                   {x - grow, y + 18 + 2 * grow, 0, 0, 0, color}};
        Triangle(corners, false, 0, 0);
    };
    arrow(1.5f, {0, 0, 0, 255});
    arrow(0.0f, {255, 255, 255, 255});
}

bool g_presented = false;

void Present() {
    using namespace SimsSDL::GL1;
    Send();
    gsKit_queue_exec(g_gs);
    // gsKit_sync_flip polls for the blank, which would starve the threads below this one; sleep until it instead.
    // Every signal a slow frame missed is taken first (the kernel counts past max_count), or the wait would return at
    // once and this thread would never let go of the processor.
    while (PollSema(g_blank) >= 0) {
    }
    WaitSema(g_blank);
    gsKit_display_buffer(g_gs);
    g_gs->ActiveBuffer ^= 1;
    gsKit_setactive(g_gs);
    gsKit_TexManager_nextFrame(g_gs);
    g_presented = true;
}

namespace {

std::uint64_t g_busySince = 0, g_busyShown = 0;
bool g_busy = false, g_busyShowing = false;
unsigned g_busyStep = 0;

std::uint32_t g_busyPanel = 0, g_busySpinner = 0;
int g_panelWidth = 0, g_panelHeight = 0, g_spinnerSide = 0, g_spinnerFrames = 1;

void DrawBusyArt() {
    using namespace SimsSDL::GL1;
    const float left = static_cast<float>((g_gs->Width - g_panelWidth) / 2);
    const float top = static_cast<float>((g_gs->Height - g_panelHeight) / 2);
    const auto picture = [](std::uint32_t name, float x, float y, float w, float h, float u, float uw) {
        Texture* texture = Find(name);
        if (!texture) return;
        float su = 1, sv = 1;
        Select(*texture, false, false, su, sv);
        Apply({ZTest::Off, true, true, true});
        Rectangle(x, y, w, h, u, 0, uw, 1, false, 0.0f, {255, 255, 255, 255}, true, su, sv);
    };
    picture(g_busyPanel, left, top, static_cast<float>(g_panelWidth), static_cast<float>(g_panelHeight), 0, 1);
    const float side = static_cast<float>(g_spinnerSide), inset = (static_cast<float>(g_panelHeight) - side) / 2;
    const float step = 1.0f / static_cast<float>(g_spinnerFrames);
    picture(g_busySpinner, left + inset, top + inset, side, side,
            static_cast<float>(g_busyStep++ % static_cast<unsigned>(g_spinnerFrames)) * step, step);
}

void DrawBusy() {
    using namespace SimsSDL::GL1;
    SetScissorRegister(0, 0, g_gs->Width, g_gs->Height);
    if (g_busyPanel) {
        DrawBusyArt();
        return;
    }
    // Five by seven, a bit to the pixel, the left one highest.
    static constexpr std::uint8_t Letters[7][7] = {
        {16, 16, 16, 16, 16, 16, 31},  // L
        {14, 17, 17, 17, 17, 17, 14},  // O
        {14, 17, 17, 31, 17, 17, 17},  // A
        {30, 17, 17, 17, 17, 17, 30},  // D
        {14, 4, 4, 4, 4, 4, 14},       // I
        {17, 25, 21, 19, 17, 17, 17},  // N
        {14, 17, 16, 23, 17, 17, 15},  // G
    };
    constexpr float Pixel = 4, Width = 10 * 6 * Pixel, Height = 7 * Pixel;
    const float left = (static_cast<float>(g_gs->Width) - Width) / 2, top = (static_cast<float>(g_gs->Height) - Height) / 2;
    SetScissorRegister(0, 0, g_gs->Width, g_gs->Height);
    Apply({ZTest::Off, false, false, true});
    const auto box = [](float x, float y, float w, float h, Rgba color) {
        Rectangle(x, y, w, h, 0, 0, 0, 0, false, 0.0f, color, false, 0, 0);
    };
    box(left - 24, top - 20, Width + 48, Height + 40, {20, 24, 80, 255});
    const int dots = static_cast<int>(g_busyStep++ % 4);
    for (int c = 0; c < 7 + dots; c++) {
        const float x = left + static_cast<float>(c) * 6 * Pixel;
        if (c >= 7) {
            box(x, top + 6 * Pixel, Pixel, Pixel, {255, 255, 255, 255});
            continue;
        }
        for (int row = 0; row < 7; row++)
            for (int bit = 0; bit < 5; bit++)
                if (Letters[c][row] & (16 >> bit))
                    box(x + static_cast<float>(bit) * Pixel, top + static_cast<float>(row) * Pixel, Pixel, Pixel,
                        {255, 255, 255, 255});
    }
}

}  // namespace

void SetBusyArt(const unsigned char* panel, int width, int height, const unsigned char* spinner, int side, int frames) {
    g_busyPanel = SimsSDL::GL1::CreateTexture(width, height, panel);
    g_busySpinner = SimsSDL::GL1::CreateTexture(side * frames, side, spinner);
    g_panelWidth = width;
    g_panelHeight = height;
    g_spinnerSide = side;
    g_spinnerFrames = frames;
}

// Drawn straight onto the picture being shown, which so stays as the last whole frame: swapping the buffers would
// alternate between the last two.
void ShowBusy() {
    using namespace SimsSDL::GL1;
    // Which buffer is shown is only settled by a first Present.
    if (!g_presented) Present();
    Send();  // what is queued belongs to the hidden buffer
    g_gs->ActiveBuffer ^= 1;
    gsKit_setactive(g_gs);
    DrawBusy();
    Send();
    gsKit_queue_exec(g_gs);  // gsKit_setactive takes effect at once, so this has to be drawn before switching back
    dmaKit_wait_fast();
    g_gs->ActiveBuffer ^= 1;
    gsKit_setactive(g_gs);
    g_busyShown = SDL_GetTicks();
}

void BusyBegin() {
    g_busySince = SDL_GetTicks();
    g_busy = true;
}

// Any thread may be the one at work (the lot is loaded on one of its own, while the main thread waits for it); the
// drawing thread itself draws nothing until BusyEnd, which lets a box being shown finish first.
void BusyPulse() {
    if (!g_busy || g_busyShowing) return;
    const std::uint64_t now = SDL_GetTicks();
    if (now - g_busySince < 500 || now - g_busyShown < 100) return;
    g_busyShowing = true;
    ShowBusy();
    g_busyShowing = false;
}

void BusyEnd() {
    g_busy = false;
    while (g_busyShowing) DelayThread(1000);
}

}  // namespace ps2
