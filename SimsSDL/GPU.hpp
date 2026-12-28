#pragma once

// GPU.cs: the SDL_GPU device, textures, buffers, shaders, pipelines and uploads. Not ported: shader hot reload,
// plugin pipelines, pipeline pre-warming, the Direct3D and Metal paths and the upload transfer buffer pool.
#include <deque>
#include <algorithm>
#include <SDL3/SDL.h>

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <span>
#include <string>
#include <tuple>
#include <unordered_map>
#include <vector>

#include "Base/Exceptions.hpp"
#include "Base/Memory.hpp"
#include "Base/Numerics.hpp"

namespace SimsSDL {

class SDLError : public Base::Exception {
public:
    explicit SDLError(const std::string& context) : Base::Exception(context + ": " + SDL_GetError()) {}
};

struct Quad {
    Base::Vector4 Rect;
    Base::Vector4 CanvasPadding;
    Base::Vector4 UvRect{0, 0, 1, 1};
    Base::Vector4 DepthInterval;
    Base::Vector4 Tint{1, 1, 1, 1};

    Quad() = default;
    Quad(Base::Vector4 rect, Base::Vector2 canvas, bool flip = false, float opacity = 1.0f)
        : Rect(rect), CanvasPadding{canvas.X, canvas.Y, flip ? 1.0f : 0.0f, opacity} {}
};

struct TerrainVertex {
    Base::Vector2 Position;
    // x: grass blade/wear state [0..1] (terrain.frag); y: ground depth (groundDepth.vert).
    Base::Vector2 Grass;
    // Normalized sRGB Color/Dark ramp endpoints interpolated in sRGB before toLinear in terrain.frag.
    Base::Vector4 Color;
    Base::Vector4 Dark;
};

struct AvatarVertex {
    Base::Vector4 Position;
    Base::Vector2 Uv;
    Base::Vector2 Padding;
    Base::Vector4 Normal;
};

// How an element of a storage buffer is kept: as it is, except on the PS2, whose drawing code (ps2/gs.cpp,
// ps2/vu1_avatar.vsm) reads little of a vertex.
template <class T>
struct Stored {
    using Type = T;
};
#ifdef _EE
struct PackedTerrainVertex {
    float Position[2];
    std::uint8_t Color[4];
    static PackedTerrainVertex From(const TerrainVertex& v) {
        const auto byte = [](float c) { return static_cast<std::uint8_t>(std::clamp(c, 0.0f, 1.0f) * 255.0f + 0.5f); };
        return {{v.Position.X, v.Position.Y}, {byte(v.Color.X), byte(v.Color.Y), byte(v.Color.Z), byte(v.Color.W)}};
    }
};
struct PackedAvatarVertex {
    float Position[4], Uv[2], Padding[2];  // two quadwords, for VU1
    static PackedAvatarVertex From(const AvatarVertex& v) {
        return {{v.Position.X, v.Position.Y, v.Position.Z, v.Position.W}, {v.Uv.X, v.Uv.Y}, {v.Padding.X, v.Padding.Y}};
    }
};
template <>
struct Stored<TerrainVertex> {
    using Type = PackedTerrainVertex;
};
template <>
struct Stored<AvatarVertex> {
    using Type = PackedAvatarVertex;
};
#endif

struct SpriteBatchVertex {
    Base::Vector4 Rect;
    Base::Vector4 UvRect;
    Base::Vector4 Tint;
    Base::Vector4 Params;  // flip, opacity, UI threshold, anti-alias
};

class GPUDevice {
public:
    explicit GPUDevice(SDL_GPUDevice* handle) : Handle(handle) {}
    ~GPUDevice() { SDL_DestroyGPUDevice(Handle); }
    GPUDevice(const GPUDevice&) = delete;
    GPUDevice& operator=(const GPUDevice&) = delete;
    SDL_GPUDevice* const Handle;
};

// Textures and buffers hold the device, so it outlives them.
// A corner of a depth sprite's depth mesh (GL1.cpp): where it is in the colour texture, and its depth map value.
struct DepthVertex {
    float S, T, Depth;
};

class GPUTexture {
public:
    // Built from this colour texture and a depth map the first time the pair is drawn.
    mutable std::vector<DepthVertex> DepthMesh;
    mutable const GPUTexture* DepthMeshSource = nullptr;
    GPUTexture(SDL_GPUTexture* handle, int width, int height, SDL_GPUTextureFormat format,
               std::shared_ptr<GPUDevice> device, std::uint32_t numLevels, SDL_GPUSampleCount sampleCount)
        : Handle(handle), Width(width), Height(height), Format(format), NumLevels(numLevels), SampleCount(sampleCount),
          device_(std::move(device)) {}
    // The GL1 backend (GL1.hpp): Handle is this object, and GLName the texture (0 for a render target or a depth map).
    GPUTexture(int width, int height, SDL_GPUTextureFormat format, std::uint32_t glName, std::size_t bytes)
        : Handle(reinterpret_cast<SDL_GPUTexture*>(this)), Width(width), Height(height), Format(format), NumLevels(1),
          SampleCount(SDL_GPU_SAMPLECOUNT_1), GLName(glName), Bytes(bytes) {}
    ~GPUTexture();
    GPUTexture(const GPUTexture&) = delete;
    GPUTexture& operator=(const GPUTexture&) = delete;

    SDL_GPUTexture* const Handle;
    const int Width, Height;
    const SDL_GPUTextureFormat Format;
    const std::uint32_t NumLevels;
    const SDL_GPUSampleCount SampleCount;
    std::uint32_t GLName = 0;
    std::size_t Bytes = 0;
    mutable std::uint8_t GLParams = 0xFF;  // GL1: the sampler state last set on the texture
    // GL1: the alpha of a colour texture, or the values of a depth map, kept for writing sprite depth.
    std::vector<std::uint8_t> Mask;

private:
    std::shared_ptr<GPUDevice> device_;
};

class GPUBuffer {
public:
    GPUBuffer(SDL_GPUBuffer* handle, int count, std::shared_ptr<GPUDevice> device, std::size_t byteSize)
        : Handle(handle), Count(count), ByteSize(byteSize), device_(std::move(device)) {}
    // The GL1 backend: the vertices stay in memory, and Handle is this object.
    GPUBuffer(int count, std::size_t byteSize);
    ~GPUBuffer();
    GPUBuffer(const GPUBuffer&) = delete;
    GPUBuffer& operator=(const GPUBuffer&) = delete;

    SDL_GPUBuffer* const Handle;
    const int Count;
    const std::size_t ByteSize;
    std::vector<std::byte> Cpu;  // GL1 only
    mutable std::vector<float> Bounds;  // PS2 only: a box for each block of terrain vertices, made at the first draw
    std::vector<std::uint16_t> Indices;  // PS2 only: terrain whose corners name points of Cpu; Count counts these

private:
    std::shared_ptr<GPUDevice> device_;
};

using GPUTexturePtr = std::shared_ptr<GPUTexture>;
using GPUBufferPtr = std::shared_ptr<GPUBuffer>;

class GPUContext {
public:
    enum class DepthMode { Flat, Mesh, MeshEdge, MeshDepthPrepass, MeshDepthBack, MeshEqual, DepthReset };

    enum class Program {
        Sprite, SpriteBatch, SpriteDepthBatch, Ghost, SpriteDepth, Terrain, Placement, Surface, Avatar, GroundDepth,
        HeightScatter, AvatarMask, Censor, SurfaceInfoSprite, SurfaceInfoMesh, FloorDepth, SpriteDepthAtlas,
    };

    static constexpr SDL_GPUTextureFormat ColorFormat = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM_SRGB;
    static constexpr SDL_GPUTextureFormat LiftFormat = SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT;
    static constexpr SDL_GPUTextureFormat DepthFormat = SDL_GPU_TEXTUREFORMAT_D32_FLOAT;
    static constexpr SDL_GPUTextureFormat MaskFormat = SDL_GPU_TEXTUREFORMAT_R8_UNORM;
    static constexpr SDL_GPUTextureFormat SurfaceInfoFormat = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;

    struct ShaderSpec {
        const char* Name;
        SDL_GPUShaderStage Stage;
    };
    struct Layout {
        ShaderSpec Vertex, Fragment;
        bool Blended, Multiplied, DepthOnly;
    };
    static Layout ProgramLayout(Program program);

    struct Image {
        int Width = 0, Height = 0;
        bool Depth8 = false;
        const Base::Bytes* Pixels = nullptr;
        const Base::Bytes* Palette = nullptr;  // PS2: Pixels are indices into these R, G, B
        std::shared_ptr<const Base::Bytes> Native{};  // PS2: a Base/GsImage.hpp picture, in place of Pixels
    };

    // gl1: no SDL_GPU device; textures go to OpenGL 1.1 and the vertex buffers stay in memory (GL1.hpp).
    // A window given here is claimed before any GPU resource is made, which some backends require.
    explicit GPUContext(const std::string& preferredDriver = {}, bool gl1 = false, SDL_Window* window = nullptr);
    ~GPUContext();
    GPUContext(const GPUContext&) = delete;
    GPUContext& operator=(const GPUContext&) = delete;

    SDL_GPUDevice* Device() const { return device_ ? device_->Handle : nullptr; }
    bool IsGL1() const { return gl1_; }
    std::string DriverName() const { return gl1_ ? "gl1" : SDL_GetGPUDeviceDriver(Device()); }
    SDL_GPUSampleCount PreferredSampleCount = SDL_GPU_SAMPLECOUNT_1;
    SDL_GPUSampler* Sampler = nullptr;
    SDL_GPUSampler* RoofSampler = nullptr;
    SDL_GPUSampler* AnisoSampler = nullptr;
    SDL_GPUSampler* PixelSampler = nullptr;
    SDL_GPUSampler* PixelRepeatSampler = nullptr;

    static std::string ShaderDirectory();

    SDL_GPUGraphicsPipeline* Pipeline(Program program, DepthMode depth,
                                      SDL_GPUSampleCount sampleCount = SDL_GPU_SAMPLECOUNT_1);
    SDL_GPUGraphicsPipeline* SpriteDepthPipeline() { return Pipeline(Program::SpriteDepth, DepthMode::Mesh); }
    SDL_GPUGraphicsPipeline* SpriteDepthEdgePipeline() { return Pipeline(Program::SpriteDepth, DepthMode::MeshEdge); }

    static std::uint32_t CalcMipLevels(int width, int height);
    GPUTexturePtr MakeTexture(int width, int height, SDL_GPUTextureFormat format, SDL_GPUTextureUsageFlags usage,
                              std::uint32_t numLevels = 1, SDL_GPUSampleCount sampleCount = SDL_GPU_SAMPLECOUNT_1);
    GPUTexturePtr UploadDataTexture(int width, int height, std::span<const std::uint8_t> pixels);
    std::vector<GPUTexturePtr> UploadTextures(const std::vector<Image>& images, const std::vector<bool>& mipmapped = {});

    // An element as a buffer keeps it. A caller that converts as it goes holds no second, larger array of them.
    template <class T>
    static typename Stored<T>::Type Kept(const T& element) {
        if constexpr (std::is_same_v<typename Stored<T>::Type, T>)
            return element;
        else
            return Stored<T>::Type::From(element);
    }

    // Indexed ground to be written where it is: the PS2's, which is drawn from main memory. `last` is written over if
    // nothing else holds it and it has the corners and room for the points.
    GPUBufferPtr MakeIndexedTerrainInPlace(int corners, std::size_t points, GPUBufferPtr last) {
        const std::size_t size = sizeof(Stored<TerrainVertex>::Type);
        if (!last || last.use_count() != 1 || last->Count != corners || last->ByteSize < points * size) {
            last = nullptr;
            // A little to spare: a foundation laid or moved adds points.
            last = MakeBuffer(corners, (points + points / 16) * size);
        }
        last->Indices.resize(static_cast<std::size_t>(corners));
        last->Bounds.clear();
        return last;
    }

    // Null for no elements.
    template <class T>
    GPUBufferPtr MakeStorageBuffer(const std::vector<T>& elements) {
        if (elements.empty()) return nullptr;
        auto buffer = MakeBuffer(static_cast<int>(elements.size()), elements.size() * sizeof(typename Stored<T>::Type));
        UploadIntoBuffer(*buffer, std::span<const T>(elements));
        return buffer;
    }
    template <class T>
    GPUBufferPtr MakeStorageBufferCapacity(int capacity) {
        if (capacity <= 0) throw Base::ArgumentOutOfRangeException("capacity");
        return MakeBuffer(capacity, static_cast<std::size_t>(capacity) * sizeof(typename Stored<T>::Type));
    }
    template <class T>
    void UploadIntoBuffer(const GPUBuffer& target, std::span<const T> elements) {
        if (elements.empty()) return;
        using Kept = typename Stored<T>::Type;
        if (elements.size() * sizeof(Kept) > target.ByteSize) throw Base::ArgumentOutOfRangeException("Upload exceeds buffer size");
        if constexpr (std::is_same_v<Kept, T>) {
            UploadBufferBytes(target, std::as_bytes(elements), false);
        } else {
            std::vector<Kept> kept;
            kept.reserve(elements.size());
            for (const T& element : elements) kept.push_back(Kept::From(element));
            UploadBufferBytes(target, std::as_bytes(std::span(kept)), false);
        }
    }

    // Uploads made inside `body` share one copy pass on `command`, or on a command buffer of their own.
    void BatchingUploads(const std::function<void()>& body, SDL_GPUCommandBuffer* command = nullptr);

    Base::Bytes ReadPixels(const GPUTexture& texture);

private:
    GPUBufferPtr MakeBuffer(int count, std::size_t byteSize);
    SDL_GPUSampler* MakeSampler(SDL_GPUFilter filter, SDL_GPUSamplerAddressMode address,
                                SDL_GPUSamplerMipmapMode mipmapMode = SDL_GPU_SAMPLERMIPMAPMODE_NEAREST,
                                float maxAnisotropy = 1.0f);
    SDL_GPUShader* Shader(const ShaderSpec& spec);
    void UploadBufferBytes(const GPUBuffer& target, std::span<const std::byte> bytes, bool cycle);
    // Copies `chunks` into a transfer buffer and records the copies `encode` asks for.
    void Upload(const std::vector<std::span<const std::byte>>& chunks,
                const std::function<void(SDL_GPUCopyPass*, SDL_GPUTransferBuffer*, const std::vector<std::uint32_t>&)>& encode);

    bool gl1_ = false;
    std::shared_ptr<GPUDevice> device_;
    std::unordered_map<std::string, SDL_GPUShader*> shaders_;
    std::map<std::tuple<Program, DepthMode, int>, SDL_GPUGraphicsPipeline*> pipelines_;
    SDL_GPUCommandBuffer* batchCommand_ = nullptr;
    SDL_GPUCopyPass* batchCopy_ = nullptr;
};

}  // namespace SimsSDL
