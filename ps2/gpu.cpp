// GPU.cpp for the PS2: what LotRenderer asks of GPUContext, with no SDL_GPU device. Textures go to the GS backend
// (ps2/gs.cpp, behind SimsSDL/GL1.hpp) and vertex buffers stay in memory, as in the desktop client's --gl1.
#include <algorithm>
#include <bit>
#include <cstring>

#include "SimsSDL/GL1.hpp"
#include "SimsSDL/GPU.hpp"

namespace SimsSDL {

GPUTexture::~GPUTexture() {
    if (GLName) GL1::DeleteTexture(GLName);
}

GPUBuffer::GPUBuffer(int count, std::size_t byteSize)
    : Handle(reinterpret_cast<SDL_GPUBuffer*>(this)), Count(count), ByteSize(byteSize), Cpu(byteSize) {
    auto& stats = GL1::GetStats();
    stats.Buffers++;
    stats.BufferBytes += byteSize;
    stats.PeakBufferBytes = std::max(stats.PeakBufferBytes, stats.BufferBytes);
}

GPUBuffer::~GPUBuffer() {
    auto& stats = GL1::GetStats();
    stats.Buffers--;
    stats.BufferBytes -= ByteSize;
}

// Only Blended is read by the backend.
GPUContext::Layout GPUContext::ProgramLayout(Program program) {
    const bool opaque = program == Program::Censor || program == Program::Terrain || program == Program::AvatarMask ||
                        program == Program::SurfaceInfoSprite || program == Program::SurfaceInfoMesh ||
                        program == Program::FloorDepth;
    return {{}, {}, !opaque, false, false};
}

GPUContext::GPUContext(const std::string&, bool) : gl1_(true) {
    GL1::SetActive(true);
    Sampler = GL1::SamplerHandle(true, false);
    RoofSampler = GL1::SamplerHandle(true, true);
    AnisoSampler = Sampler;
    PixelSampler = GL1::SamplerHandle(false, false);
    PixelRepeatSampler = GL1::SamplerHandle(false, true);
}

GPUContext::~GPUContext() { GL1::SetActive(false); }

SDL_GPUGraphicsPipeline* GPUContext::Pipeline(Program program, DepthMode depth, SDL_GPUSampleCount) {
    return GL1::PipelineHandle(program, depth);
}

std::uint32_t GPUContext::CalcMipLevels(int width, int height) {
    return static_cast<std::uint32_t>(std::bit_width(static_cast<unsigned>(std::max({1, width, height}))));
}

GPUTexturePtr GPUContext::MakeTexture(int width, int height, SDL_GPUTextureFormat format, SDL_GPUTextureUsageFlags,
                                      std::uint32_t, SDL_GPUSampleCount) {
    return std::make_shared<GPUTexture>(width, height, format, 0u, std::size_t{0});  // a render target: the screen
}

GPUBufferPtr GPUContext::MakeBuffer(int count, std::size_t byteSize) { return std::make_shared<GPUBuffer>(count, byteSize); }

void GPUContext::UploadBufferBytes(const GPUBuffer& target, std::span<const std::byte> bytes, bool) {
    target.Bounds.clear();
    if (!bytes.empty())
        std::memcpy(const_cast<GPUBuffer&>(target).Cpu.data(), bytes.data(), std::min(bytes.size(), target.Cpu.size()));
}

GPUTexturePtr GPUContext::UploadDataTexture(int width, int height, std::span<const std::uint8_t> pixels) {
    const auto name = GL1::CreateTexture(width, height, pixels.data());
    return std::make_shared<GPUTexture>(width, height, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, name, std::size_t{0});
}

std::vector<GPUTexturePtr> GPUContext::UploadTextures(const std::vector<Image>& images, const std::vector<bool>&) {
    std::vector<GPUTexturePtr> result;
    result.reserve(images.size());
    for (const auto& image : images) {
        if (image.Depth8) {
            result.push_back(std::make_shared<GPUTexture>(image.Width, image.Height, SDL_GPU_TEXTUREFORMAT_R8_UNORM, 0u,
                                                          std::size_t{0}));
            result.back()->Mask = *image.Pixels;
            auto& stats = GL1::GetStats();
            stats.DepthMaps++;
            stats.DepthMapBytes += image.Pixels->size();
            continue;
        }
        const auto name = image.Native ? GL1::CreateNativeTexture(image.Native)
                          : image.Palette ? GL1::CreateIndexedTexture(image.Width, image.Height, image.Pixels->data(),
                                                                    image.Palette->data(),
                                                                    static_cast<int>(image.Palette->size() / 3))
                                        : GL1::CreateTexture(image.Width, image.Height, image.Pixels->data());
        result.push_back(std::make_shared<GPUTexture>(image.Width, image.Height, ColorFormat, name, std::size_t{0}));
    }
    return result;
}

void GPUContext::BatchingUploads(const std::function<void()>& body, SDL_GPUCommandBuffer*) { body(); }

Base::Bytes GPUContext::ReadPixels(const GPUTexture& texture) {
    return GL1::ReadFramebuffer(texture.Width, texture.Height);
}

}  // namespace SimsSDL
