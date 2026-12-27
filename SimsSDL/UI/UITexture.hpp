#pragma once

// UITexture.cs: pixels kept on the CPU, uploaded to the GPU when drawn or when Version changes.
#include <algorithm>
#include <cstdint>
#include <memory>

#include "Base/Memory.hpp"

namespace SimsSDL {

struct UIRegion {
    int X = 0, Y = 0, Width = 0, Height = 0;

    static UIRegion Make2D(int x, int y, int width, int height) { return {x, y, width, height}; }
};

// Premultiplied sRGB RGBA. Draw lists share textures, so hold them in a shared_ptr.
class UITexture {
public:
    UITexture(int width, int height);
    UITexture(int width, int height, Base::Bytes pixels);
    // A picture as the GS draws it (Base/GsImage.hpp), uploaded as it is. Pixels() decodes it, which nothing on the PS2
    // needs. Throws ContentError when the bytes are not one.
    explicit UITexture(std::shared_ptr<const Base::Bytes> picture);
    // The picture to upload; null for one made of pixels. It waits deflated, as pixels do (see Pack), and is inflated here.
    std::shared_ptr<const Base::Bytes> Native() const;

    int Width() const { return width_; }
    int Height() const { return height_; }
    const Base::Bytes& Pixels() const { Unpack(); return pixels_; }
    Base::Bytes& Pixels() { Unpack(); return pixels_; }
    int Version() const { return version_; }
    // The renderer calls this once the pixels are on the GPU: the CPU copy is as large as the texture. A released texture
    // cannot be uploaded again, so the renderer keeps its GPU copy for as long as anything else holds the texture.
    void ReleasePixels() {
        Base::Bytes().swap(pixels_);
        Base::Bytes().swap(packed_);
        native_.reset();
        nativeSize_ = 0;
        released_ = true;
    }
    bool PixelsReleased() const { return released_; }

    // Copies rows of `region` from `bytes`; stops at the first row that does not fit either side.
    void Replace(UIRegion region, int mipmapLevel, Base::ByteSpan bytes, int bytesPerRow);

private:
    // A picture waits for its upload compressed: as palette indices when it has up to 256 colours (a small part of the
    // size), else as it is. Much of the interface is loaded long before it is drawn, if it ever is, and of a catalog page's
    // previews only those pointed at are drawn.
    void Pack();
    void Unpack() const;

    int width_;
    int height_;
    mutable Base::Bytes pixels_;
    mutable Base::Bytes packed_;
    mutable std::shared_ptr<const Base::Bytes> native_;
    mutable std::size_t nativeSize_ = 0;  // of the picture that packed_ holds deflated; 0 when it holds pixels
    int version_ = 0;
    bool released_ = false;
    mutable bool packedRgba_ = false;  // packed_ is the pixels themselves, deflated
};

class UITextureDescriptor {
public:
    enum class PixelFormat { Rgba8UnormSrgb };
    enum class StorageModeKind { Shared };
    enum class UsageKind { None = 0, ShaderRead = 1 };

    int Width() const { return width_; }
    int Height() const { return height_; }
    PixelFormat Format() const { return format_; }
    StorageModeKind StorageMode = StorageModeKind::Shared;
    UsageKind Usage = UsageKind::ShaderRead;

    static UITextureDescriptor Texture2DDescriptor(PixelFormat pixelFormat, int width, int height, bool mipmapped) {
        static_cast<void>(mipmapped);
        return {pixelFormat, width, height};
    }

private:
    UITextureDescriptor(PixelFormat format, int width, int height) : width_(width), height_(height), format_(format) {}

    int width_;
    int height_;
    PixelFormat format_;
};

struct UIDevice {
    // Null for an empty size.
    std::shared_ptr<UITexture> MakeTexture(const UITextureDescriptor& descriptor) const {
        if (descriptor.Width() <= 0 || descriptor.Height() <= 0) return nullptr;
        return std::make_shared<UITexture>(descriptor.Width(), descriptor.Height());
    }
};

}  // namespace SimsSDL
