#pragma once

// A fixed-function OpenGL 1.1 backend for the lot renderer, standing in for a PS2-class GPU: no shaders, textured
// triangles with vertex colour, an alpha test, a depth buffer and blending. LotRenderer's draw code is unchanged; its
// SDL_GPU calls are redirected here by GL1Macros.hpp. The vertex shaders were all a 2D transform, so each Program is
// turned into triangles on the CPU.
//
// Not reproduced (no per-pixel shader): the per-sprite depth images (sprites draw in list order and write no depth),
// the soft-edge fringe pass, bicubic/bevel sprite filtering, terrain detail, avatar lighting, censor blocks, FSR, MSAA.
#include <SDL3/SDL.h>

#include <cstdint>
#include <cstdio>

#include "SimsSDL/GPU.hpp"

namespace SimsSDL::GL1 {

bool Active();
void SetActive(bool active);

SDL_GPUGraphicsPipeline* PipelineHandle(GPUContext::Program program, GPUContext::DepthMode depth);
SDL_GPUSampler* SamplerHandle(bool linear, bool repeat);

// Needs a current GL context. rgba is straight bytes, width * height * 4.
std::uint32_t CreateTexture(int width, int height, const std::uint8_t* rgba);
// The PS2's only: an opaque picture given as palette indices, its palette as R, G, B.
std::uint32_t CreateIndexedTexture(int width, int height, const std::uint8_t* indices, const std::uint8_t* rgb, int colours);
// The PS2's only: a picture already laid out for the GS (Base/GsImage.hpp), drawn from where it is.
std::uint32_t CreateNativeTexture(std::shared_ptr<const Base::Bytes> picture);
void DeleteTexture(std::uint32_t name);
Base::Bytes ReadFramebuffer(int width, int height);

SDL_GPURenderPass* BeginPass(const SDL_GPUColorTargetInfo* colors, Uint32 colorCount,
                             const SDL_GPUDepthStencilTargetInfo* depth);
void EndPass(SDL_GPURenderPass* pass);
void SetScissor(SDL_GPURenderPass* pass, const SDL_Rect* rect);
void BindPipeline(SDL_GPURenderPass* pass, SDL_GPUGraphicsPipeline* pipeline);
void BindSamplers(SDL_GPURenderPass* pass, const SDL_GPUTextureSamplerBinding* bindings, Uint32 count);
void BindStorage(SDL_GPURenderPass* pass, SDL_GPUBuffer* const* buffers, Uint32 count);
void PushUniform(const void* data, Uint32 size);
void Draw(SDL_GPURenderPass* pass, Uint32 vertexCount);

// Counters for what a PS2 would have to hold or move. Resident figures are bytes now and at most; per-frame figures
// are reset by BeginFrame.
struct Stats {
    // Resident.
    std::uint64_t Textures = 0, TextureBytes = 0, PeakTextureBytes = 0;   // RGBA8 as uploaded
    std::uint64_t DepthMaps = 0, DepthMapBytes = 0;                       // R8 depth images, not uploaded
    std::uint64_t Buffers = 0, BufferBytes = 0, PeakBufferBytes = 0;
    // Texture census (made at upload): colours needed per texture.
    std::uint64_t Tex16 = 0, Tex256 = 0, TexMore = 0;
    std::uint64_t Px16 = 0, Px256 = 0, PxMore = 0;
    std::uint64_t PaletteBytes = 0;  // CT4/CT8 size of everything uploaded, indices only
    // Per frame.
    std::uint64_t DrawCalls = 0, Vertices = 0, Triangles = 0, TextureBinds = 0, StateChanges = 0;
    double FillPixels = 0;                                 // area of triangles drawn, before the depth test
    std::uint64_t UniqueTextures = 0, UniqueTexturePx = 0;  // distinct textures drawn this frame, and their pixels
    // Worst frame so far.
    std::uint64_t MaxDrawCalls = 0, MaxVertices = 0, MaxUniqueTexturePx = 0, MaxUniqueTextures = 0;
    double MaxFillPixels = 0;
    std::uint64_t Frames = 0;
    std::uint64_t DepthWrites = 0, DepthWritePixels = 0;  // sprite depth written to the Z buffer, total
    // Last frame by program (GPUContext::Program order).
    double ProgramFill[17] = {};
    std::uint64_t ProgramDraws[17] = {}, ProgramVertices[17] = {};
};
Stats& GetStats();
void BeginFrame();
// An arrow with its tip at x, y in framebuffer pixels, over the finished frame.
void DrawCursor(float x, float y, int width, int height);
void EndFrame();
// Writes the figures; framebuffer size is for the PS2 budget.
void PrintReport(std::FILE* out, int width, int height);
void SetDepthBits(int bits);  // before the window is made

}  // namespace SimsSDL::GL1
