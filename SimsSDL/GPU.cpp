#include "SimsSDL/GPU.hpp"

#include "SimsSDL/GL1.hpp"

#include <algorithm>
#include <bit>
#include <cstdlib>
#include <cstring>
#include <filesystem>

#include "Base/File.hpp"
#include "SimsSDL/Core/BitmapAndFontDecoders.hpp"
#include "SimsSDL/Core/GeometryAndJsonPrimitives.hpp"
#include "SimsSDL/SpirvReflection.hpp"

namespace SimsSDL {

namespace {

constexpr std::size_t MaxTransferBatchBytes = 8 * 1024 * 1024;

std::size_t Aligned(std::size_t size) { return (size + 3) & ~std::size_t{3}; }

SDL_GPUCommandBuffer* Acquire(SDL_GPUDevice* device) {
    auto* command = SDL_AcquireGPUCommandBuffer(device);
    if (!command) throw SDLError("SDL_AcquireGPUCommandBuffer");
    return command;
}

SDL_GPUCopyPass* BeginCopy(SDL_GPUCommandBuffer* command) {
    auto* copy = SDL_BeginGPUCopyPass(command);
    if (!copy) throw SDLError("SDL_BeginGPUCopyPass");
    return copy;
}

}  // namespace

GPUTexture::~GPUTexture() {
    if (device_) {
        SDL_ReleaseGPUTexture(device_->Handle, Handle);
        return;
    }
    auto& stats = GL1::GetStats();
    if (GLName) {
        GL1::DeleteTexture(GLName);
        stats.Textures--;
        stats.TextureBytes -= Bytes;
    }
}

GPUBuffer::GPUBuffer(int count, std::size_t byteSize)
    : Handle(reinterpret_cast<SDL_GPUBuffer*>(this)), Count(count), ByteSize(byteSize), Cpu(byteSize) {
    auto& stats = GL1::GetStats();
    stats.Buffers++;
    stats.BufferBytes += byteSize;
    stats.PeakBufferBytes = std::max(stats.PeakBufferBytes, stats.BufferBytes);
}

GPUBuffer::~GPUBuffer() {
    if (device_) {
        SDL_ReleaseGPUBuffer(device_->Handle, Handle);
        return;
    }
    auto& stats = GL1::GetStats();
    stats.Buffers--;
    stats.BufferBytes -= ByteSize;
}

GPUContext::Layout GPUContext::ProgramLayout(Program program) {
    const auto vertex = [](const char* name) { return ShaderSpec{name, SDL_GPU_SHADERSTAGE_VERTEX}; };
    const auto fragment = [](const char* name) { return ShaderSpec{name, SDL_GPU_SHADERSTAGE_FRAGMENT}; };
    const auto layout = [&](const char* v, const char* f, bool blended, bool depthOnly = false) {
        return Layout{vertex(v), fragment(f), blended, false, depthOnly};
    };
    switch (program) {
        case Program::GroundDepth: return layout("groundDepth.vert", "depthOnly.frag", true, true);
        case Program::HeightScatter: return layout("heightScatter.vert", "depthOnly.frag", true, true);
        case Program::SpriteBatch: return layout("spriteBatch.vert", "sprite.frag", true);
        case Program::SpriteDepthBatch: return layout("spriteBatch.vert", "spriteDepth.frag", true);
        case Program::Sprite: return layout("sprite.vert", "sprite.frag", true);
        case Program::Ghost: return layout("sprite.vert", "ghost.frag", true);
        case Program::SpriteDepth: return layout("sprite.vert", "spriteDepth.frag", true);
        case Program::Censor: return layout("sprite.vert", "censor.frag", false);
        case Program::Terrain: return layout("terrain.vert", "terrain.frag", false);
        case Program::Placement: return layout("terrain.vert", "placement.frag", true);
        case Program::Surface: return layout("avatar.vert", "surface.frag", true);
        case Program::Avatar: return layout("avatar.vert", "avatar.frag", true);
        case Program::AvatarMask: return layout("avatar.vert", "avatarMask.frag", false);
        case Program::SurfaceInfoSprite: return layout("sprite.vert", "surfaceInfoSprite.frag", false);
        case Program::SurfaceInfoMesh: return layout("avatar.vert", "surfaceInfoMesh.frag", false);
        case Program::FloorDepth: return layout("avatar.vert", "floorDepth.frag", false, true);
        case Program::SpriteDepthAtlas: return layout("spriteAtlas.vert", "spriteDepthAtlas.frag", true);
    }
    throw Base::ArgumentOutOfRangeException("program");
}

GPUContext::GPUContext(const std::string& preferredDriver, bool gl1, SDL_Window* window) : gl1_(gl1) {
    if (gl1_) {
        GL1::SetActive(true);
        Sampler = GL1::SamplerHandle(true, false);
        RoofSampler = GL1::SamplerHandle(true, true);
        AnisoSampler = Sampler;
        PixelSampler = GL1::SamplerHandle(false, false);
        PixelRepeatSampler = GL1::SamplerHandle(false, true);
        return;
    }
    std::string driver = preferredDriver;
    if (const auto* env = std::getenv("SIMS_GPU_DRIVER"); driver.empty() && env) driver = env;
    auto* device = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV, false, driver.empty() ? nullptr : driver.c_str());
    if (!device) throw SDLError("SDL_CreateGPUDevice");
    device_ = std::make_shared<GPUDevice>(device);
    if (window && !SDL_ClaimWindowForGPUDevice(device, window)) throw SDLError("SDL_ClaimWindowForGPUDevice");

    for (const auto candidate : {SDL_GPU_SAMPLECOUNT_4, SDL_GPU_SAMPLECOUNT_2}) {
        if (SDL_GPUTextureSupportsSampleCount(device, ColorFormat, candidate) &&
            SDL_GPUTextureSupportsSampleCount(device, DepthFormat, candidate)) {
            PreferredSampleCount = candidate;
            break;
        }
    }

    Sampler = MakeSampler(SDL_GPU_FILTER_LINEAR, SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE);
    RoofSampler = MakeSampler(SDL_GPU_FILTER_LINEAR, SDL_GPU_SAMPLERADDRESSMODE_REPEAT,
                              SDL_GPU_SAMPLERMIPMAPMODE_LINEAR, 16.0f);
    AnisoSampler = MakeSampler(SDL_GPU_FILTER_LINEAR, SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
                               SDL_GPU_SAMPLERMIPMAPMODE_LINEAR, 16.0f);
    PixelSampler = MakeSampler(SDL_GPU_FILTER_NEAREST, SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE);
    PixelRepeatSampler = MakeSampler(SDL_GPU_FILTER_NEAREST, SDL_GPU_SAMPLERADDRESSMODE_REPEAT);
}

GPUContext::~GPUContext() {
    if (gl1_) {
        GL1::SetActive(false);
        return;
    }
    auto* device = Device();
    SDL_WaitForGPUIdle(device);
    for (const auto& [key, pipeline] : pipelines_) SDL_ReleaseGPUGraphicsPipeline(device, pipeline);
    for (const auto& [key, shader] : shaders_) SDL_ReleaseGPUShader(device, shader);
    for (auto* sampler : {Sampler, RoofSampler, AnisoSampler, PixelSampler, PixelRepeatSampler})
        SDL_ReleaseGPUSampler(device, sampler);
}

SDL_GPUSampler* GPUContext::MakeSampler(SDL_GPUFilter filter, SDL_GPUSamplerAddressMode address,
                                        SDL_GPUSamplerMipmapMode mipmapMode, float maxAnisotropy) {
    SDL_GPUSamplerCreateInfo info{};
    info.min_filter = filter;
    info.mag_filter = filter;
    info.mipmap_mode = mipmapMode;
    info.address_mode_u = address;
    info.address_mode_v = address;
    info.address_mode_w = address;
    info.max_lod = mipmapMode == SDL_GPU_SAMPLERMIPMAPMODE_LINEAR ? 1000.0f : 0.0f;
    info.enable_anisotropy = maxAnisotropy > 1.0f;
    info.max_anisotropy = maxAnisotropy;
    auto* sampler = SDL_CreateGPUSampler(Device(), &info);
    if (!sampler) throw SDLError("SDL_CreateGPUSampler");
    return sampler;
}

// SIMS_SDL_SHADERS, then Shaders/ beside the program, then the C# client's folder in the source tree.
std::string GPUContext::ShaderDirectory() {
    if (const auto* env = std::getenv("SIMS_SDL_SHADERS"); env && *env) return env;
    std::error_code ignored;
    if (const auto* base = SDL_GetBasePath()) {
        const auto beside = std::string(base) + "Shaders";
        if (std::filesystem::is_directory(beside, ignored)) return beside;
    }
#ifdef SIMS_SDL_SOURCE_SHADERS
    if (std::filesystem::is_directory(SIMS_SDL_SOURCE_SHADERS, ignored)) return SIMS_SDL_SOURCE_SHADERS;
#endif
    throw ContentError("SDL shaders are missing: copy the Shaders folder beside the program, or set SIMS_SDL_SHADERS");
}

SDL_GPUShader* GPUContext::Shader(const ShaderSpec& spec) {
    if (const auto found = shaders_.find(spec.Name); found != shaders_.end()) return found->second;
    const auto path = ShaderDirectory() + "/" + spec.Name + ".spv";
    const auto code = Base::ReadAllBytes(path);
    if (code.empty()) throw ContentError("Empty SDL shader: " + path);
    const auto reflected = SpirvReflection::Reflect(code);
    SDL_GPUShaderCreateInfo info{};
    info.code_size = code.size();
    info.code = code.data();
    info.entrypoint = "main";
    info.format = SDL_GPU_SHADERFORMAT_SPIRV;
    info.stage = static_cast<SDL_GPUShaderStage>(reflected.Stage);
    info.num_samplers = reflected.Samplers;
    info.num_storage_buffers = reflected.StorageBuffers;
    info.num_uniform_buffers = reflected.UniformBuffers;
    auto* created = SDL_CreateGPUShader(Device(), &info);
    if (!created) throw SDLError(std::string("SDL_CreateGPUShader ") + spec.Name);
    shaders_.emplace(spec.Name, created);
    return created;
}

SDL_GPUGraphicsPipeline* GPUContext::Pipeline(Program program, DepthMode depth, SDL_GPUSampleCount sampleCount) {
    if (gl1_) return GL1::PipelineHandle(program, depth);
    const auto key = std::make_tuple(program, depth, static_cast<int>(sampleCount));
    if (const auto found = pipelines_.find(key); found != pipelines_.end()) return found->second;

    const auto layout = ProgramLayout(program);
    const bool prepass = depth == DepthMode::MeshDepthPrepass || depth == DepthMode::MeshDepthBack;
    const bool masks = program == Program::AvatarMask || program == Program::SurfaceInfoSprite ||
                       program == Program::SurfaceInfoMesh;

    SDL_GPUColorTargetDescription color{};
    color.format = program == Program::AvatarMask ? MaskFormat
                   : program == Program::SurfaceInfoSprite || program == Program::SurfaceInfoMesh ? SurfaceInfoFormat
                                                                                                 : ColorFormat;
    if (prepass || depth == DepthMode::DepthReset) {
        color.blend_state.enable_color_write_mask = true;
        color.blend_state.color_write_mask = 0;
    } else {
        color.blend_state.enable_blend = layout.Blended;
        color.blend_state.src_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
        color.blend_state.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
        color.blend_state.color_blend_op = SDL_GPU_BLENDOP_ADD;
        color.blend_state.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
        color.blend_state.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
        color.blend_state.alpha_blend_op = SDL_GPU_BLENDOP_ADD;
    }
    if (layout.Multiplied && !prepass) {
        // Double modulate blend: ambient is written at half scale so lamps brighten.
        color.blend_state.src_color_blendfactor = SDL_GPU_BLENDFACTOR_DST_COLOR;
        color.blend_state.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_SRC_COLOR;
        color.blend_state.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ZERO;
        color.blend_state.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
    }

    const bool noDepth = layout.Multiplied || program == Program::Censor;
    SDL_GPUGraphicsPipelineCreateInfo info{};
    info.vertex_shader = Shader(layout.Vertex);
    info.fragment_shader = Shader(layout.Fragment);
    info.primitive_type = program == Program::HeightScatter ? SDL_GPU_PRIMITIVETYPE_POINTLIST
                                                            : SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
    info.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
    info.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
    info.multisample_state.sample_count = sampleCount;
    info.depth_stencil_state.enable_depth_test = !noDepth;
    info.depth_stencil_state.enable_depth_write =
        (depth == DepthMode::Mesh || prepass || depth == DepthMode::DepthReset) && !noDepth && !masks;
    info.depth_stencil_state.compare_op =
        depth == DepthMode::Flat || depth == DepthMode::DepthReset ? SDL_GPU_COMPAREOP_ALWAYS
        : depth == DepthMode::MeshEqual                            ? SDL_GPU_COMPAREOP_EQUAL
        : depth == DepthMode::MeshDepthBack                        ? SDL_GPU_COMPAREOP_GREATER_OR_EQUAL
                                                                   : SDL_GPU_COMPAREOP_LESS_OR_EQUAL;
    if (layout.DepthOnly) {
        info.depth_stencil_state.enable_depth_write = true;
        info.depth_stencil_state.compare_op = SDL_GPU_COMPAREOP_LESS_OR_EQUAL;
    }
    info.target_info.color_target_descriptions = layout.DepthOnly ? nullptr : &color;
    info.target_info.num_color_targets = layout.DepthOnly ? 0 : 1;
    info.target_info.depth_stencil_format = DepthFormat;
    info.target_info.has_depth_stencil_target = !noDepth;

    auto* created = SDL_CreateGPUGraphicsPipeline(Device(), &info);
    if (!created) throw SDLError("SDL_CreateGPUGraphicsPipeline " + std::to_string(static_cast<int>(program)));
    pipelines_.emplace(key, created);
    return created;
}

std::uint32_t GPUContext::CalcMipLevels(int width, int height) {
    return static_cast<std::uint32_t>(std::bit_width(static_cast<unsigned>(std::max({1, width, height}))));
}

GPUTexturePtr GPUContext::MakeTexture(int width, int height, SDL_GPUTextureFormat format, SDL_GPUTextureUsageFlags usage,
                                      std::uint32_t numLevels, SDL_GPUSampleCount sampleCount) {
    if (gl1_) {  // a render target: the window's framebuffer
        return std::make_shared<GPUTexture>(width, height, format, 0u, std::size_t{0});
    }
    SDL_GPUTextureCreateInfo info{};
    info.type = SDL_GPU_TEXTURETYPE_2D;
    info.format = format;
    info.usage = usage;
    info.width = static_cast<Uint32>(std::max(1, width));
    info.height = static_cast<Uint32>(std::max(1, height));
    info.layer_count_or_depth = 1;
    info.num_levels = std::max(1u, numLevels);
    info.sample_count = sampleCount;
    auto* texture = SDL_CreateGPUTexture(Device(), &info);
    if (!texture) throw SDLError("SDL_CreateGPUTexture");
    return std::make_shared<GPUTexture>(texture, width, height, format, device_, info.num_levels, sampleCount);
}

GPUBufferPtr GPUContext::MakeBuffer(int count, std::size_t byteSize) {
    if (gl1_) return std::make_shared<GPUBuffer>(count, byteSize);
    SDL_GPUBufferCreateInfo info{};
    info.usage = SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ;
    info.size = static_cast<Uint32>(byteSize);
    auto* buffer = SDL_CreateGPUBuffer(Device(), &info);
    if (!buffer) throw SDLError("SDL_CreateGPUBuffer");
    return std::make_shared<GPUBuffer>(buffer, count, device_, byteSize);
}

void GPUContext::Upload(
    const std::vector<std::span<const std::byte>>& chunks,
    const std::function<void(SDL_GPUCopyPass*, SDL_GPUTransferBuffer*, const std::vector<std::uint32_t>&)>& encode) {
    std::vector<std::uint32_t> offsets;
    offsets.reserve(chunks.size());
    std::size_t total = 0;
    for (const auto& chunk : chunks) {
        offsets.push_back(static_cast<std::uint32_t>(total));
        total += Aligned(chunk.size());
    }

    SDL_GPUTransferBufferCreateInfo info{};
    info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
    info.size = static_cast<Uint32>(std::max<std::size_t>(4, total));
    auto* device = Device();
    auto* transfer = SDL_CreateGPUTransferBuffer(device, &info);
    if (!transfer) throw SDLError("SDL_CreateGPUTransferBuffer");
    // SDL keeps a released buffer alive until the commands that use it are done.
    const std::unique_ptr<SDL_GPUTransferBuffer, std::function<void(SDL_GPUTransferBuffer*)>> release(
        transfer, [device](SDL_GPUTransferBuffer* buffer) { SDL_ReleaseGPUTransferBuffer(device, buffer); });

    auto* mapped = static_cast<std::byte*>(SDL_MapGPUTransferBuffer(device, transfer, false));
    if (!mapped) throw SDLError("SDL_MapGPUTransferBuffer");
    for (std::size_t i = 0; i < chunks.size(); i++)
        if (!chunks[i].empty()) std::memcpy(mapped + offsets[i], chunks[i].data(), chunks[i].size());
    SDL_UnmapGPUTransferBuffer(device, transfer);

    if (batchCommand_) {
        if (!batchCopy_) batchCopy_ = BeginCopy(batchCommand_);
        encode(batchCopy_, transfer, offsets);
        return;
    }
    auto* command = Acquire(device);
    auto* copy = BeginCopy(command);
    encode(copy, transfer, offsets);
    SDL_EndGPUCopyPass(copy);
    if (!SDL_SubmitGPUCommandBuffer(command)) throw SDLError("SDL_SubmitGPUCommandBuffer");
}

void GPUContext::UploadBufferBytes(const GPUBuffer& target, std::span<const std::byte> bytes, bool cycle) {
    if (bytes.empty()) return;
    if (gl1_) {
        std::memcpy(const_cast<GPUBuffer&>(target).Cpu.data(), bytes.data(), std::min(bytes.size(), target.Cpu.size()));
        return;
    }
    Upload({bytes}, [&](SDL_GPUCopyPass* copy, SDL_GPUTransferBuffer* transfer, const std::vector<std::uint32_t>&) {
        const SDL_GPUTransferBufferLocation source{transfer, 0};
        const SDL_GPUBufferRegion region{target.Handle, 0, static_cast<Uint32>(bytes.size())};
        SDL_UploadToGPUBuffer(copy, &source, &region, cycle);
    });
}

GPUTexturePtr GPUContext::UploadDataTexture(int width, int height, std::span<const std::uint8_t> pixels) {
    if (gl1_) {
        const auto name = GL1::CreateTexture(width, height, pixels.data());
        return std::make_shared<GPUTexture>(width, height, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, name,
                                            static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4);
    }
    auto texture = MakeTexture(width, height, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTUREUSAGE_SAMPLER);
    Upload({std::as_bytes(pixels)}, [&](SDL_GPUCopyPass* copy, SDL_GPUTransferBuffer* transfer,
                                        const std::vector<std::uint32_t>& offsets) {
        const SDL_GPUTextureTransferInfo source{transfer, offsets[0], static_cast<Uint32>(width),
                                                static_cast<Uint32>(height)};
        SDL_GPUTextureRegion region{};
        region.texture = texture->Handle;
        region.w = static_cast<Uint32>(width);
        region.h = static_cast<Uint32>(height);
        region.d = 1;
        SDL_UploadToGPUTexture(copy, &source, &region, false);
    });
    return texture;
}

std::vector<GPUTexturePtr> GPUContext::UploadTextures(const std::vector<Image>& images,
                                                      const std::vector<bool>& mipmapped) {
    std::vector<GPUTexturePtr> result;
    result.reserve(images.size());
    if (gl1_) {  // first level only: the fixed-function path samples without mipmaps
        for (const auto& image : images) {
            if (image.Depth8) {
                auto& stats = GL1::GetStats();
                stats.DepthMaps++;
                stats.DepthMapBytes += static_cast<std::uint64_t>(image.Width) * static_cast<std::uint64_t>(image.Height);
                result.push_back(std::make_shared<GPUTexture>(image.Width, image.Height, SDL_GPU_TEXTUREFORMAT_R8_UNORM,
                                                              0u, std::size_t{0}));
                result.back()->Mask = *image.Pixels;
                continue;
            }
            const auto name = GL1::CreateTexture(image.Width, image.Height, image.Pixels->data());
            result.push_back(std::make_shared<GPUTexture>(
                image.Width, image.Height, ColorFormat, name,
                static_cast<std::size_t>(image.Width) * static_cast<std::size_t>(image.Height) * 4));
            auto& mask = result.back()->Mask;
            mask.resize(static_cast<std::size_t>(image.Width) * static_cast<std::size_t>(image.Height));
            for (std::size_t i = 0; i < mask.size(); i++) mask[i] = (*image.Pixels)[i * 4 + 3];
        }
        return result;
    }

    struct Slice {
        std::size_t Texture;
        std::uint32_t MipLevel;
        int Width, Height;
    };
    std::vector<Slice> slices;
    std::vector<std::span<const std::byte>> chunks;
    std::vector<std::unique_ptr<Base::Bytes>> mips;  // alive until their batch has been copied
    std::size_t batchBytes = 0;

    const auto flush = [&] {
        if (slices.empty()) return;
        Upload(chunks, [&](SDL_GPUCopyPass* copy, SDL_GPUTransferBuffer* transfer,
                           const std::vector<std::uint32_t>& offsets) {
            for (std::size_t i = 0; i < slices.size(); i++) {
                const auto& slice = slices[i];
                const SDL_GPUTextureTransferInfo source{transfer, offsets[i], static_cast<Uint32>(slice.Width),
                                                        static_cast<Uint32>(slice.Height)};
                SDL_GPUTextureRegion region{};
                region.texture = result[slice.Texture]->Handle;
                region.mip_level = slice.MipLevel;
                region.w = static_cast<Uint32>(slice.Width);
                region.h = static_cast<Uint32>(slice.Height);
                region.d = 1;
                SDL_UploadToGPUTexture(copy, &source, &region, false);
            }
        });
        slices.clear();
        chunks.clear();
        mips.clear();
        batchBytes = 0;
    };

    for (std::size_t i = 0; i < images.size(); i++) {
        const auto& image = images[i];
        const bool wantMips =
            !image.Depth8 && i < mipmapped.size() && mipmapped[i] && (image.Width > 1 || image.Height > 1);
        const auto levels = wantMips ? CalcMipLevels(image.Width, image.Height) : 1u;
        result.push_back(MakeTexture(image.Width, image.Height,
                                     image.Depth8 ? SDL_GPU_TEXTUREFORMAT_R8_UNORM : ColorFormat,
                                     SDL_GPU_TEXTUREUSAGE_SAMPLER, levels));
        const Base::Bytes* pixels = image.Pixels;
        int width = image.Width, height = image.Height;
        for (std::uint32_t level = 0; level < levels; level++) {
            std::unique_ptr<Base::Bytes> next;
            if (level > 0) {
                next = std::make_unique<Base::Bytes>(
                    SpritePixels::DownsamplePremultipliedSrgbBox(*pixels, width, height));
                width = std::max(1, width >> 1);
                height = std::max(1, height >> 1);
                pixels = next.get();
            }
            // Flushing frees earlier levels, so it has to wait until this texture's chain no longer reads them.
            if (level == 0 && !slices.empty() && batchBytes + Aligned(pixels->size()) > MaxTransferBatchBytes) flush();
            slices.push_back({result.size() - 1, level, width, height});
            chunks.push_back(std::as_bytes(std::span(*pixels)));
            batchBytes += Aligned(pixels->size());
            if (next) mips.push_back(std::move(next));
        }
    }
    flush();
    return result;
}

void GPUContext::BatchingUploads(const std::function<void()>& body, SDL_GPUCommandBuffer* command) {
    if (gl1_) {
        body();
        return;
    }
    if (batchCommand_) {
        body();
        return;
    }
    const bool owned = !command;
    batchCommand_ = owned ? Acquire(Device()) : command;
    const auto finish = [&] {
        auto* used = batchCommand_;
        batchCommand_ = nullptr;
        if (batchCopy_) SDL_EndGPUCopyPass(batchCopy_);
        batchCopy_ = nullptr;
        if (owned) SDL_SubmitGPUCommandBuffer(used);
    };
    try {
        body();
    } catch (...) {
        finish();
        throw;
    }
    finish();
}

Base::Bytes GPUContext::ReadPixels(const GPUTexture& texture) {
    if (gl1_) return GL1::ReadFramebuffer(texture.Width, texture.Height);
    const auto size = static_cast<std::size_t>(texture.Width) * static_cast<std::size_t>(texture.Height) * 4;
    if (size == 0) return {};
    auto* device = Device();
    SDL_GPUTransferBufferCreateInfo info{};
    info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD;
    info.size = static_cast<Uint32>(size);
    auto* transfer = SDL_CreateGPUTransferBuffer(device, &info);
    if (!transfer) throw SDLError("SDL_CreateGPUTransferBuffer");
    const std::unique_ptr<SDL_GPUTransferBuffer, std::function<void(SDL_GPUTransferBuffer*)>> release(
        transfer, [device](SDL_GPUTransferBuffer* buffer) { SDL_ReleaseGPUTransferBuffer(device, buffer); });

    auto* command = Acquire(device);
    auto* copy = BeginCopy(command);
    SDL_GPUTextureRegion region{};
    region.texture = texture.Handle;
    region.w = static_cast<Uint32>(texture.Width);
    region.h = static_cast<Uint32>(texture.Height);
    region.d = 1;
    const SDL_GPUTextureTransferInfo destination{transfer, 0, static_cast<Uint32>(texture.Width),
                                                 static_cast<Uint32>(texture.Height)};
    SDL_DownloadFromGPUTexture(copy, &region, &destination);
    SDL_EndGPUCopyPass(copy);

    auto* fence = SDL_SubmitGPUCommandBufferAndAcquireFence(command);
    if (!fence) throw SDLError("SDL_SubmitGPUCommandBufferAndAcquireFence");
    SDL_WaitForGPUFences(device, true, &fence, 1);
    SDL_ReleaseGPUFence(device, fence);

    const auto* mapped = static_cast<const std::uint8_t*>(SDL_MapGPUTransferBuffer(device, transfer, false));
    if (!mapped) throw SDLError("SDL_MapGPUTransferBuffer");
    Base::Bytes result(mapped, mapped + size);
    SDL_UnmapGPUTransferBuffer(device, transfer);
    return result;
}

}  // namespace SimsSDL
