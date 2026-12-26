#pragma once

// The part of SDL3 the client uses, for the PS2 build: there is no SDL3 there. The renderer's SDL_GPU types are kept as
// its interface to the GS backend (ps2/gs.cpp); every SDL_GPU call it makes is redirected there (GL1Macros.hpp), and
// the ones declared here are only ever named.
#include <cstdlib>

#include "SDL_keycode.h"

using Sint32 = std::int32_t;

struct SDL_GPUDevice;
struct SDL_GPUTexture;
struct SDL_GPUBuffer;
struct SDL_GPUTransferBuffer;
struct SDL_GPUSampler;
struct SDL_GPUShader;
struct SDL_GPUGraphicsPipeline;
struct SDL_GPUCommandBuffer;
struct SDL_GPURenderPass;
struct SDL_GPUCopyPass;

enum SDL_GPUTextureFormat {
    SDL_GPU_TEXTUREFORMAT_INVALID, SDL_GPU_TEXTUREFORMAT_R8_UNORM, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
    SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM_SRGB, SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT, SDL_GPU_TEXTUREFORMAT_D32_FLOAT,
};
enum SDL_GPUSampleCount { SDL_GPU_SAMPLECOUNT_1, SDL_GPU_SAMPLECOUNT_2, SDL_GPU_SAMPLECOUNT_4, SDL_GPU_SAMPLECOUNT_8 };
enum SDL_GPUShaderStage { SDL_GPU_SHADERSTAGE_VERTEX, SDL_GPU_SHADERSTAGE_FRAGMENT };
enum SDL_GPUFilter { SDL_GPU_FILTER_NEAREST, SDL_GPU_FILTER_LINEAR };
enum SDL_GPUSamplerMipmapMode { SDL_GPU_SAMPLERMIPMAPMODE_NEAREST, SDL_GPU_SAMPLERMIPMAPMODE_LINEAR };
enum SDL_GPUSamplerAddressMode {
    SDL_GPU_SAMPLERADDRESSMODE_REPEAT, SDL_GPU_SAMPLERADDRESSMODE_MIRRORED_REPEAT, SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
};
enum SDL_GPULoadOp { SDL_GPU_LOADOP_LOAD, SDL_GPU_LOADOP_CLEAR, SDL_GPU_LOADOP_DONT_CARE };
enum SDL_GPUStoreOp { SDL_GPU_STOREOP_STORE, SDL_GPU_STOREOP_DONT_CARE, SDL_GPU_STOREOP_RESOLVE };
using SDL_GPUTextureUsageFlags = Uint32;
inline constexpr SDL_GPUTextureUsageFlags SDL_GPU_TEXTUREUSAGE_SAMPLER = 1, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET = 2,
    SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET = 4;

struct SDL_FColor {
    float r, g, b, a;
};
struct SDL_Rect {
    int x, y, w, h;
};
struct SDL_GPUColorTargetInfo {
    SDL_GPUTexture* texture;
    Uint32 mip_level, layer_or_depth_plane;
    SDL_FColor clear_color;
    SDL_GPULoadOp load_op;
    SDL_GPUStoreOp store_op;
    SDL_GPUTexture* resolve_texture;
    Uint32 resolve_mip_level, resolve_layer;
    bool cycle, cycle_resolve_texture;
};
struct SDL_GPUDepthStencilTargetInfo {
    SDL_GPUTexture* texture;
    float clear_depth;
    SDL_GPULoadOp load_op;
    SDL_GPUStoreOp store_op;
    SDL_GPULoadOp stencil_load_op;
    SDL_GPUStoreOp stencil_store_op;
    bool cycle;
    Uint8 clear_stencil;
};
struct SDL_GPUTextureSamplerBinding {
    SDL_GPUTexture* texture;
    SDL_GPUSampler* sampler;
};
struct SDL_GPUTextureLocation {
    SDL_GPUTexture* texture;
    Uint32 mip_level, layer, x, y, z;
};

// Never reached: ps2/gs.cpp draws everything.
inline SDL_GPURenderPass* SDL_BeginGPURenderPass(SDL_GPUCommandBuffer*, const SDL_GPUColorTargetInfo*, Uint32,
                                                 const SDL_GPUDepthStencilTargetInfo*) { std::abort(); }
inline void SDL_EndGPURenderPass(SDL_GPURenderPass*) {}
inline void SDL_SetGPUScissor(SDL_GPURenderPass*, const SDL_Rect*) {}
inline void SDL_BindGPUGraphicsPipeline(SDL_GPURenderPass*, SDL_GPUGraphicsPipeline*) {}
inline void SDL_BindGPUFragmentSamplers(SDL_GPURenderPass*, Uint32, const SDL_GPUTextureSamplerBinding*, Uint32) {}
inline void SDL_BindGPUVertexStorageBuffers(SDL_GPURenderPass*, Uint32, SDL_GPUBuffer* const*, Uint32) {}
inline void SDL_PushGPUVertexUniformData(SDL_GPUCommandBuffer*, Uint32, const void*, Uint32) {}
inline void SDL_DrawGPUPrimitives(SDL_GPURenderPass*, Uint32, Uint32, Uint32, Uint32) {}
// The censor blocks copy the picture, which the backend does not do; the copy pass is skipped by returning null.
inline SDL_GPUCopyPass* SDL_BeginGPUCopyPass(SDL_GPUCommandBuffer*) { std::abort(); }
inline void SDL_CopyGPUTextureToTexture(SDL_GPUCopyPass*, const SDL_GPUTextureLocation*, const SDL_GPUTextureLocation*,
                                        Uint32, Uint32, Uint32, bool) {}
inline void SDL_EndGPUCopyPass(SDL_GPUCopyPass*) {}

inline const char* SDL_GetError() { return "no SDL on the PS2"; }
Uint64 SDL_GetTicks();  // ps2/client.cpp: milliseconds since start
inline SDL_Keymod SDL_GetModState() { return SDL_KMOD_NONE; }
inline void SDL_DestroyGPUDevice(SDL_GPUDevice*) {}
inline const char* SDL_GetGPUDeviceDriver(SDL_GPUDevice*) { return "gs"; }
