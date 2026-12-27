// Pictures as the PS2's Graphics Synthesizer draws them: 4 or 8 bit indices and a palette, laid out so that a file
// read into memory is a texture with nothing done to it. ps2/make_iso.py puts the game's pictures on the disc this way
// (tools/index), and ps2/gs.cpp makes the same of the pictures the game itself draws.
//
// The layout, little endian: "GSI1"; the picture's width and height (2 bytes each); the width the indices are padded to
// (2); bits an index, 4 or 8 (1); 0 (1); colours used (2); 0 (2). Then the palette, 16 or 256 entries of R, G, B,
// alpha with straight colour and alpha up to 0x80, the 256 in the order the GS reads them; then the indices, rows
// padded to 32 (4 bit, the left pixel in the low half) or 16 pixels, the whole a multiple of 16 bytes. Every part
// starts on a multiple of 16, as DMA needs of a buffer that does.
//
// The byte at 11 says what has been done to the picture. Keyed: its key colours are already clear, so it is drawn as it
// is; what reads it back as pixels gets magenta where it is clear, as the file it was made from had. Cropped: it is a
// box cut from a larger picture, and after the indices are 4 times 2 bytes, the box's left and top and the picture's
// width and height.
#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <vector>

#include "Base/Memory.hpp"

namespace Base::GsImage {

constexpr std::size_t HeaderSize = 16;
constexpr int MaxSide = 1024;  // the GS takes no larger
constexpr std::uint8_t Keyed = 1, Cropped = 2;

// The order a 256 entry palette is read in.
constexpr int Swizzled(int i) { return (i & 0xE7) | ((i & 0x08) << 1) | ((i & 0x10) >> 1); }

struct View {
    int Width = 0, Height = 0;  // of the picture
    int Stored = 0;             // the padded width
    int Colours = 0;
    bool Narrow = false;  // 4 bit
    std::uint8_t Flags = 0;
    int Left = 0, Top = 0, FullWidth = 0, FullHeight = 0;  // of a cropped picture; else the picture itself
    const std::uint8_t* Palette = nullptr;
    const std::uint8_t* Indices = nullptr;

    std::size_t IndexBytes() const {
        const auto pixels = static_cast<std::size_t>(Stored) * static_cast<std::size_t>(Height);
        return Narrow ? pixels / 2 : pixels;
    }
    int IndexAt(int x, int y) const {
        const auto at = static_cast<std::size_t>(y) * Stored + x;
        if (!Narrow) return Indices[at];
        const auto byte = Indices[at / 2];
        return x & 1 ? byte >> 4 : byte & 15;
    }
    // The palette entry an index names, as R | G << 8 | B << 16 | A << 24.
    std::uint32_t Colour(int index) const {
        std::uint32_t colour;
        std::memcpy(&colour, Palette + 4 * (Narrow ? index : Swizzled(index)), 4);
        return colour;
    }
};

inline bool Is(const std::uint8_t* data, std::size_t size) { return size >= HeaderSize && !std::memcmp(data, "GSI1", 4); }
inline bool Is(const Bytes& data) { return Is(data.data(), data.size()); }

// Nothing when the bytes are not a whole picture.
inline std::optional<View> Read(const std::uint8_t* data, std::size_t size) {
    if (!Is(data, size)) return std::nullopt;
    const auto word = [&](int at) { return data[at] | (data[at + 1] << 8); };
    View view;
    view.Width = word(4);
    view.Height = word(6);
    view.Stored = word(8);
    view.Colours = word(12);
    view.Narrow = data[10] == 4;
    if ((data[10] != 4 && data[10] != 8) || view.Width < 1 || view.Height < 1 || view.Stored < view.Width ||
        view.Stored > MaxSide || view.Height > MaxSide || view.Stored % (view.Narrow ? 32 : 16) ||
        view.Colours < 1 || view.Colours > (view.Narrow ? 16 : 256))
        return std::nullopt;
    const std::size_t palette = view.Narrow ? 64 : 1024;
    view.Palette = data + HeaderSize;
    view.Indices = view.Palette + palette;
    view.Flags = data[11];
    view.FullWidth = view.Width;
    view.FullHeight = view.Height;
    std::size_t end = HeaderSize + palette + ((view.IndexBytes() + 15) & ~std::size_t{15});
    if (view.Flags & Cropped) {
        if (size < end + 16) return std::nullopt;
        view.Left = word(static_cast<int>(end));
        view.Top = word(static_cast<int>(end) + 2);
        view.FullWidth = word(static_cast<int>(end) + 4);
        view.FullHeight = word(static_cast<int>(end) + 6);
        end += 16;
    }
    if (size < end) return std::nullopt;
    return view;
}
inline std::optional<View> Read(const Bytes& data) { return Read(data.data(), data.size()); }

// A picture of indices into `palette` (entries as View::Colour gives them), one byte an index in rows of `width`.
inline Bytes Make(const std::uint8_t* indices, int width, int height, const std::uint32_t* palette, int colours) {
    const bool narrow = colours <= 16;
    const int unit = narrow ? 32 : 16;
    const int stored = (width + unit - 1) / unit * unit;
    const std::size_t paletteBytes = narrow ? 64 : 1024;
    const std::size_t pixels = static_cast<std::size_t>(stored) * height;
    const std::size_t indexBytes = ((narrow ? pixels / 2 : pixels) + 15) & ~std::size_t{15};
    Bytes out(HeaderSize + paletteBytes + indexBytes);
    std::memcpy(out.data(), "GSI1", 4);
    const auto word = [&](int at, int value) {
        out[at] = static_cast<std::uint8_t>(value);
        out[at + 1] = static_cast<std::uint8_t>(value >> 8);
    };
    word(4, width);
    word(6, height);
    word(8, stored);
    out[10] = narrow ? 4 : 8;
    word(12, colours);
    for (int i = 0; i < colours; i++)
        std::memcpy(out.data() + HeaderSize + 4 * (narrow ? i : Swizzled(i)), &palette[i], 4);
    auto* at = out.data() + HeaderSize + paletteBytes;
    for (int y = 0; y < height; y++) {
        const auto* row = indices + static_cast<std::size_t>(y) * width;
        if (narrow) {
            auto* line = at + static_cast<std::size_t>(y) * stored / 2;
            for (int x = 0; x < stored; x += 2) {
                const auto low = row[std::min(x, width - 1)], high = row[std::min(x + 1, width - 1)];
                line[x / 2] = static_cast<std::uint8_t>(low | (high << 4));
            }
        } else {
            auto* line = at + static_cast<std::size_t>(y) * stored;
            std::memcpy(line, row, static_cast<std::size_t>(width));
            std::memset(line + width, row[width - 1], static_cast<std::size_t>(stored - width));
        }
    }
    return out;
}

// The GS palette entry of a premultiplied pixel: straight colour, alpha up to 0x80.
inline std::uint32_t Entry(const std::uint8_t* p) {
    const unsigned a = p[3];
    if (a == 0) return 0;
    const auto straight = [a](unsigned c) { return std::min(255u, (c * 255 + a / 2) / a); };
    return straight(p[0]) | (straight(p[1]) << 8) | (straight(p[2]) << 16) | (((a * 128 + 127) / 255) << 24);
}

inline int Channel(std::uint32_t colour, int c) { return static_cast<int>((colour >> (c * 8)) & 255); }

// Up to 256 colours for a picture that has more: median cut over its colours rounded to 4 bits a channel.
inline void Quantize(const std::vector<std::uint32_t>& pixels, std::vector<std::uint8_t>& indices, std::uint32_t* palette) {
    struct Bucket {
        std::uint32_t Count, Sum[4];
    };
    std::vector<std::uint16_t> slot(65536, 0);
    std::vector<Bucket> buckets;
    const auto key = [](std::uint32_t c) {
        return ((c >> 4) & 0xF) | ((c >> 8) & 0xF0) | ((c >> 12) & 0xF00) | ((std::min(c >> 24, 127u) >> 3) << 12);
    };
    for (const auto pixel : pixels) {
        auto& at = slot[key(pixel)];
        if (!at) {
            if (buckets.size() == 65535) continue;
            buckets.push_back({});
            at = static_cast<std::uint16_t>(buckets.size());
        }
        auto& bucket = buckets[at - 1];
        bucket.Count++;
        for (int c = 0; c < 4; c++) bucket.Sum[c] += static_cast<std::uint32_t>(Channel(pixel, c));
    }
    const auto value = [&](std::uint16_t b, int c) { return static_cast<int>(buckets[b].Sum[c] / buckets[b].Count); };
    std::vector<std::uint16_t> order(buckets.size());
    for (std::size_t i = 0; i < order.size(); i++) order[i] = static_cast<std::uint16_t>(i);
    struct Box {
        std::size_t First, Last;
        int Widest;
        std::uint64_t Score;
    };
    const auto measure = [&](std::size_t first, std::size_t last) {
        int low[4] = {255, 255, 255, 255}, high[4] = {0, 0, 0, 0};
        std::uint64_t count = 0;
        for (std::size_t i = first; i < last; i++) {
            count += buckets[order[i]].Count;
            for (int c = 0; c < 4; c++) {
                const int v = value(order[i], c);
                low[c] = std::min(low[c], v);
                high[c] = std::max(high[c], v);
            }
        }
        int widest = 0;
        for (int c = 1; c < 4; c++)
            if (high[c] - low[c] > high[widest] - low[widest]) widest = c;
        const std::uint64_t score = last - first > 1 ? count * static_cast<std::uint64_t>(high[widest] - low[widest]) : 0;
        return Box{first, last, widest, score};
    };
    std::vector<Box> boxes{measure(0, order.size())};
    while (boxes.size() < 256) {
        std::size_t best = 0;
        for (std::size_t i = 1; i < boxes.size(); i++)
            if (boxes[i].Score > boxes[best].Score) best = i;
        const Box box = boxes[best];
        if (!box.Score) break;
        std::sort(order.begin() + static_cast<std::ptrdiff_t>(box.First), order.begin() + static_cast<std::ptrdiff_t>(box.Last),
                  [&](std::uint16_t a, std::uint16_t b) { return value(a, box.Widest) < value(b, box.Widest); });
        std::uint64_t total = 0, half = 0;
        for (std::size_t i = box.First; i < box.Last; i++) total += buckets[order[i]].Count;
        std::size_t middle = box.First;
        while (middle < box.Last - 1 && (half += buckets[order[middle]].Count) * 2 < total) middle++;
        middle = std::max(middle, box.First + 1);
        boxes[best] = measure(box.First, middle);
        boxes.push_back(measure(middle, box.Last));
    }
    std::vector<std::uint8_t> entryOf(buckets.size(), 0);
    for (std::size_t i = 0; i < boxes.size(); i++) {
        std::uint64_t count = 0, sum[4] = {};
        for (std::size_t j = boxes[i].First; j < boxes[i].Last; j++) {
            count += buckets[order[j]].Count;
            for (int c = 0; c < 4; c++) sum[c] += buckets[order[j]].Sum[c];
            entryOf[order[j]] = static_cast<std::uint8_t>(i);
        }
        std::uint32_t colour = 0;
        for (int c = 0; c < 4; c++) colour |= static_cast<std::uint32_t>(sum[c] / count) << (c * 8);
        palette[i] = colour;
    }
    for (std::size_t i = 0; i < pixels.size(); i++) {
        const auto at = slot[key(pixels[i])];
        indices[i] = at ? entryOf[at - 1] : 0;
    }
}

// Records that `picture` is the box of `fullWidth` by `fullHeight` pixels at `left`, `top`.
inline void SetBox(Bytes& picture, int left, int top, int fullWidth, int fullHeight) {
    picture[11] |= Cropped;
    for (const int value : {left, top, fullWidth, fullHeight}) {
        picture.push_back(static_cast<std::uint8_t>(value));
        picture.push_back(static_cast<std::uint8_t>(value >> 8));
    }
    picture.resize(picture.size() + 8);
}

// From premultiplied RGBA of any size: one past the GS's largest is sampled down.
inline Bytes FromPremultiplied(const std::uint8_t* rgba, int width, int height) {
    int stride = 1;
    while (width / stride > MaxSide || height / stride > MaxSide) stride *= 2;
    const int w = std::max(1, width / stride), h = std::max(1, height / stride);
    const std::size_t count = static_cast<std::size_t>(w) * h;
    const auto entry = [&](std::size_t i) { return Entry(rgba + (i / w * stride * width + i % w * stride) * 4); };

    std::vector<std::uint8_t> indices(count);
    std::uint32_t palette[256] = {};
    int colours = 0;
    {
        std::uint16_t table[1024] = {};  // index + 1
        std::uint32_t last = ~entry(0);
        std::uint8_t lastIndex = 0;
        for (std::size_t i = 0; i < count; i++) {
            const auto value = entry(i);
            if (value != last) {
                std::uint32_t slot = (value * 2654435761u) >> 22;
                while (table[slot] && palette[table[slot] - 1] != value) slot = (slot + 1) & 1023;
                if (!table[slot]) {
                    if (colours == 256) {
                        colours = 257;
                        break;
                    }
                    palette[colours++] = value;
                    table[slot] = static_cast<std::uint16_t>(colours);
                }
                last = value;
                lastIndex = static_cast<std::uint8_t>(table[slot] - 1);
            }
            indices[i] = lastIndex;
        }
    }
    if (colours > 256) {
        // Only now is the whole picture wanted as palette entries.
        std::vector<std::uint32_t> pixels(count);
        for (std::size_t i = 0; i < count; i++) pixels[i] = entry(i);
        Quantize(pixels, indices, palette);
        colours = 256;
    }
    return Make(indices.data(), w, h, palette, colours);
}

// From an opaque picture given as palette indices, its palette as R, G, B. The colours are renumbered to those used, in
// the order they are first met, as FromPremultiplied would number them.
inline Bytes FromIndexed(const std::uint8_t* indices, int width, int height, const std::uint8_t* rgb, int count) {
    std::vector<std::uint8_t> mapped(static_cast<std::size_t>(width) * height);
    std::uint32_t palette[256] = {};
    std::int16_t number[256];
    std::fill(number, number + 256, std::int16_t{-1});
    int used = 0;
    for (std::size_t i = 0; i < mapped.size(); i++) {
        const int index = std::min<int>(indices[i], count - 1);
        if (number[index] < 0) {
            const std::uint8_t pixel[4] = {rgb[index * 3], rgb[index * 3 + 1], rgb[index * 3 + 2], 255};
            const auto value = Entry(pixel);
            int found = 0;
            while (found < used && palette[found] != value) found++;
            if (found == used) palette[used++] = value;
            number[index] = static_cast<std::int16_t>(found);
        }
        mapped[i] = static_cast<std::uint8_t>(number[index]);
    }
    return Make(mapped.data(), width, height, palette, used);
}

// Straight-alpha RGBA of `columns` columns from `left`, for what draws with the processor (portraits).
inline Bytes ToRgba(const View& view, int left, int columns) {
    Bytes out(static_cast<std::size_t>(columns) * view.Height * 4);
    auto* to = out.data();
    for (int y = 0; y < view.Height; y++)
        for (int x = left; x < left + columns; x++, to += 4) {
            const std::uint32_t colour = view.Colour(view.IndexAt(x, y));
            for (int c = 0; c < 3; c++) to[c] = static_cast<std::uint8_t>(Channel(colour, c));
            to[3] = static_cast<std::uint8_t>(std::min(255, (Channel(colour, 3) * 255 + 64) / 128));
            if (!to[3] && (view.Flags & Keyed)) to[0] = to[2] = to[3] = 255;
        }
    return out;
}

// --- a wall: its art and the mask that cuts it, drawn as one picture ---------------------------------------------------
//
// "GSM1"; the width and height of what is drawn (2 bytes each); the rows above the art (1); 1 to seal (1); 0 (2); the
// art's size in bytes (4). Then the art and the mask, both pictures as above and both of the same size. The mask has
// two colours, clear and opaque. Sealed, the art is drawn a row higher first, masked the same way, which closes the
// seam to the ceiling.

struct Composite {
    int Width = 0, Height = 0, OffsetY = 0;
    bool Seal = false;
    View Art, Mask;

    // Whether the pixel (of what is drawn) shows, by the art's own colours and the mask's.
    bool OpaqueAt(int x, int y) const {
        const auto layer = [&](int row) {
            return row >= 0 && row < Art.Height && (Mask.Colour(Mask.IndexAt(x, row)) >> 24) != 0 &&
                   (Art.Colour(Art.IndexAt(x, row)) >> 24) != 0;
        };
        return layer(y - OffsetY) || (Seal && layer(y - OffsetY + 1));
    }
};

inline bool IsComposite(const std::uint8_t* data, std::size_t size) {
    return size >= HeaderSize && !std::memcmp(data, "GSM1", 4);
}

inline std::optional<Composite> ReadComposite(const std::uint8_t* data, std::size_t size) {
    if (!IsComposite(data, size)) return std::nullopt;
    Composite out;
    out.Width = data[4] | (data[5] << 8);
    out.Height = data[6] | (data[7] << 8);
    out.OffsetY = data[8];
    out.Seal = data[9] != 0;
    std::uint32_t artBytes;
    std::memcpy(&artBytes, data + 12, 4);
    if (artBytes % 16 || artBytes > size - HeaderSize) return std::nullopt;
    const auto art = Read(data + HeaderSize, artBytes);
    const auto mask = Read(data + HeaderSize + artBytes, size - HeaderSize - artBytes);
    if (!art || !mask || art->Width != out.Width || art->Height + out.OffsetY != out.Height ||
        mask->Width != art->Width || mask->Height != art->Height)
        return std::nullopt;
    out.Art = *art;
    out.Mask = *mask;
    return out;
}
inline std::optional<Composite> ReadComposite(const Bytes& data) { return ReadComposite(data.data(), data.size()); }

// Empty when the two do not fit each other.
inline Bytes MakeComposite(const Bytes& art, const Bytes& mask, int offsetY, bool seal) {
    const auto view = Read(art);
    if (!view || art.size() % 16) return {};
    Bytes out(HeaderSize + art.size() + mask.size());
    std::memcpy(out.data(), "GSM1", 4);
    const int height = view->Height + offsetY;
    out[4] = static_cast<std::uint8_t>(view->Width), out[5] = static_cast<std::uint8_t>(view->Width >> 8);
    out[6] = static_cast<std::uint8_t>(height), out[7] = static_cast<std::uint8_t>(height >> 8);
    out[8] = static_cast<std::uint8_t>(offsetY);
    out[9] = seal;
    const auto artBytes = static_cast<std::uint32_t>(art.size());
    std::memcpy(out.data() + 12, &artBytes, 4);
    std::memcpy(out.data() + HeaderSize, art.data(), art.size());
    std::memcpy(out.data() + HeaderSize + art.size(), mask.data(), mask.size());
    if (!ReadComposite(out)) return {};
    return out;
}

// What the GS draws of one, as pixels: for what is composed further from it, and for picking.
inline Bytes CompositeToRgba(const Composite& wall) {
    Bytes out(static_cast<std::size_t>(wall.Width) * wall.Height * 4);
    for (int layer = wall.Seal ? 1 : 0; layer >= 0; layer--)
        for (int y = 0; y < wall.Height; y++) {
            const int row = y - wall.OffsetY + layer;
            if (row < 0 || row >= wall.Art.Height) continue;
            for (int x = 0; x < wall.Width; x++) {
                if ((wall.Mask.Colour(wall.Mask.IndexAt(x, row)) >> 24) == 0) continue;
                const auto colour = wall.Art.Colour(wall.Art.IndexAt(x, row));
                const unsigned alpha = colour >> 24;
                if (!alpha) continue;
                auto* pixel = &out[(static_cast<std::size_t>(y) * wall.Width + x) * 4];
                for (int c = 0; c < 3; c++) pixel[c] = static_cast<std::uint8_t>(Channel(colour, c));
                pixel[3] = static_cast<std::uint8_t>(std::min(255u, (alpha * 255 + 64) / 128));
            }
        }
    return out;
}

}  // namespace Base::GsImage
