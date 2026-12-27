#pragma once

// The draw list of the interface: UIDraw (LotRenderer.cs) and the image and part records that the C# keeps in
// OriginalGameplayOverlay, which the other overlays share.
#include <memory>
#include <vector>

#include "Base/Memory.hpp"
#include "Base/Numerics.hpp"
#include "SimsSDL/Core/BitmapAndFontDecoders.hpp"
#include "SimsSDL/Core/GeometryAndJsonPrimitives.hpp"
#include "SimsSDL/UI/UITexture.hpp"

namespace SimsSDL {

// One textured quad over the lot. Rect is x, y, width, height in canvas pixels; UV the same in parts of the texture.
// The renderer keeps the texture's upload while draws name it, so make textures once, not every frame.
struct UIDraw {
    std::shared_ptr<UITexture> Texture;
    Base::Vector4 Rect;
    Base::Vector4 UV{0, 0, 1, 1};
    float Opacity = 1;
};

// A texture and its size on the logical canvas.
struct UIImage {
    std::shared_ptr<UITexture> Texture;
    CGSize Size;
};

// An image placed on the logical canvas.
struct UIPart {
    UIImage Image;
    CGRect Rect;
    Base::Vector4 UV{0, 0, 1, 1};
    float Opacity = 1;
};

// OriginalGameplayOverlay.CreateImage: from straight-alpha pixels. Throws ContentError for an empty size.
UIImage CreateImage(int width, int height, Base::Bytes pixels, bool magenta = false, bool blue = false,
                    bool decontaminateEdges = false);
UIImage CreateImage(const SimsBitmapFont::HiDpiRaster& raster);
// From a game's BMP or TGA file: where the disc holds it as the GS draws it (the PS2's, key colours already clear), that,
// else as CreateImage makes it of the decoded pixels.
UIImage DecodeImage(Base::Bytes file, bool magenta = true, bool blue = false);
UIImage DecodeTarga(Base::Bytes file);

// A rectangle of the logical canvas in canvas pixels.
Base::Vector4 ScaledRect(const CGRect& rect, float scale);
void Append(std::vector<UIDraw>& draws, const UIPart& part, float scale);
void Append(std::vector<UIDraw>& draws, const std::vector<UIPart>& parts, float scale);

}  // namespace SimsSDL
