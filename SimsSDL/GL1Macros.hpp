#pragma once

// Included last by the LotRenderer files: sends their SDL_GPU render-pass calls to the fixed-function backend when it
// is active (GL1.hpp), and to SDL_GPU otherwise.
#include "SimsSDL/GL1.hpp"

namespace SimsSDL::GL1Calls {

inline SDL_GPURenderPass* Begin(SDL_GPUCommandBuffer* command, const SDL_GPUColorTargetInfo* colors, Uint32 count,
                                const SDL_GPUDepthStencilTargetInfo* depth) {
    return GL1::Active() ? GL1::BeginPass(colors, count, depth) : SDL_BeginGPURenderPass(command, colors, count, depth);
}
inline void End(SDL_GPURenderPass* pass) {
    if (GL1::Active())
        GL1::EndPass(pass);
    else
        SDL_EndGPURenderPass(pass);
}
inline void Scissor(SDL_GPURenderPass* pass, const SDL_Rect* rect) {
    if (GL1::Active())
        GL1::SetScissor(pass, rect);
    else
        SDL_SetGPUScissor(pass, rect);
}
inline void Pipeline(SDL_GPURenderPass* pass, SDL_GPUGraphicsPipeline* pipeline) {
    if (GL1::Active())
        GL1::BindPipeline(pass, pipeline);
    else
        SDL_BindGPUGraphicsPipeline(pass, pipeline);
}
inline void Samplers(SDL_GPURenderPass* pass, Uint32 first, const SDL_GPUTextureSamplerBinding* bindings, Uint32 count) {
    if (GL1::Active())
        GL1::BindSamplers(pass, bindings, count);
    else
        SDL_BindGPUFragmentSamplers(pass, first, bindings, count);
}
inline void Storage(SDL_GPURenderPass* pass, Uint32 first, SDL_GPUBuffer* const* buffers, Uint32 count) {
    if (GL1::Active())
        GL1::BindStorage(pass, buffers, count);
    else
        SDL_BindGPUVertexStorageBuffers(pass, first, buffers, count);
}
inline void Uniform(SDL_GPUCommandBuffer* command, Uint32 slot, const void* data, Uint32 size) {
    if (GL1::Active())
        GL1::PushUniform(data, size);
    else
        SDL_PushGPUVertexUniformData(command, slot, data, size);
}
inline void Draw(SDL_GPURenderPass* pass, Uint32 vertices, Uint32 instances, Uint32 firstVertex, Uint32 firstInstance) {
    if (GL1::Active())
        GL1::Draw(pass, vertices);
    else
        SDL_DrawGPUPrimitives(pass, vertices, instances, firstVertex, firstInstance);
}

}  // namespace SimsSDL::GL1Calls

#define SDL_BeginGPURenderPass(...) ::SimsSDL::GL1Calls::Begin(__VA_ARGS__)
#define SDL_EndGPURenderPass(...) ::SimsSDL::GL1Calls::End(__VA_ARGS__)
#define SDL_SetGPUScissor(...) ::SimsSDL::GL1Calls::Scissor(__VA_ARGS__)
#define SDL_BindGPUGraphicsPipeline(...) ::SimsSDL::GL1Calls::Pipeline(__VA_ARGS__)
#define SDL_BindGPUFragmentSamplers(...) ::SimsSDL::GL1Calls::Samplers(__VA_ARGS__)
#define SDL_BindGPUVertexStorageBuffers(...) ::SimsSDL::GL1Calls::Storage(__VA_ARGS__)
#define SDL_PushGPUVertexUniformData(...) ::SimsSDL::GL1Calls::Uniform(__VA_ARGS__)
#define SDL_DrawGPUPrimitives(...) ::SimsSDL::GL1Calls::Draw(__VA_ARGS__)
