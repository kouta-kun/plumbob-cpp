// The C++ half of the differential check; see Program.cs, which this mirrors line for line.
#include <algorithm>
#include <bit>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

#include "SimsEngine/Formats/DrawGroup.hpp"
#include "SimsEngine/Formats/FarArchive.hpp"
#include "SimsEngine/Formats/Palette.hpp"
#include "SimsEngine/Formats/ResourceMap.hpp"
#include "SimsEngine/Formats/Sprite.hpp"
#include "SimsEngine/Formats/StringTable.hpp"

using namespace SimsEngine::Formats;

namespace {

std::string HexBytes(Base::ByteSpan bytes) {
    static const char digits[] = "0123456789ABCDEF";
    std::string out;
    for (const auto value : bytes) {
        out.push_back(digits[value >> 4]);
        out.push_back(digits[value & 15]);
    }
    return out;
}
Base::ByteSpan AsBytes(const std::string& text) { return {reinterpret_cast<const std::uint8_t*>(text.data()), text.size()}; }
std::string Hex(const std::string& text) { return HexBytes(AsBytes(text)); }

std::uint64_t Digest(Base::ByteSpan bytes) {
    std::uint64_t hash = 14695981039346656037ull;
    for (const auto value : bytes) hash = (hash ^ value) * 1099511628211ull;
    return hash;
}
std::string X(std::uint64_t value) {
    char text[17];
    std::snprintf(text, sizeof text, "%llX", static_cast<unsigned long long>(value));
    return text;
}
std::string X16(std::uint64_t value) {
    char text[17];
    std::snprintf(text, sizeof text, "%016llX", static_cast<unsigned long long>(value));
    return text;
}
std::string S(long long value) { return std::to_string(value); }
std::string Bool(bool value) { return value ? "True" : "False"; }
void Line(const std::string& text) {
    std::fwrite(text.data(), 1, text.size(), stdout);
    std::fputc('\n', stdout);
}

void DumpText() {
    std::uint64_t state = 0x2545F4914F6CDD1D;
    const auto next = [&](int bound) {
        state ^= state << 13;
        state ^= state >> 7;
        state ^= state << 17;
        return static_cast<int>(state % static_cast<std::uint64_t>(bound));
    };
    const auto& utf8 = Base::Encoding::UTF8();

    for (const int language : {1, 12, 13, 15, 16, 17, 18, 19, 20}) {
        const auto& encoding = ResourceReader::EncodingForLanguage(static_cast<std::uint8_t>(language));
        for (int round = 0; round < 20000; round++) {
            Base::Bytes bytes(next(12));
            for (auto& value : bytes) value = static_cast<std::uint8_t>(next(256));
            Line("d " + S(language) + " " + HexBytes(bytes) + " " + Hex(encoding.GetString(bytes)));
        }
        for (char32_t code = 0; code <= 0xFFFF; code++) {
            if (code >= 0xD800 && code <= 0xDFFF) continue;
            std::string text;
            Base::AppendUtf8(text, code);
            Line("e " + S(language) + " " + X(code) + " " + HexBytes(encoding.GetBytes(text)));
        }
        Line("astral " + S(language) + " " + HexBytes(encoding.GetBytes("a\U0001F600b")));
    }
    for (int round = 0; round < 50000; round++) {
        Base::Bytes bytes(next(10));
        for (auto& value : bytes) value = static_cast<std::uint8_t>(next(2) == 0 ? next(256) : 0x80 + next(128));
        Line("u " + HexBytes(bytes) + " " + Hex(utf8.GetString(bytes)));
    }
    Line("l1 " + HexBytes(Base::Encoding::Latin1().GetBytes("aÿĀ\U0001F600b")));
}

void Guard(const std::function<void()>& action) {
    try {
        action();
    } catch (const ResourceFormatException& error) {
        Line("format-error " + Hex(error.Chunk().value_or("")) + " " + S(error.Offset()));
    } catch (const std::exception&) {
        Line("error");
    }
}

void DumpIff(const IffFile& file) {
    for (const auto& chunk : file.Chunks()) {
        const auto type = chunk.Type.ToString();
        const auto data = chunk.Data();
        Line("chunk " + Hex(type) + " " + S(chunk.Id) + " " + S(chunk.Flags) + " " + Hex(chunk.Label) + " " +
             S(chunk.Offset) + " " + S(static_cast<long long>(data.Length())) + " " + X16(Digest(data)));
        Guard([&] {
            std::string text;
            if (type == "PALT") {
                const auto palette = Palette::Read(file, chunk);
                text += "v" + S(palette.Version());
                for (const auto& color : palette.Colors())
                    text += "," + S(color.Red) + "." + S(color.Green) + "." + S(color.Blue);
            } else if (type == "SPR#") {
                const auto sprite = Sprite::Read(file, chunk);
                text += "v" + S(sprite.Version()) + " " + Bool(sprite.BigEndian()) + " " + S(sprite.PaletteId()) + " " +
                        S(sprite.Sets());
                for (const auto& f : sprite.Frames())
                    text += ";" + S(f.BoundsLeft) + "," + S(f.BoundsTop) + "," + S(f.Width) + "," + S(f.Height) + "," +
                            Bool(f.WritesOutside) + "," + X(Digest(f.Indices)) + "," + X(Digest(f.Opaque));
            } else if (type == "SPR2") {
                const auto depth = DepthSprite::Read(file, chunk);
                text += "v" + S(depth.Version()) + " " + S(depth.PaletteId());
                for (const auto& f : depth.Frames())
                    text += ";" + S(f.Width) + "," + S(f.Height) + "," + S(f.Flags) + "," + S(f.PaletteId) + "," +
                            S(f.TransparentIndex) + "," + S(f.X) + "," + S(f.Y) + "," + Bool(f.WritesOutside) + "," +
                            X(Digest(f.Indices)) + "," + X(Digest(f.Depth)) + "," + X(Digest(f.Alpha));
            } else if (type == "DGRP") {
                const auto group = DrawGroup::Read(file, chunk);
                text += "v" + S(group.Version()) + " " + S(group.DroppedSprites());
                const auto bits = [](float value) { return S(std::bit_cast<std::int32_t>(value)); };
                for (const auto& image : group.Images()) {
                    text += ";" + S(image.Direction) + "," + S(image.Zoom);
                    for (const auto& s : image.Sprites)
                        text += "/" + S(s.SpriteId) + "," + S(s.Frame) + "," + S(s.X) + "," + S(s.Y) + "," + S(s.Flags) +
                                "," + bits(s.Offset1) + "," + bits(s.Offset2) + "," + bits(s.Offset3);
                }
            } else if (type == "STR#" || type == "CTSS" || type == "TTAs" || type == "CATS" || type == "FAMs") {
                const auto table = StringTable::Read(file, chunk);
                text += "f" + S(table.Format()) + " " + Bool(table.Truncated());
                for (const auto& e : table.Entries())
                    text += ";" + S(e.Language) + "," + Hex(e.Value) + "," + Hex(e.Comment);
                for (std::uint8_t language = 1; language <= 20; language++) {
                    text += "|";
                    const auto values = table.ForLanguage(language);
                    for (std::size_t i = 0; i < values.size(); i++) text += (i ? "," : "") + Hex(values[i]);
                }
                text += " w" + X(Digest(table.WriteLanguageValues(table.ForLanguage(1), 1)));
            } else if (type == "rsmp") {
                for (const auto& g : ResourceMap::Read(chunk)) {
                    text += ";" + g.Type.ToString();
                    for (const auto& e : g.Entries)
                        text += "/" + S(e.Id) + "," + S(e.Flags) + "," + S(e.Offset) + "," + Hex(e.Label);
                }
            } else {
                return;
            }
            // C# reports the length in UTF-16 units.
            Line("  parsed " + S(static_cast<long long>(Base::Utf16Length(text))) + " " + X16(Digest(AsBytes(text))));
        });
    }
    Guard([&] { Line("rebuilt " + X16(Digest(file.WithoutChunk(ResourceType::Parse("????"), 0).Bytes()))); });
}

bool EndsWith(const std::string& text, const std::string& suffix) {
    return text.size() >= suffix.size() &&
           Base::EqualsOrdinalIgnoreCase(std::string_view(text).substr(text.size() - suffix.size()), suffix);
}

void DumpGame(const std::string& root) {
    std::vector<std::string> files;
    for (const auto& item : std::filesystem::recursive_directory_iterator(root)) {
        if (item.is_directory()) continue;
        const auto path = item.path().string();
        if (EndsWith(path, ".iff") || EndsWith(path, ".far"))
            files.push_back(std::filesystem::relative(item.path(), root).generic_string());
    }
    std::sort(files.begin(), files.end(),
              [](const std::string& a, const std::string& b) { return Base::CompareOrdinal(a, b) < 0; });
    for (const auto& relative : files) {
        Line("file " + Hex(relative));
        const auto path = (std::filesystem::path(root) / relative).string();
        Guard([&] {
            if (EndsWith(relative, ".iff")) {
                DumpIff(IffFile::OpenLazyReadOnly(path));
                return;
            }
            const auto archive = FarArchive::Open(path);
            for (const auto& entry : archive->Entries()) {
                Line("entry " + Hex(entry.Name) + " " + S(entry.Offset) + " " + S(entry.Size) + " " +
                     X16(Digest(archive->Read(entry))));
                if (EndsWith(entry.Name, ".iff")) Guard([&] { DumpIff(archive->ReadIff(entry, relative)); });
            }
        });
    }
}

}  // namespace

int main(int argc, char** argv) {
    if (argc >= 2 && std::string(argv[1]) == "text") {
        DumpText();
    } else if (argc >= 3 && std::string(argv[1]) == "game") {
        DumpGame(argv[2]);
    } else {
        std::fprintf(stderr, "usage: sims_dump text | game <folder>\n");
        return 2;
    }
    return 0;
}
