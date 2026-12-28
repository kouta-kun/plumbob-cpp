#include "SimsSDL/GL1.hpp"

#include "Base/MemMark.hpp"

#include <SDL3/SDL_opengl.h>
#ifdef SIMS_GLES1
extern "C" void glClearDepthf(float depth);
#endif
#include <malloc.h>

#include <algorithm>
#include <bit>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <unordered_set>
#include <vector>

namespace SimsSDL::GL1 {

namespace {

bool g_active = false;
int g_depthBits = 24;
Stats g_stats;

struct PipelineState {
    GPUContext::Program Program;
    GPUContext::DepthMode Depth;
};
struct SamplerState {
    bool Linear, Repeat;
};
std::map<std::pair<int, int>, PipelineState*> g_pipelines;
SamplerState g_samplers[4] = {{false, false}, {false, true}, {true, false}, {true, true}};

// The vertex layout of glInterleavedArrays(GL_T2F_C4UB_V3F).
struct Vertex {
    float U, V;
    std::uint8_t R, G, B, A;
    float X, Y, Z;
};

struct PassState {
    int FramebufferHeight = 0;
    SDL_Rect Scissor{};
    const PipelineState* Pipeline = nullptr;
    const GPUTexture* Texture = nullptr;
    const GPUTexture* Texture2 = nullptr;  // the depth map of a depth sprite
    const SamplerState* Sampler = nullptr;
    const GPUBuffer* Storage = nullptr;
    Quad Uniform;
};
#ifdef SIMS_GLES1
constexpr GLint ClampMode = GL_CLAMP_TO_EDGE, InternalRgba = GL_RGBA;
#else
constexpr GLint ClampMode = GL_CLAMP, InternalRgba = GL_RGBA8;
#endif

void VertexArrays(const Vertex* v) {
    glEnableClientState(GL_VERTEX_ARRAY);
    glEnableClientState(GL_COLOR_ARRAY);
    glEnableClientState(GL_TEXTURE_COORD_ARRAY);
    glVertexPointer(3, GL_FLOAT, sizeof(Vertex), &v->X);
    glColorPointer(4, GL_UNSIGNED_BYTE, sizeof(Vertex), &v->R);
    glTexCoordPointer(2, GL_FLOAT, sizeof(Vertex), &v->U);
}
PassState g_pass;
std::vector<Vertex> g_vertices;
std::unordered_set<const GPUTexture*> g_frameTextures;

using Program = GPUContext::Program;
using DepthMode = GPUContext::DepthMode;

float SrgbOfLinear(float c) {
    c = std::clamp(c, 0.0f, 1.0f);
    return c <= 0.0031308f ? c * 12.92f : 1.055f * std::pow(c, 1.0f / 2.4f) - 0.055f;
}
std::uint8_t Byte(float c) { return static_cast<std::uint8_t>(std::clamp(c, 0.0f, 1.0f) * 255.0f + 0.5f); }

// A tint is a linear multiplier on linear colour; on sRGB colour the same brightness is about its 1/2.2 power.
struct Rgba {
    std::uint8_t R, G, B, A;
};
Rgba TintColor(const Base::Vector4& tint, float scale = 1.0f) {
    const auto channel = [&](float t) { return Byte(std::pow(std::clamp(t * scale, 0.0f, 1.0f), 1.0f / 2.2f)); };
    return {channel(tint.X), channel(tint.Y), channel(tint.Z), Byte(tint.W * scale)};
}
Rgba SrgbColor(const Base::Vector4& color, const Base::Vector4& tint) {
    const auto channel = [&](float c, float t) {
        return Byte(c * std::pow(std::clamp(t, 0.0f, 1.0f), 1.0f / 2.2f));
    };
    return {channel(color.X, tint.X), channel(color.Y, tint.Y), channel(color.Z, tint.Z), Byte(color.W * tint.W)};
}

void Emit(float px, float py, float pz, float u, float v, Rgba color, float canvasW, float canvasH) {
    g_vertices.push_back({u, v, color.R, color.G, color.B, color.A, px / canvasW * 2.0f - 1.0f,
                          1.0f - py / canvasH * 2.0f, pz * 2.0f - 1.0f});
}

float TriangleArea(const Vertex* a, float w, float h) {
    const float bx0 = std::min({a[0].X, a[1].X, a[2].X}), bx1 = std::max({a[0].X, a[1].X, a[2].X});
    const float by0 = std::min({a[0].Y, a[1].Y, a[2].Y}), by1 = std::max({a[0].Y, a[1].Y, a[2].Y});
    const float full = (bx1 - bx0) * (by1 - by0);
    const float visible = (std::min(bx1, 1.0f) - std::max(bx0, -1.0f)) * (std::min(by1, 1.0f) - std::max(by0, -1.0f));
    const float share = full > 1e-12f ? std::clamp(visible / full, 0.0f, 1.0f) : 1.0f;
    const float x0 = (a[0].X + 1) * 0.5f * w, y0 = (a[0].Y + 1) * 0.5f * h;
    const float x1 = (a[1].X + 1) * 0.5f * w, y1 = (a[1].Y + 1) * 0.5f * h;
    const float x2 = (a[2].X + 1) * 0.5f * w, y2 = (a[2].Y + 1) * 0.5f * h;
    return std::abs((x1 - x0) * (y2 - y0) - (x2 - x0) * (y1 - y0)) * 0.5f * share;
}

const GPUTexture* AsTexture(SDL_GPUTexture* handle) { return reinterpret_cast<const GPUTexture*>(handle); }

bool IsDepthSpriteProgram(Program p) { return p == Program::SpriteDepth || p == Program::SpriteDepthBatch || p == Program::SpriteDepthAtlas; }

void ApplyPipeline(const PipelineState& state) {
    const auto layout = GPUContext::ProgramLayout(state.Program);
    g_stats.StateChanges++;
    const bool sprite = IsDepthSpriteProgram(state.Program);
    const bool blended = layout.Blended;
    if (blended) {
        glEnable(GL_BLEND);
        glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    } else {
        glDisable(GL_BLEND);
    }
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glDepthMask(GL_FALSE);
    glDisable(GL_DEPTH_TEST);
    const bool meshProgram = state.Program == Program::Avatar || state.Program == Program::Surface ||
                             state.Program == Program::AvatarMask;
    if (!sprite && meshProgram) {
        switch (state.Depth) {
            case DepthMode::Flat: break;
            case DepthMode::Mesh:
                glEnable(GL_DEPTH_TEST);
                glDepthFunc(GL_LEQUAL);
                glDepthMask(GL_TRUE);
                break;
            case DepthMode::MeshEdge:
                glEnable(GL_DEPTH_TEST);
                glDepthFunc(GL_LEQUAL);
                break;
            case DepthMode::MeshDepthPrepass:
                glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
                glEnable(GL_DEPTH_TEST);
                glDepthFunc(GL_LEQUAL);
                glDepthMask(GL_TRUE);
                break;
            case DepthMode::MeshDepthBack:
                glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
                glEnable(GL_DEPTH_TEST);
                glDepthFunc(GL_GEQUAL);
                glDepthMask(GL_TRUE);
                break;
            case DepthMode::MeshEqual:
                glEnable(GL_DEPTH_TEST);
                glDepthFunc(GL_EQUAL);
                break;
            case DepthMode::DepthReset:
                glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
                glEnable(GL_DEPTH_TEST);
                glDepthFunc(GL_ALWAYS);
                glDepthMask(GL_TRUE);
                break;
        }
    }
    const bool textured = state.Program != Program::Terrain && state.Program != Program::Placement;
    if (textured) {
        glEnable(GL_TEXTURE_2D);
        glEnable(GL_ALPHA_TEST);
        glAlphaFunc(GL_GREATER, 0.004f);
    } else {
        glDisable(GL_TEXTURE_2D);
        glDisable(GL_ALPHA_TEST);
    }
}

struct Deferred {
    std::vector<Vertex> Vertices;
    const GPUTexture* Texture;
    const SamplerState* Sampler;
    const PipelineState* Pipeline;
};
std::vector<Deferred> g_deferred;
std::vector<float> g_depthRows;

void BindTexture(const GPUTexture* texture, const SamplerState* sampler);
void ApplyPipeline(const PipelineState& state);

// ES 1.1 cannot write a depth image, so there the depth map becomes triangles: a quadtree of cells, each given the
// plane that fits its visible pixels, split until the plane is within a few depth map steps of all of them.
constexpr int DepthMeshCell = 16, DepthMeshSmallestCell = 2;
constexpr float DepthMeshTolerance = 4.0f;

void BuildDepthCell(std::vector<DepthVertex>& mesh, const GPUTexture& color, const GPUTexture& depthMap, int x0, int y0,
                    int size) {
    const int x1 = std::min(x0 + size, color.Width), y1 = std::min(y0 + size, color.Height);
    if (x1 <= x0 || y1 <= y0) return;
    const auto visible = [&](int x, int y) {
        return color.Mask[static_cast<std::size_t>(y) * static_cast<std::size_t>(color.Width) + static_cast<std::size_t>(x)] > 0;
    };
    const auto raw = [&](int x, int y) {
        const int dx = (2 * x + 1) * depthMap.Width / (2 * color.Width), dy = (2 * y + 1) * depthMap.Height / (2 * color.Height);
        return static_cast<float>(
            depthMap.Mask[static_cast<std::size_t>(dy) * static_cast<std::size_t>(depthMap.Width) + static_cast<std::size_t>(dx)]);
    };
    float n = 0, sx = 0, sy = 0, sz = 0;
    for (int y = y0; y < y1; y++)
        for (int x = x0; x < x1; x++)
            if (visible(x, y)) {
                n += 1;
                sx += static_cast<float>(x) + 0.5f;
                sy += static_cast<float>(y) + 0.5f;
                sz += raw(x, y);
            }
    if (n == 0) return;
    const float mx = sx / n, my = sy / n, mz = sz / n;
    float xx = 0, xy = 0, yy = 0, xz = 0, yz = 0;
    for (int y = y0; y < y1; y++)
        for (int x = x0; x < x1; x++)
            if (visible(x, y)) {
                const float dx = static_cast<float>(x) + 0.5f - mx, dy = static_cast<float>(y) + 0.5f - my;
                const float dz = raw(x, y) - mz;
                xx += dx * dx;
                xy += dx * dy;
                yy += dy * dy;
                xz += dx * dz;
                yz += dy * dz;
            }
    float bx = 0, by = 0;
    if (const float det = xx * yy - xy * xy; det > 1e-3f) {
        bx = (xz * yy - yz * xy) / det;
        by = (yz * xx - xz * xy) / det;
    } else {
        if (xx > 0) bx = xz / xx;
        if (yy > 0 && xx <= 0) by = yz / yy;
    }
    const auto plane = [&](float x, float y) { return mz + bx * (x - mx) + by * (y - my); };
    if (size > DepthMeshSmallestCell) {
        for (int y = y0; y < y1; y++)
            for (int x = x0; x < x1; x++)
                if (visible(x, y) && std::abs(raw(x, y) - plane(static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f)) >
                                        DepthMeshTolerance) {
                    const int half = size / 2;
                    for (int k = 0; k < 4; k++)
                        BuildDepthCell(mesh, color, depthMap, x0 + (k & 1) * half, y0 + (k >> 1) * half, half);
                    return;
                }
    }
    const auto corner = [&](int x, int y) {
        const float fx = static_cast<float>(x), fy = static_cast<float>(y);
        return DepthVertex{fx / static_cast<float>(color.Width), fy / static_cast<float>(color.Height), plane(fx, fy) / 254.0f};
    };
    const DepthVertex c[4] = {corner(x0, y0), corner(x1, y0), corner(x0, y1), corner(x1, y1)};
    for (const int i : {0, 1, 2, 2, 1, 3}) mesh.push_back(c[i]);
}

const std::vector<DepthVertex>& DepthMeshOf(const GPUTexture& color, const GPUTexture& depthMap) {
    if (color.DepthMeshSource != &depthMap) {
        color.DepthMesh.clear();
        for (int y = 0; y < color.Height; y += DepthMeshCell)
            for (int x = 0; x < color.Width; x += DepthMeshCell) BuildDepthCell(color.DepthMesh, color, depthMap, x, y, DepthMeshCell);
        color.DepthMesh.shrink_to_fit();
        color.DepthMeshSource = &depthMap;
    }
    return color.DepthMesh;
}

// A depth sprite drawn as its depth mesh, hidden where walls or other sprites are nearer. The opaque pixels write
// depth, which also hides the avatars drawn afterwards; the soft edges are blended over without writing any.
void DrawSpriteDepthMesh(const Quad& q, const GPUTexture& color, const GPUTexture& depthMap, float cw, float ch) {
    if (!color.GLName || color.Mask.empty() || depthMap.Mask.empty()) return;
    const auto& mesh = DepthMeshOf(color, depthMap);
    if (mesh.empty()) return;
    const bool flip = q.CanvasPadding.Z > 0.0f;
    const float near = q.DepthInterval.X, far = q.DepthInterval.Y;
    const Rgba tint = TintColor(q.Tint);
    static std::vector<Vertex> vertices;
    vertices.clear();
    for (const auto& v : mesh) {
        const float across = flip ? 1.0f - v.S : v.S;
        const float z = std::clamp(near + (far - near) * v.Depth, 0.0f, 1.0f);
        vertices.push_back({q.UvRect.X + v.S * q.UvRect.Z, q.UvRect.Y + v.T * q.UvRect.W, tint.R, tint.G, tint.B, tint.A,
                            (q.Rect.X + across * q.Rect.Z) / cw * 2.0f - 1.0f,
                            1.0f - (q.Rect.Y + v.T * q.Rect.W) / ch * 2.0f, z * 2.0f - 1.0f});
    }
    static constexpr SamplerState nearest{false, false};  // filtered alpha would thin out rails and leaf edges
    BindTexture(&color, &nearest);
    glEnable(GL_TEXTURE_2D);
    glEnable(GL_ALPHA_TEST);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    VertexArrays(vertices.data());
    const float opaque = 250.0f / 255.0f * static_cast<float>(tint.A) / 255.0f;
    for (const bool core : {true, false}) {
        glAlphaFunc(core ? GL_GEQUAL : GL_LESS, opaque);
        glDepthMask(core ? GL_TRUE : GL_FALSE);
        glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(vertices.size()));
        g_stats.DrawCalls++;
        g_stats.Vertices += vertices.size();
        g_stats.Triangles += vertices.size() / 3;
    }
    g_stats.DepthWrites++;
    g_stats.ProgramDraws[static_cast<std::size_t>(Program::SpriteDepth)]++;
    g_stats.ProgramVertices[static_cast<std::size_t>(Program::SpriteDepth)] += vertices.size() * 2;
    ApplyPipeline(*g_pass.Pipeline);
}

#ifndef SIMS_GLES1
// The shader writes each pixel of a depth sprite at mix(near, far, depth map). Here the depth buffer gets the same
// values from the CPU, only where the sprite is opaque, so that avatars drawn afterwards are hidden by exactly the
// parts of the furniture and walls that are in front of them.
void WriteSpriteDepth(const Quad& q, const GPUTexture& color, const GPUTexture& depthMap, float cw, float ch) {
    if (color.Mask.empty() || depthMap.Mask.empty() || q.Rect.Z <= 0 || q.Rect.W <= 0) return;
    const int x0 = std::max({static_cast<int>(std::floor(q.Rect.X)), g_pass.Scissor.x, 0});
    const int y0 = std::max({static_cast<int>(std::floor(q.Rect.Y)), g_pass.Scissor.y, 0});
    const int x1 = std::min({static_cast<int>(std::ceil(q.Rect.X + q.Rect.Z)), g_pass.Scissor.x + g_pass.Scissor.w,
                             static_cast<int>(cw)});
    const int y1 = std::min({static_cast<int>(std::ceil(q.Rect.Y + q.Rect.W)), g_pass.Scissor.y + g_pass.Scissor.h,
                             static_cast<int>(ch)});
    const int w = x1 - x0, h = y1 - y0;
    if (w <= 0 || h <= 0) return;
    g_depthRows.assign(static_cast<std::size_t>(w) * static_cast<std::size_t>(h), 1.0f);
    const bool flip = q.CanvasPadding.Z > 0.0f;
    const float near = q.DepthInterval.X, far = q.DepthInterval.Y;
    for (int j = 0; j < h; j++) {
        const float v = (static_cast<float>(y0 + j) + 0.5f - q.Rect.Y) / q.Rect.W;
        const int cy = std::clamp(static_cast<int>(v * static_cast<float>(color.Height)), 0, color.Height - 1);
        const int dy = std::clamp(static_cast<int>(v * static_cast<float>(depthMap.Height)), 0, depthMap.Height - 1);
        float* row = &g_depthRows[static_cast<std::size_t>(h - 1 - j) * static_cast<std::size_t>(w)];  // GL rows go upward
        for (int i = 0; i < w; i++) {
            float u = (static_cast<float>(x0 + i) + 0.5f - q.Rect.X) / q.Rect.Z;
            if (flip) u = 1.0f - u;
            const int cx = std::clamp(static_cast<int>(u * static_cast<float>(color.Width)), 0, color.Width - 1);
            if (color.Mask[static_cast<std::size_t>(cy) * static_cast<std::size_t>(color.Width) + static_cast<std::size_t>(cx)] < 250)
                continue;
            const int dx = std::clamp(static_cast<int>(u * static_cast<float>(depthMap.Width)), 0, depthMap.Width - 1);
            const float raw = depthMap.Mask[static_cast<std::size_t>(dy) * static_cast<std::size_t>(depthMap.Width) + static_cast<std::size_t>(dx)];
            row[i] = std::clamp(near + (far - near) * raw / 254.0f, 0.0f, 1.0f);
        }
    }
    glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
    glDisable(GL_TEXTURE_2D);
    glDisable(GL_BLEND);
    glDisable(GL_ALPHA_TEST);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    glDepthMask(GL_TRUE);
    glRasterPos2f((static_cast<float>(x0) + 0.5f) / cw * 2.0f - 1.0f, 1.0f - (static_cast<float>(y1) - 0.5f) / ch * 2.0f);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glDrawPixels(w, h, GL_DEPTH_COMPONENT, GL_FLOAT, g_depthRows.data());
    g_stats.DepthWrites++;
    g_stats.DepthWritePixels += static_cast<std::uint64_t>(w) * static_cast<std::uint64_t>(h);
    ApplyPipeline(*g_pass.Pipeline);
}

#endif

void BindTexture(const GPUTexture* texture, const SamplerState* sampler) {
    if (!texture || !texture->GLName) return;
    glBindTexture(GL_TEXTURE_2D, texture->GLName);
    const bool linear = sampler ? sampler->Linear : true;
    const bool repeat = sampler ? sampler->Repeat : false;
    const std::uint8_t params = static_cast<std::uint8_t>((linear ? 1 : 0) | (repeat ? 2 : 0));
    if (texture->GLParams != params) {
        texture->GLParams = params;
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, linear ? GL_LINEAR : GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, linear ? GL_LINEAR : GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, repeat ? GL_REPEAT : ClampMode);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, repeat ? GL_REPEAT : ClampMode);
    }
    g_stats.TextureBinds++;
    if (g_frameTextures.insert(texture).second) {
        g_stats.UniqueTextures++;
        g_stats.UniqueTexturePx += static_cast<std::uint64_t>(texture->Width) * static_cast<std::uint64_t>(texture->Height);
    }
}

void QuadVertices(float x, float y, float w, float h, float u0, float v0, float uw, float vh, bool flip, float z,
                  Rgba color, float cw, float ch) {
    const float xs[4] = {x, x + w, x, x + w}, ys[4] = {y, y, y + h, y + h};
    const float us[4] = {0, 1, 0, 1}, vs[4] = {0, 0, 1, 1};
    static constexpr int order[6] = {0, 1, 2, 2, 1, 3};
    for (const int i : order) {
        const float su = flip ? 1.0f - us[i] : us[i];
        Emit(xs[i], ys[i], z, u0 + su * uw, v0 + vs[i] * vh, color, cw, ch);
    }
}

}  // namespace

void FlushDeferred();

bool Active() { return g_active; }
void SetActive(bool active) { g_active = active; }
void SetDepthBits(int bits) { g_depthBits = bits; }
Stats& GetStats() { return g_stats; }

SDL_GPUGraphicsPipeline* PipelineHandle(Program program, DepthMode depth) {
    auto& slot = g_pipelines[{static_cast<int>(program), static_cast<int>(depth)}];
    if (!slot) slot = new PipelineState{program, depth};
    return reinterpret_cast<SDL_GPUGraphicsPipeline*>(slot);
}

SDL_GPUSampler* SamplerHandle(bool linear, bool repeat) {
    return reinterpret_cast<SDL_GPUSampler*>(&g_samplers[(linear ? 2 : 0) + (repeat ? 1 : 0)]);
}

namespace {

// Colours a texture needs, up to 257 (meaning more than 256).
int ColourCount(const std::uint8_t* rgba, std::size_t pixels) {
    std::uint32_t table[1024] = {};
    bool used[1024] = {};
    int count = 0;
    for (std::size_t i = 0; i < pixels; i++) {
        std::uint32_t value;
        std::memcpy(&value, rgba + i * 4, 4);
        std::uint32_t slot = (value * 2654435761u) >> 22;
        while (used[slot] && table[slot] != value) slot = (slot + 1) & 1023;
        if (!used[slot]) {
            used[slot] = true;
            table[slot] = value;
            if (++count > 256) return 257;
        }
    }
    return count;
}

}  // namespace

std::uint32_t CreateTexture(int width, int height, const std::uint8_t* rgba) {
    GLuint name = 0;
    glGenTextures(1, &name);
    glBindTexture(GL_TEXTURE_2D, name);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, InternalRgba, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    const auto pixels = static_cast<std::uint64_t>(width) * static_cast<std::uint64_t>(height);
    g_stats.Textures++;
    g_stats.TextureBytes += pixels * 4;
    g_stats.PeakTextureBytes = std::max(g_stats.PeakTextureBytes, g_stats.TextureBytes);
    const int colours = ColourCount(rgba, static_cast<std::size_t>(pixels));
    if (colours <= 16) {
        g_stats.Tex16++;
        g_stats.Px16 += pixels;
        g_stats.PaletteBytes += (pixels + 1) / 2 + 64;
    } else if (colours <= 256) {
        g_stats.Tex256++;
        g_stats.Px256 += pixels;
        g_stats.PaletteBytes += pixels + 1024;
    } else {
        g_stats.TexMore++;
        g_stats.PxMore += pixels;
        g_stats.PaletteBytes += pixels * 4;
    }
    return name;
}

void DeleteTexture(std::uint32_t name) {
    if (!name) return;
    GLuint glName = name;
    glDeleteTextures(1, &glName);
}

Base::Bytes ReadFramebuffer(int width, int height) {
    Base::Bytes rows(static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, rows.data());
    Base::Bytes flipped(rows.size());
    const std::size_t stride = static_cast<std::size_t>(width) * 4;
    for (int y = 0; y < height; y++)
        std::memcpy(flipped.data() + static_cast<std::size_t>(y) * stride,
                    rows.data() + static_cast<std::size_t>(height - 1 - y) * stride, stride);
    return flipped;
}

SDL_GPURenderPass* BeginPass(const SDL_GPUColorTargetInfo* colors, Uint32 colorCount,
                             const SDL_GPUDepthStencilTargetInfo* depth) {
    const GPUTexture* target = colorCount ? AsTexture(colors[0].texture) : nullptr;
    int width = target ? target->Width : 0, height = target ? target->Height : 0;
    if (!target && depth) {
        const GPUTexture* depthTexture = AsTexture(depth->texture);
        width = depthTexture->Width;
        height = depthTexture->Height;
    }
    g_pass = PassState{};
    g_pass.FramebufferHeight = height;
    g_pass.Scissor = {0, 0, width, height};
    glViewport(0, 0, width, height);
    glDisable(GL_SCISSOR_TEST);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glDepthMask(GL_TRUE);
    GLbitfield clear = 0;
    if (colorCount && colors[0].load_op == SDL_GPU_LOADOP_CLEAR) {
        const auto& c = colors[0].clear_color;
        glClearColor(SrgbOfLinear(c.r), SrgbOfLinear(c.g), SrgbOfLinear(c.b), c.a);
        clear |= GL_COLOR_BUFFER_BIT;
    }
    if (depth && depth->load_op == SDL_GPU_LOADOP_CLEAR) {
        #ifdef SIMS_GLES1
        glClearDepthf(1.0f);
#else
        glClearDepth(1.0);
#endif
        clear |= GL_DEPTH_BUFFER_BIT;
    }
    if (clear) glClear(clear);
    glDisable(GL_LIGHTING);
    glDisable(GL_CULL_FACE);
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    return reinterpret_cast<SDL_GPURenderPass*>(&g_pass);
}

void EndPass(SDL_GPURenderPass*) {
    FlushDeferred();
    glDisable(GL_SCISSOR_TEST);
    glDepthMask(GL_TRUE);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
}

void SetScissor(SDL_GPURenderPass*, const SDL_Rect* rect) {
    g_pass.Scissor = *rect;
    glEnable(GL_SCISSOR_TEST);
    glScissor(rect->x, g_pass.FramebufferHeight - rect->y - rect->h, rect->w, rect->h);
}

void FlushDeferred() {
    if (g_deferred.empty()) return;
    const PipelineState* keep = g_pass.Pipeline;
    for (auto& item : g_deferred) {
        ApplyPipeline(*item.Pipeline);
        glEnable(GL_TEXTURE_2D);
        BindTexture(item.Texture, item.Sampler);
        VertexArrays(item.Vertices.data());
        glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(item.Vertices.size()));
        g_stats.DrawCalls++;
        g_stats.Vertices += item.Vertices.size();
        g_stats.Triangles += item.Vertices.size() / 3;
        const auto slot = static_cast<std::size_t>(Program::Avatar);
        g_stats.ProgramDraws[slot]++;
        g_stats.ProgramVertices[slot] += item.Vertices.size();
    }
    g_deferred.clear();
    g_pass.Pipeline = keep;
    if (keep) ApplyPipeline(*keep);
}

void BindPipeline(SDL_GPURenderPass*, SDL_GPUGraphicsPipeline* pipeline) {
    const auto* next = reinterpret_cast<const PipelineState*>(pipeline);
    // Avatars wait until the sprites and walls have written their depth; they are drawn before anything that goes over
    // the whole lot (the footprint and ghosts, the interface) and before the translucent avatars' own passes.
    const bool overlay = next->Program == Program::Placement || next->Program == Program::Ghost ||
                         next->Program == Program::SpriteBatch || next->Program == Program::SpriteDepthBatch ||
                         next->Program == Program::Censor ||
                         (next->Program == Program::Avatar && next->Depth != DepthMode::Mesh) ||
                         next->Depth == DepthMode::DepthReset;
    if (overlay) FlushDeferred();
    g_pass.Pipeline = next;
    g_pass.Texture = nullptr;
    g_pass.Texture2 = nullptr;
    ApplyPipeline(*g_pass.Pipeline);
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
    const float cw = q.CanvasPadding.X, ch = q.CanvasPadding.Y;
    if (cw <= 0 || ch <= 0) return;
    g_vertices.clear();
    const Program program = pipeline->Program;
    bool textured = true;

    switch (program) {
        case Program::Sprite:
        case Program::Ghost:
        case Program::SpriteDepth:
        case Program::SurfaceInfoSprite: {
            // No per-pixel depth: the fringe pass only repeats the sprite.
            if (pipeline->Depth == DepthMode::MeshEdge) return;
            const bool ghost = program == Program::Ghost;
            const Rgba color = ghost ? TintColor({1, 1, 1, 1}, q.CanvasPadding.W) : TintColor(q.Tint);
            QuadVertices(q.Rect.X, q.Rect.Y, q.Rect.Z, q.Rect.W, q.UvRect.X, q.UvRect.Y, q.UvRect.Z, q.UvRect.W,
                         q.CanvasPadding.Z > 0.0f, 0.0f, ghost ? Rgba{color.A, color.A, color.A, color.A} : color, cw, ch);
            break;
        }
        case Program::SpriteBatch:
        case Program::SpriteDepthBatch: {
            if (!g_pass.Storage) return;
            struct Instance {
                float Rect[4], Uv[4], Tint[4], Params[4];
            };
            const auto* instances = reinterpret_cast<const Instance*>(g_pass.Storage->Cpu.data());
            const auto first = std::bit_cast<std::uint32_t>(q.DepthInterval.X);
            const auto available = g_pass.Storage->Cpu.size() / sizeof(Instance);
            for (Uint32 i = 0; i < vertexCount / 6; i++) {
                if (first + i >= available) break;
                const Instance& in = instances[first + i];
                if (in.Params[1] < -0.5f) continue;
                const float t = in.Tint[3];
                QuadVertices(in.Rect[0], in.Rect[1], in.Rect[2], in.Rect[3], in.Uv[0], in.Uv[1], in.Uv[2], in.Uv[3],
                             in.Params[0] > 0.0f, 0.0f, Rgba{Byte(in.Tint[0]), Byte(in.Tint[1]), Byte(in.Tint[2]), Byte(t)},
                             cw, ch);
            }
            break;
        }
        case Program::Terrain:
        case Program::Placement: {
            textured = false;
            if (!g_pass.Storage) return;
            struct Terrain {
                float Position[2], Grass[2], Color[4], Dark[4];
            };
            const auto* vertices = reinterpret_cast<const Terrain*>(g_pass.Storage->Cpu.data());
            const auto available = g_pass.Storage->Cpu.size() / sizeof(Terrain);
            const bool terrain = program == Program::Terrain;
            for (Uint32 i = 0; i < vertexCount && i < available; i++) {
                const Terrain& v = vertices[i];
                const Base::Vector4 color{v.Color[0], v.Color[1], v.Color[2], v.Color[3]};
                // Placement colours are straight colours; the terrain's are sRGB ramp ends tinted by the light.
                const Rgba c = terrain ? SrgbColor(color, q.Tint)
                                       : Rgba{Byte(color.X * color.W), Byte(color.Y * color.W), Byte(color.Z * color.W),
                                              Byte(color.W)};
                Emit(q.Rect.X + v.Position[0] * q.Rect.Z, q.Rect.Y + v.Position[1] * q.Rect.W, 0.0f, 0, 0, c, cw, ch);
            }
            break;
        }
        case Program::Avatar:
        case Program::Surface:
        case Program::AvatarMask: {
            if (!g_pass.Storage) return;
            struct Avatar {
                float Position[4], Uv[2], Padding[2], Normal[4];
            };
            const auto* vertices = reinterpret_cast<const Avatar*>(g_pass.Storage->Cpu.data());
            const auto available = g_pass.Storage->Cpu.size() / sizeof(Avatar);
            const auto base = std::bit_cast<std::uint32_t>(q.DepthInterval.X);
            const float yaw = q.DepthInterval.Y;
            const Rgba color = TintColor(q.Tint);
            const bool depthOnly = pipeline->Depth == DepthMode::DepthReset;
            for (Uint32 i = 0; i < vertexCount; i++) {
                if (base + i >= available) break;
                const Avatar& v = vertices[base + i];
                float x = v.Position[0], y = v.Position[1], z = v.Position[2];
                if (yaw != 0.0f && v.Padding[1] > 0.0f) {
                    const float c = std::cos(yaw), s = std::sin(yaw), su = x - 0.5f, sv = v.Padding[0];
                    const float suRot = su * c - sv * s, svRot = sv * c + su * s;
                    const float dv = (svRot - sv) / (32.0f * v.Padding[1]);
                    x = 0.5f + suRot;
                    y += 0.5f * (svRot - sv);
                    z = std::clamp(z - dv * 0.003f, 0.001f, 0.999f);
                }
                Emit(q.Rect.X + x * q.Rect.Z, q.Rect.Y + y * q.Rect.W, z, v.Uv[0], v.Uv[1], color, cw, ch);
            }
            textured = !depthOnly;
            break;
        }
        default: return;  // censor blocks, masks and depth-only passes have no fixed-function equivalent here
    }
    // Triangles wholly off screen are dropped, as a PS2's vertex unit would; the rest count only their visible part.
    {
        std::size_t kept = 0;
        for (std::size_t i = 0; i + 2 < g_vertices.size(); i += 3) {
            float minX = 1e30f, maxX = -1e30f, minY = 1e30f, maxY = -1e30f;
            for (int k = 0; k < 3; k++) {
                minX = std::min(minX, g_vertices[i + k].X);
                maxX = std::max(maxX, g_vertices[i + k].X);
                minY = std::min(minY, g_vertices[i + k].Y);
                maxY = std::max(maxY, g_vertices[i + k].Y);
            }
            if (maxX < -1.0f || minX > 1.0f || maxY < -1.0f || minY > 1.0f) continue;
            if (kept != i) std::copy(g_vertices.begin() + static_cast<long>(i), g_vertices.begin() + static_cast<long>(i) + 3,
                                     g_vertices.begin() + static_cast<long>(kept));
            kept += 3;
        }
        g_vertices.resize(kept);
    }
    if (g_vertices.empty()) return;

    if (program == Program::Avatar && pipeline->Depth == DepthMode::Mesh && g_pass.Texture && g_pass.Texture->GLName) {
        g_deferred.push_back({g_vertices, g_pass.Texture, g_pass.Sampler, pipeline});
        return;
    }
    if (program == Program::SpriteDepth && g_pass.Texture && g_pass.Texture2) {
#ifdef SIMS_GLES1
        DrawSpriteDepthMesh(q, *g_pass.Texture, *g_pass.Texture2, cw, ch);
        return;
#else
        static const bool mesh = std::getenv("SIMS_GL1_DEPTH_MESH") != nullptr;  // to compare with the ES build
        if (mesh) {
            DrawSpriteDepthMesh(q, *g_pass.Texture, *g_pass.Texture2, cw, ch);
            return;
        }
        WriteSpriteDepth(q, *g_pass.Texture, *g_pass.Texture2, cw, ch);
#endif
    }
    if (textured) {
        if (!g_pass.Texture || !g_pass.Texture->GLName) return;  // a depth map or a missing texture
        BindTexture(g_pass.Texture, g_pass.Sampler);
        glEnable(GL_TEXTURE_2D);
    } else {
        glDisable(GL_TEXTURE_2D);
    }
    VertexArrays(g_vertices.data());
    glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(g_vertices.size()));

    g_stats.DrawCalls++;
    g_stats.Vertices += g_vertices.size();
    g_stats.Triangles += g_vertices.size() / 3;
    double fill = 0;
    for (std::size_t i = 0; i + 2 < g_vertices.size(); i += 3) fill += TriangleArea(&g_vertices[i], cw, ch);
    g_stats.FillPixels += fill;
    const auto slot = static_cast<std::size_t>(program);
    g_stats.ProgramFill[slot] += fill;
    g_stats.ProgramDraws[slot]++;
    g_stats.ProgramVertices[slot] += g_vertices.size();
}

void DrawCursor(float x, float y, int width, int height) {
    if (width <= 0 || height <= 0) return;
    g_vertices.clear();
    const auto arrow = [&](float dx, float dy, float size, Rgba color) {
        const float w = static_cast<float>(width), h = static_cast<float>(height);
        Emit(x + dx, y + dy, 0.0f, 0, 0, color, w, h);
        Emit(x + dx, y + dy + size, 0.0f, 0, 0, color, w, h);
        Emit(x + dx + size * 0.7f, y + dy + size * 0.7f, 0.0f, 0, 0, color, w, h);
    };
    arrow(-2.0f, -4.0f, 26.0f, {0, 0, 0, 255});
    arrow(0.0f, 0.0f, 19.0f, {255, 255, 255, 255});
    glViewport(0, 0, width, height);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_TEXTURE_2D);
    glDisable(GL_ALPHA_TEST);
    glDisable(GL_BLEND);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    VertexArrays(g_vertices.data());
    glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(g_vertices.size()));
}

void BeginFrame() {
    g_stats.DrawCalls = g_stats.Vertices = g_stats.Triangles = g_stats.TextureBinds = g_stats.StateChanges = 0;
    g_stats.FillPixels = 0;
    std::fill(std::begin(g_stats.ProgramFill), std::end(g_stats.ProgramFill), 0.0);
    std::fill(std::begin(g_stats.ProgramDraws), std::end(g_stats.ProgramDraws), 0);
    std::fill(std::begin(g_stats.ProgramVertices), std::end(g_stats.ProgramVertices), 0);
    g_stats.UniqueTextures = g_stats.UniqueTexturePx = 0;
    g_frameTextures.clear();
}

void EndFrame() {
    g_stats.Frames++;
    g_stats.MaxDrawCalls = std::max(g_stats.MaxDrawCalls, g_stats.DrawCalls);
    g_stats.MaxVertices = std::max(g_stats.MaxVertices, g_stats.Vertices);
    g_stats.MaxFillPixels = std::max(g_stats.MaxFillPixels, g_stats.FillPixels);
    g_stats.MaxUniqueTexturePx = std::max(g_stats.MaxUniqueTexturePx, g_stats.UniqueTexturePx);
    g_stats.MaxUniqueTextures = std::max(g_stats.MaxUniqueTextures, g_stats.UniqueTextures);
}

void PrintReport(std::FILE* out, int width, int height) {
    const auto& s = g_stats;
    const auto mb = [](double bytes) { return bytes / (1024.0 * 1024.0); };
    const double screen = static_cast<double>(width) * height;
    std::fprintf(out, "-- GL1 report (%dx%d, %llu frames) --\n", width, height, static_cast<unsigned long long>(s.Frames));
    std::fprintf(out, "resident textures: %llu, %.1f MB as RGBA8 (peak %.1f MB); %llu R8 depth maps (%.1f MB), kept in RAM for sprite depth writes\n",
                 static_cast<unsigned long long>(s.Textures), mb(static_cast<double>(s.TextureBytes)),
                 mb(static_cast<double>(s.PeakTextureBytes)), static_cast<unsigned long long>(s.DepthMaps),
                 mb(static_cast<double>(s.DepthMapBytes)));
    std::fprintf(out, "  if indexed (CT4/CT8): %.1f MB uploaded so far; colours needed: <=16: %llu tex (%.1f Mpx), <=256: %llu (%.1f Mpx), more: %llu (%.1f Mpx)\n",
                 mb(static_cast<double>(s.PaletteBytes)), static_cast<unsigned long long>(s.Tex16), s.Px16 / 1e6,
                 static_cast<unsigned long long>(s.Tex256), s.Px256 / 1e6, static_cast<unsigned long long>(s.TexMore),
                 s.PxMore / 1e6);
    std::fprintf(out, "vertex buffers: %llu, %.1f MB (peak %.1f MB)\n", static_cast<unsigned long long>(s.Buffers),
                 mb(static_cast<double>(s.BufferBytes)), mb(static_cast<double>(s.PeakBufferBytes)));
    std::fprintf(out, "last frame: %llu draws, %llu vertices, fill %.2fx screen, %llu distinct textures (%.2f MB at 8 bit)\n",
                 static_cast<unsigned long long>(s.DrawCalls), static_cast<unsigned long long>(s.Vertices),
                 screen > 0 ? s.FillPixels / screen : 0.0, static_cast<unsigned long long>(s.UniqueTextures),
                 mb(static_cast<double>(s.UniqueTexturePx)));
    std::fprintf(out, "worst frame: %llu draws, %llu vertices, fill %.2fx screen, %llu distinct textures (%.2f MB at 8 bit)\n",
                 static_cast<unsigned long long>(s.MaxDrawCalls), static_cast<unsigned long long>(s.MaxVertices),
                 screen > 0 ? s.MaxFillPixels / screen : 0.0, static_cast<unsigned long long>(s.MaxUniqueTextures),
                 mb(static_cast<double>(s.MaxUniqueTexturePx)));
    static const char* names[17] = {"Sprite", "SpriteBatch(UI)", "SpriteDepthBatch", "Ghost", "SpriteDepth", "Terrain",
                                    "Placement", "Surface(floor/wall mesh)", "Avatar", "GroundDepth", "HeightScatter",
                                    "AvatarMask", "Censor", "SurfInfoSprite", "SurfInfoMesh", "FloorDepth", "SpriteDepthAtlas"};
    for (int i = 0; i < 17; i++)
        if (s.ProgramDraws[i])
            std::fprintf(out, "  %-26s %5llu draws %8llu verts  fill %6.2fx\n", names[i],
                         static_cast<unsigned long long>(s.ProgramDraws[i]),
                         static_cast<unsigned long long>(s.ProgramVertices[i]), screen > 0 ? s.ProgramFill[i] / screen : 0.0);
    {
        const auto info = Base::MallocInfo();
        std::fprintf(out, "malloc: %.1f MB in use now, %.1f MB held from the OS (incl. driver and server thread)\n",
                     static_cast<double>(info.uordblks + info.hblkhd) / 1048576.0,
                     static_cast<double>(info.arena + info.hblkhd) / 1048576.0);
    }
    if (std::FILE* status = std::fopen("/proc/self/status", "r")) {
        char line[256];
        while (std::fgets(line, sizeof line, status))
            if (!std::strncmp(line, "VmRSS", 5) || !std::strncmp(line, "VmHWM", 5)) std::fprintf(out, "process %s", line);
        std::fclose(status);
    }
    // Where the resident memory sits: /proc/self/smaps_rollup does not split it, so add up smaps by mapping kind.
    if (std::FILE* smaps = std::fopen("/proc/self/smaps", "r")) {
        struct Group {
            std::string Name;
            long Rss = 0;
            long Count = 0;
        };
        std::vector<Group> groups;
        auto group = [&](const std::string& name) -> Group& {
            for (auto& g : groups)
                if (g.Name == name) return g;
            groups.push_back({name});
            return groups.back();
        };
        char line[512];
        std::string current;
        while (std::fgets(line, sizeof line, smaps)) {
            unsigned long lo = 0, hi = 0;
            char perms[8] = {}, path[400] = {};
            if (std::sscanf(line, "%lx-%lx %7s %*s %*s %*s %399[^\n]", &lo, &hi, perms, path) >= 3 && std::strchr(line, '-') &&
                std::isxdigit(static_cast<unsigned char>(line[0]))) {
                const char* p = path;
                while (*p == ' ') p++;
                if (!*p)
                    current = ((hi - lo) == 64ul * 1024 * 1024 || (hi - lo) == 128ul * 1024 * 1024) ? "anon 64 MB (malloc thread arena)"
                                                                                                   : "anon (malloc, mmap, stacks)";
                else if (!std::strcmp(p, "[heap]")) current = "[heap] (main malloc arena)";
                else if (p[0] == '[') current = p;
                else if (std::strstr(p, "memfd") || std::strstr(p, "/dev/shm") || std::strstr(p, "/dev/dri")) current = std::string("shared: ") + p;
                else if (perms[2] == 'x' || std::strstr(p, ".so")) current = "libraries and executable";
                else current = std::string("file: ") + p;
                group(current).Count++;
            } else if (!std::strncmp(line, "Rss:", 4)) {
                long kb = 0;
                std::sscanf(line + 4, "%ld", &kb);
                group(current).Rss += kb;
            }
        }
        std::fclose(smaps);
        std::sort(groups.begin(), groups.end(), [](const Group& a, const Group& b) { return a.Rss > b.Rss; });
        std::fprintf(out, "resident by mapping kind (smaps):\n");
        for (const auto& g : groups)
            if (g.Rss >= 1024) std::fprintf(out, "  %8.1f MB  %4ld maps  %s\n", static_cast<double>(g.Rss) / 1024.0, g.Count, g.Name.c_str());
    }
    // PS2: 4 MB of VRAM holds two 32-bit buffers and the Z buffer before any texture does.
    const double buffers = screen * 4 * 2 + screen * (g_depthBits == 16 ? 2 : 4);
    std::fprintf(out, "PS2 VRAM: %.2f MB framebuffers+Z at this size, leaving %.2f MB of 4 MB for textures\n", mb(buffers),
                 4.0 - mb(buffers));
}

}  // namespace SimsSDL::GL1
