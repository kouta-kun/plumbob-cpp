#include "SimsSimulation/SpriteArt.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <deque>
#include <unordered_map>

#include "Base/Collections.hpp"
#include "Base/Exceptions.hpp"
#include "Base/Sort.hpp"
#include "Base/Zlib.hpp"

namespace SimsSimulation {

namespace {

constexpr int MaximumDimension = 2048;

std::uint32_t Read32(const Base::Bytes& data, int offset) {
    if (offset < 0 || offset + 4 > static_cast<int>(data.size())) throw Base::InvalidDataException("Sprite is truncated");
    const auto at = static_cast<std::size_t>(offset);
    return static_cast<std::uint32_t>(data[at]) | static_cast<std::uint32_t>(data[at + 1]) << 8 |
           static_cast<std::uint32_t>(data[at + 2]) << 16 | static_cast<std::uint32_t>(data[at + 3]) << 24;
}

std::uint16_t Read16(const Base::Bytes& data, int offset) {
    if (offset < 0 || offset + 2 > static_cast<int>(data.size())) throw Base::InvalidDataException("Sprite is truncated");
    const auto at = static_cast<std::size_t>(offset);
    return static_cast<std::uint16_t>(data[at] | data[at + 1] << 8);
}

SpriteArt::Frame DecodeFrame(const Base::Bytes& data, int offset, std::uint16_t defaultPalette, bool shared,
                             const SpriteArt::PaletteLookup& palette) {
    const int size = static_cast<int>(data.size());
    if (offset < 0 || offset + 16 > size) throw Base::InvalidDataException("Sprite frame is out of range");
    const int width = Read16(data, offset);
    const int height = Read16(data, offset + 2);
    std::uint16_t paletteId = Read16(data, offset + 8);
    if (shared || paletteId == 0 || paletteId == 0xA3A3) paletteId = defaultPalette;
    Read16(data, offset + 10);  // the transparent index is read but unused
    if (width > MaximumDimension || height > MaximumDimension) throw Base::InvalidDataException("Sprite frame is too large");
    SpriteArt::Frame frame;
    frame.Width = width;
    frame.Height = height;
    frame.Y = static_cast<std::int16_t>(Read16(data, offset + 12));
    frame.X = static_cast<std::int16_t>(Read16(data, offset + 14));
    frame.Rgba.assign(static_cast<std::size_t>(width * height * 4), 0);
    frame.Depth.assign(static_cast<std::size_t>(width * height), 255);
    const Base::Bytes colors = palette(paletteId).value_or(Base::Bytes(768));
    const auto put = [&](int x, int y, std::uint8_t index, std::uint8_t alpha, std::uint8_t depth) {
        if (x >= width || y >= height) throw Base::InvalidDataException("Sprite frame writes outside its bounds");
        const std::size_t pixel = static_cast<std::size_t>(y * width + x);
        if (index * 3 + 2 < static_cast<int>(colors.size())) {
            frame.Rgba[pixel * 4] = colors[static_cast<std::size_t>(index * 3)];
            frame.Rgba[pixel * 4 + 1] = colors[static_cast<std::size_t>(index * 3 + 1)];
            frame.Rgba[pixel * 4 + 2] = colors[static_cast<std::size_t>(index * 3 + 2)];
        }
        frame.Rgba[pixel * 4 + 3] = alpha;
        frame.Depth[pixel] = depth;
    };
    int cursor = offset + 16;
    int row = 0;
    while (cursor + 2 <= size) {
        const int marker = Read16(data, cursor);
        cursor += 2;
        const int command = marker >> 13;
        const int count = marker & 0x1FFF;
        if (command == 5) break;
        if (command == 4) {
            row += count;
            continue;
        }
        if (command != 0) throw Base::InvalidDataException("Unknown sprite row command " + std::to_string(command));
        const int end = cursor + count - 2;
        if (end > size) throw Base::InvalidDataException("Sprite row is truncated");
        int x = 0;
        while (cursor + 2 <= end) {
            const int pixels = Read16(data, cursor);
            cursor += 2;
            const int kind = pixels >> 13;
            const int run = pixels & 0x1FFF;
            switch (kind) {
                case 1:
                case 2: {
                    const int step = kind == 1 ? 2 : 3;
                    if (cursor + run * step > end) throw Base::InvalidDataException("Sprite pixels are truncated");
                    for (int column = 0; column < run; column++, cursor += step) {
                        const auto at = static_cast<std::size_t>(cursor);
                        const std::uint8_t alpha =
                            kind == 1 ? std::uint8_t{255} : static_cast<std::uint8_t>(std::min(255, data[at + 2] * 255 / 31));
                        put(x++, row, data[at + 1], alpha, data[at]);
                    }
                    if (kind == 2 && run * 3 % 2 != 0) cursor++;
                    break;
                }
                case 3: x += run; break;
                case 6:
                    if (cursor + run > end) throw Base::InvalidDataException("Sprite pixels are truncated");
                    for (int column = 0; column < run; column++) put(x++, row, data[static_cast<std::size_t>(cursor++)], 255, 0);
                    if (run % 2 != 0) cursor++;
                    break;
                default: throw Base::InvalidDataException("Unknown sprite pixel command " + std::to_string(kind));
            }
        }
        cursor = end;
        row++;
    }
    return frame;
}

void Put16(Base::Bytes& out, std::uint32_t value) {
    out.push_back(static_cast<std::uint8_t>(value));
    out.push_back(static_cast<std::uint8_t>(value >> 8));
}
void Put32(Base::Bytes& out, std::uint32_t value) {
    Put16(out, value & 0xFFFF);
    Put16(out, value >> 16);
}
void PutBE32(Base::Bytes& out, std::uint32_t value) {
    for (int shift = 24; shift >= 0; shift -= 8) out.push_back(static_cast<std::uint8_t>(value >> shift));
}

int Command(const SpriteArt::Frame& frame, int pixel) {
    const std::uint8_t alpha = frame.Rgba[static_cast<std::size_t>(pixel * 4 + 3)];
    if (alpha == 0) return 3;
    if (alpha < 255) return 2;
    return frame.Depth[static_cast<std::size_t>(pixel)] > 0 ? 1 : 6;
}

void FlushBlank(Base::Bytes& out, int& blank) {
    while (blank > 0) {
        const int rows = std::min(blank, 0x1FFF);
        Put16(out, static_cast<std::uint32_t>(4 << 13 | rows));
        blank -= rows;
    }
}

int Channel(int color, int channel) { return color >> (16 - channel * 8) & 0xFF; }

const std::array<std::uint32_t, 256>& CrcTable() {
    static const auto table = [] {
        std::array<std::uint32_t, 256> values{};
        for (std::uint32_t value = 0; value < 256; value++) {
            std::uint32_t crc = value;
            for (int bit = 0; bit < 8; bit++) crc = (crc & 1) != 0 ? 0xEDB88320u ^ crc >> 1 : crc >> 1;
            values[value] = crc;
        }
        return values;
    }();
    return table;
}

std::uint32_t Crc(const Base::Bytes& data) {
    std::uint32_t crc = 0xFFFFFFFFu;
    for (const auto value : data) crc = CrcTable()[(crc ^ value) & 0xFF] ^ crc >> 8;
    return crc ^ 0xFFFFFFFFu;
}

void WriteChunk(Base::Bytes& png, const char* type, const Base::Bytes& data) {
    PutBE32(png, static_cast<std::uint32_t>(data.size()));
    Base::Bytes body(type, type + 4);
    body.insert(body.end(), data.begin(), data.end());
    png.insert(png.end(), body.begin(), body.end());
    PutBE32(png, Crc(body));
}

int Paeth(int left, int up, int corner) {
    const int estimate = left + up - corner;
    const int toLeft = std::abs(estimate - left);
    const int toUp = std::abs(estimate - up);
    const int toCorner = std::abs(estimate - corner);
    return toLeft <= toUp && toLeft <= toCorner ? left : toUp <= toCorner ? up : corner;
}

std::int32_t ReadBE32(const std::uint8_t* at) {
    return static_cast<std::int32_t>(static_cast<std::uint32_t>(at[0]) << 24 | static_cast<std::uint32_t>(at[1]) << 16 |
                                     static_cast<std::uint32_t>(at[2]) << 8 | at[3]);
}

}  // namespace

SpriteArt::DecodedSprite SpriteArt::DecodeSprite(const Base::Bytes& data, const PaletteLookup& palette) {
    const std::uint32_t version = Read32(data, 0);
    DecodedSprite result;
    if (version == 1000) {
        const std::uint32_t count = Read32(data, 4);
        result.DefaultPalette = Read32(data, 8);
        if (count > 4096 || 12 + static_cast<long long>(count) * 4 > static_cast<long long>(data.size()))
            throw Base::InvalidDataException("Sprite frame table is truncated");
        for (std::uint32_t index = 0; index < count; index++)
            result.Frames.push_back(DecodeFrame(data, static_cast<int>(Read32(data, 12 + static_cast<int>(index) * 4)),
                                                static_cast<std::uint16_t>(result.DefaultPalette), true, palette));
    } else if (version == 1001) {
        result.DefaultPalette = Read32(data, 4);
        const std::uint32_t count = Read32(data, 8);
        if (count > 4096) throw Base::InvalidDataException("Sprite has too many frames");
        int offset = 12;
        for (std::uint32_t index = 0; index < count; index++) {
            if (offset + 8 > static_cast<int>(data.size())) throw Base::InvalidDataException("Sprite frame is truncated");
            const int size = static_cast<int>(Read32(data, offset + 4));
            result.Frames.push_back(DecodeFrame(data, offset + 8, static_cast<std::uint16_t>(result.DefaultPalette), false, palette));
            offset += 8 + size;
        }
    } else {
        throw Base::InvalidDataException("Unsupported sprite version " + std::to_string(version));
    }
    return result;
}

Base::Bytes SpriteArt::EncodeSprite(const std::vector<Frame>& frames, std::uint16_t paletteId, const Base::Bytes& palette) {
    std::unordered_map<int, std::uint8_t> lookup;
    const auto index = [&](std::uint8_t red, std::uint8_t green, std::uint8_t blue) {
        const int key = red << 16 | green << 8 | blue;
        if (const auto found = lookup.find(key); found != lookup.end()) return found->second;
        int best = 0;
        int distance = INT32_MAX;
        for (int i = 0; i < 255; i++) {
            const int dr = palette[static_cast<std::size_t>(i * 3)] - red;
            const int dg = palette[static_cast<std::size_t>(i * 3 + 1)] - green;
            const int db = palette[static_cast<std::size_t>(i * 3 + 2)] - blue;
            const int current = dr * dr * 3 + dg * dg * 4 + db * db * 2;
            if (current < distance) {
                best = i;
                distance = current;
            }
        }
        return lookup[key] = static_cast<std::uint8_t>(best);
    };
    Base::Bytes out;
    Put32(out, 1000);
    Put32(out, static_cast<std::uint32_t>(frames.size()));
    Put32(out, paletteId);
    const std::size_t table = out.size();
    for (std::size_t i = 0; i < frames.size(); i++) Put32(out, 0);
    std::vector<std::uint32_t> offsets;
    for (const auto& frame : frames) {
        offsets.push_back(static_cast<std::uint32_t>(out.size()));
        Put16(out, static_cast<std::uint16_t>(frame.Width));
        Put16(out, static_cast<std::uint16_t>(frame.Height));
        Put32(out, 7);
        Put16(out, paletteId);
        Put16(out, 255);
        Put16(out, static_cast<std::uint16_t>(frame.Y));
        Put16(out, static_cast<std::uint16_t>(frame.X));
        int blank = 0;
        for (int y = 0; y < frame.Height; y++) {
            Base::Bytes line;
            int x = 0;
            bool solid = false;
            while (x < frame.Width) {
                const int command = Command(frame, y * frame.Width + x);
                int run = 0;
                Base::Bytes bytes;
                while (x < frame.Width && run < 0x1FFF && Command(frame, y * frame.Width + x) == command) {
                    const std::size_t pixel = static_cast<std::size_t>(y * frame.Width + x);
                    const std::uint8_t colorIndex = index(frame.Rgba[pixel * 4], frame.Rgba[pixel * 4 + 1], frame.Rgba[pixel * 4 + 2]);
                    if (command == 1 || command == 2) {
                        bytes.push_back(frame.Depth[pixel]);
                        bytes.push_back(colorIndex);
                    }
                    if (command == 2) bytes.push_back(static_cast<std::uint8_t>((frame.Rgba[pixel * 4 + 3] * 31 + 254) / 255));
                    if (command == 6) bytes.push_back(colorIndex);
                    run++;
                    x++;
                }
                // A trailing transparent run is implied by the end of the row.
                if (command == 3 && x == frame.Width) break;
                solid |= command != 3;
                if (bytes.size() % 2 != 0) bytes.push_back(0);
                Put16(line, static_cast<std::uint32_t>(command << 13 | run));
                line.insert(line.end(), bytes.begin(), bytes.end());
            }
            if (!solid) {
                blank++;
                continue;
            }
            FlushBlank(out, blank);
            if (line.size() + 2 > 0x1FFF) throw Base::InvalidDataException("A sprite row is too large to encode");
            Put16(out, static_cast<std::uint32_t>(line.size() + 2));
            out.insert(out.end(), line.begin(), line.end());
        }
        FlushBlank(out, blank);
        Put16(out, 5 << 13);
    }
    for (std::size_t i = 0; i < offsets.size(); i++) {
        const std::uint32_t value = offsets[i];
        for (int b = 0; b < 4; b++) out[table + i * 4 + static_cast<std::size_t>(b)] = static_cast<std::uint8_t>(value >> (8 * b));
    }
    return out;
}

Base::Bytes SpriteArt::Quantize(const std::vector<const Frame*>& frames) {
    using Entry = std::pair<int, int>;  // (color, count)
    Base::Dictionary<int, int> counts;
    for (const Frame* frame : frames)
        for (int pixel = 0; pixel < frame->Width * frame->Height; pixel++) {
            const std::size_t at = static_cast<std::size_t>(pixel) * 4;
            if (frame->Rgba[at + 3] > 0) {
                const int key = frame->Rgba[at] << 16 | frame->Rgba[at + 1] << 8 | frame->Rgba[at + 2];
                counts.Set(key, counts.GetValueOrDefault(key) + 1);
            }
        }
    std::vector<std::vector<Entry>> boxes(1);
    for (const auto& pair : counts) boxes[0].emplace_back(pair.first, pair.second);
    while (boxes.size() < 255) {
        // MaxBy: the first box with the highest score.
        int chosen = -1;
        int chosenChannel = 0;
        long long chosenScore = 0;
        for (std::size_t i = 0; i < boxes.size(); i++) {
            const auto& box = boxes[i];
            if (box.size() <= 1) continue;
            int ranges[3];
            for (int channel = 0; channel < 3; channel++) {
                int low = 255;
                int high = 0;
                for (const auto& item : box) {
                    low = std::min(low, Channel(item.first, channel));
                    high = std::max(high, Channel(item.first, channel));
                }
                ranges[channel] = high - low;
            }
            const int widest = static_cast<int>(std::max_element(ranges, ranges + 3) - ranges);
            long long total = 0;
            for (const auto& item : box) total += item.second;
            const long long score = static_cast<long long>(ranges[widest]) * total;
            if (chosen < 0 || score > chosenScore) {
                chosen = static_cast<int>(i);
                chosenChannel = widest;
                chosenScore = score;
            }
        }
        if (chosen < 0) break;
        std::vector<Entry> box = std::move(boxes[static_cast<std::size_t>(chosen)]);
        Base::DotNetSort(std::span<Entry>(box), [chosenChannel](const Entry& left, const Entry& right) {
            const int a = Channel(left.first, chosenChannel);
            const int b = Channel(right.first, chosenChannel);
            return a < b ? -1 : a > b ? 1 : 0;
        });
        long long total = 0;
        for (const auto& item : box) total += item.second;
        long long running = 0;
        std::size_t split = 1;
        for (; split + 1 < box.size(); split++) {
            running += box[split - 1].second;
            if (running * 2 >= total) break;
        }
        boxes.erase(boxes.begin() + chosen);
        boxes.emplace_back(box.begin(), box.begin() + static_cast<std::ptrdiff_t>(split));
        boxes.emplace_back(box.begin() + static_cast<std::ptrdiff_t>(split), box.end());
    }
    Base::Bytes palette(768);
    for (std::size_t index = 0; index < boxes.size(); index++) {
        long long weight = 0;
        for (const auto& item : boxes[index]) weight += item.second;
        for (int channel = 0; channel < 3; channel++) {
            double sum = 0;
            for (const auto& item : boxes[index]) sum += static_cast<double>(Channel(item.first, channel)) * item.second;
            palette[index * 3 + static_cast<std::size_t>(channel)] =
                weight == 0 ? std::uint8_t{0} : static_cast<std::uint8_t>(std::nearbyint(sum / static_cast<double>(weight)));
        }
    }
    // Sets the unused transparent palette entry to magenta.
    palette[765] = 255;
    palette[767] = 255;
    return palette;
}

Base::Bytes SpriteArt::WritePng(int width, int height, const Base::Bytes& pixels, bool gray) {
    const int channels = gray ? 1 : 4;
    Base::Bytes raw;
    for (int y = 0; y < height; y++) {
        raw.push_back(0);
        const auto first = pixels.begin() + static_cast<std::ptrdiff_t>(y) * width * channels;
        raw.insert(raw.end(), first, first + static_cast<std::ptrdiff_t>(width) * channels);
    }
    Base::Bytes png = {0x89, 'P', 'N', 'G', 13, 10, 26, 10};
    Base::Bytes header;
    PutBE32(header, static_cast<std::uint32_t>(width));
    PutBE32(header, static_cast<std::uint32_t>(height));
    header.push_back(8);
    header.push_back(gray ? 0 : 6);
    header.push_back(0);
    header.push_back(0);
    header.push_back(0);
    WriteChunk(png, "IHDR", header);
    WriteChunk(png, "IDAT", Base::ZlibCompress(raw));
    WriteChunk(png, "IEND", {});
    return png;
}

DecodedPng SpriteArt::ReadPng(const Base::Bytes& data, const std::string& name) {
    static const std::array<std::uint8_t, 8> signature = {0x89, 'P', 'N', 'G', 13, 10, 26, 10};
    if (data.size() < 8 || !std::equal(signature.begin(), signature.end(), data.begin()))
        throw Base::InvalidDataException(name + " is not a PNG image");
    int width = 0;
    int height = 0;
    int colorType = -1;
    Base::Bytes palette;
    Base::Bytes transparency;
    Base::Bytes compressed;
    std::size_t offset = 8;
    while (offset + 12 <= data.size()) {
        const int length = ReadBE32(&data[offset]);
        const std::string type(data.begin() + static_cast<std::ptrdiff_t>(offset) + 4, data.begin() + static_cast<std::ptrdiff_t>(offset) + 8);
        if (length < 0 || offset + 12 + static_cast<std::size_t>(length) > data.size()) throw Base::InvalidDataException(name + " is truncated");
        const auto* body = &data[offset + 8];
        if (type == "IHDR") {
            if (length < 13) throw Base::InvalidDataException(name + " is truncated");
            width = ReadBE32(body);
            height = ReadBE32(body + 4);
            colorType = body[9];
            if (body[8] != 8 || body[12] != 0) throw Base::InvalidDataException(name + " must be an 8-bit, non-interlaced PNG");
            if (width < 1 || width > MaximumDimension || height < 1 || height > MaximumDimension)
                throw Base::InvalidDataException(name + " has invalid dimensions");
        } else if (type == "PLTE") {
            palette.assign(body, body + length);
        } else if (type == "tRNS") {
            transparency.assign(body, body + length);
        } else if (type == "IDAT") {
            compressed.insert(compressed.end(), body, body + length);
        }
        offset += 12 + static_cast<std::size_t>(length);
        if (type == "IEND") break;
    }
    int channels = 0;
    switch (colorType) {
        case 0: channels = 1; break;
        case 2: channels = 3; break;
        case 3: channels = 1; break;
        case 4: channels = 2; break;
        case 6: channels = 4; break;
        default: throw Base::InvalidDataException(name + " has an unsupported color type");
    }
    const int stride = width * channels;
    const std::size_t rawSize = static_cast<std::size_t>(stride + 1) * static_cast<std::size_t>(height);
    const Base::Bytes raw = Base::ZlibDecompress(compressed, rawSize);
    if (raw.size() < rawSize) throw Base::InvalidDataException(name + " has too little image data");
    Base::Bytes pixels(static_cast<std::size_t>(stride) * static_cast<std::size_t>(height));
    for (int y = 0; y < height; y++) {
        const int filter = raw[static_cast<std::size_t>(y * (stride + 1))];
        for (int x = 0; x < stride; x++) {
            int value = raw[static_cast<std::size_t>(y * (stride + 1) + 1 + x)];
            const int left = x >= channels ? pixels[static_cast<std::size_t>(y * stride + x - channels)] : 0;
            const int up = y > 0 ? pixels[static_cast<std::size_t>((y - 1) * stride + x)] : 0;
            const int corner = x >= channels && y > 0 ? pixels[static_cast<std::size_t>((y - 1) * stride + x - channels)] : 0;
            switch (filter) {
                case 0: break;
                case 1: value += left; break;
                case 2: value += up; break;
                case 3: value += (left + up) / 2; break;
                case 4: value += Paeth(left, up, corner); break;
                default: throw Base::InvalidDataException(name + " has an invalid row filter");
            }
            pixels[static_cast<std::size_t>(y * stride + x)] = static_cast<std::uint8_t>(value);
        }
    }
    Base::Bytes rgba(static_cast<std::size_t>(width * height * 4));
    for (int pixel = 0; pixel < width * height; pixel++) {
        const std::size_t source = static_cast<std::size_t>(pixel * channels);
        std::uint8_t red = 0, green = 0, blue = 0, alpha = 255;
        switch (colorType) {
            case 0: red = green = blue = pixels[source]; break;
            case 4:
                red = green = blue = pixels[source];
                alpha = pixels[source + 1];
                break;
            case 2:
                red = pixels[source];
                green = pixels[source + 1];
                blue = pixels[source + 2];
                break;
            case 3: {
                const int index = pixels[source];
                if (index * 3 + 2 >= static_cast<int>(palette.size())) throw Base::InvalidDataException(name + " uses a color outside its palette");
                red = palette[static_cast<std::size_t>(index * 3)];
                green = palette[static_cast<std::size_t>(index * 3 + 1)];
                blue = palette[static_cast<std::size_t>(index * 3 + 2)];
                if (index < static_cast<int>(transparency.size())) alpha = transparency[static_cast<std::size_t>(index)];
                break;
            }
            default:
                red = pixels[source];
                green = pixels[source + 1];
                blue = pixels[source + 2];
                alpha = pixels[source + 3];
        }
        const std::size_t target = static_cast<std::size_t>(pixel) * 4;
        rgba[target] = red;
        rgba[target + 1] = green;
        rgba[target + 2] = blue;
        rgba[target + 3] = alpha;
    }
    return {width, height, std::move(rgba)};
}

void SpriteArt::FillDepth(Frame& frame, const Base::Bytes& originalDepth, const Base::Bytes& originalRgba) {
    const int count = frame.Width * frame.Height;
    std::vector<std::uint8_t> known(static_cast<std::size_t>(count));
    std::deque<int> queue;
    for (int pixel = 0; pixel < count; pixel++) {
        if (originalRgba[static_cast<std::size_t>(pixel) * 4 + 3] > 0) {
            known[static_cast<std::size_t>(pixel)] = 1;
            frame.Depth[static_cast<std::size_t>(pixel)] = originalDepth[static_cast<std::size_t>(pixel)];
            queue.push_back(pixel);
        }
    }
    if (queue.empty()) {
        for (int pixel = 0; pixel < count; pixel++)
            frame.Depth[static_cast<std::size_t>(pixel)] = frame.Rgba[static_cast<std::size_t>(pixel) * 4 + 3] > 0 ? 0 : 255;
        return;
    }
    while (!queue.empty()) {
        const int pixel = queue.front();
        queue.pop_front();
        const int x = pixel % frame.Width;
        const int y = pixel / frame.Width;
        const int neighbors[4][2] = {{x - 1, y}, {x + 1, y}, {x, y - 1}, {x, y + 1}};
        for (const auto& neighbor : neighbors) {
            const int nx = neighbor[0];
            const int ny = neighbor[1];
            if (nx < 0 || ny < 0 || nx >= frame.Width || ny >= frame.Height) continue;
            const int next = ny * frame.Width + nx;
            if (known[static_cast<std::size_t>(next)] != 0) continue;
            known[static_cast<std::size_t>(next)] = 1;
            frame.Depth[static_cast<std::size_t>(next)] = frame.Depth[static_cast<std::size_t>(pixel)];
            queue.push_back(next);
        }
    }
    for (int pixel = 0; pixel < count; pixel++)
        if (frame.Rgba[static_cast<std::size_t>(pixel) * 4 + 3] == 0) frame.Depth[static_cast<std::size_t>(pixel)] = 255;
}

}  // namespace SimsSimulation
