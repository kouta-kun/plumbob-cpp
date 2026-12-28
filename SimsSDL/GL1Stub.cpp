// Stands in for GL1.cpp where there is no desktop OpenGL (PLUMBOB_GL1=OFF).
#include <memory>
#include <stdexcept>

#include "SimsSDL/GL1.hpp"

namespace SimsSDL::GL1 {
namespace {
[[noreturn]] void Unavailable() { throw std::runtime_error("This build has no GL1 renderer."); }
}  // namespace

bool Active() { return false; }
void SetActive(bool active) { if (active) Unavailable(); }
SDL_GPUGraphicsPipeline* PipelineHandle(GPUContext::Program, GPUContext::DepthMode) { Unavailable(); }
SDL_GPUSampler* SamplerHandle(bool, bool) { Unavailable(); }
std::uint32_t CreateTexture(int, int, const std::uint8_t*) { Unavailable(); }
std::uint32_t CreateIndexedTexture(int, int, const std::uint8_t*, const std::uint8_t*, int) { Unavailable(); }
std::uint32_t CreateNativeTexture(std::shared_ptr<const Base::Bytes>) { Unavailable(); }
void DeleteTexture(std::uint32_t) {}
Base::Bytes ReadFramebuffer(int, int) { Unavailable(); }
SDL_GPURenderPass* BeginPass(const SDL_GPUColorTargetInfo*, Uint32, const SDL_GPUDepthStencilTargetInfo*) { Unavailable(); }
void EndPass(SDL_GPURenderPass*) {}
void SetScissor(SDL_GPURenderPass*, const SDL_Rect*) {}
void BindPipeline(SDL_GPURenderPass*, SDL_GPUGraphicsPipeline*) {}
void BindSamplers(SDL_GPURenderPass*, const SDL_GPUTextureSamplerBinding*, Uint32) {}
void BindStorage(SDL_GPURenderPass*, SDL_GPUBuffer* const*, Uint32) {}
void PushUniform(const void*, Uint32) {}
void Draw(SDL_GPURenderPass*, Uint32) {}
Stats& GetStats() { static Stats stats; return stats; }
void BeginFrame() {}
void DrawCursor(float, float, int, int) {}
void EndFrame() {}
void PrintReport(std::FILE*, int, int) {}
void SetDepthBits(int) {}
}  // namespace SimsSDL::GL1
