// The C++ half of the differential check; see Program.cs, which this mirrors line for line.
#include <algorithm>
#include <bit>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <string>
#include <string_view>
#include "Base/File.hpp"
#include <vector>

#include "SimsEngine/Formats/Behavior.hpp"
#include "SimsEngine/Formats/DrawGroup.hpp"
#include "SimsEngine/Formats/FamilyHistory.hpp"
#include "SimsEngine/Formats/Family.hpp"
#include "SimsEngine/Formats/FarArchive.hpp"
#include "SimsEngine/Formats/House.hpp"
#include "SimsEngine/Formats/HouseLayoutHistory.hpp"
#include "SimsEngine/Formats/InteractionTable.hpp"
#include "SimsEngine/Formats/LotArray.hpp"
#include "SimsEngine/Formats/MeshFile.hpp"
#include "SimsEngine/Formats/Neighbors.hpp"
#include "SimsEngine/Formats/ObjectDefinition.hpp"
#include "SimsEngine/Formats/ObjectTypeTable.hpp"
#include "SimsEngine/Formats/Palette.hpp"
#include "SimsEngine/Formats/ResourceMap.hpp"
#include "SimsEngine/Formats/SimulatorConstants.hpp"
#include "SimsEngine/Formats/SlotTable.hpp"
#include "SimsEngine/Formats/Sprite.hpp"
#include "SimsEngine/Formats/StringTable.hpp"
#include "SimsEngine/Formats/TreeLabels.hpp"
#include "SimsEngine/Formats/TypeAttributes.hpp"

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

std::string F(float value) { return S(std::bit_cast<std::int32_t>(value)); }

template <typename Range, typename Show>
std::string Join(const Range& range, const std::string& separator, const Show& show) {
    std::string out;
    bool first = true;
    for (const auto& item : range) {
        if (!first) out += separator;
        first = false;
        out += show(item);
    }
    return out;
}
template <typename Range>
std::string Join(const Range& range, const std::string& separator = ",") {
    return Join(range, separator, [](const auto& value) { return S(static_cast<long long>(value)); });
}

void DumpMesh(const Base::ReadOnlyMemory& bytes, const std::string& name) {
    const bool isText = name.size() >= 4 && Base::EqualsOrdinalIgnoreCase(std::string_view(name).substr(name.size() - 4), ".skn");
    const auto mesh = isText ? Mesh::ReadText(bytes, name) : Mesh::ReadBinary(bytes, name);
    std::string text = Hex(mesh.Name) + "," + Hex(mesh.Texture) + "," + Join(mesh.Bones, ",", Hex);
    for (const auto& f : mesh.Faces) text += ";" + S(f.A) + "," + S(f.B) + "," + S(f.C);
    for (const auto& b : mesh.Bindings)
        text += ";" + S(b.Bone) + "," + S(b.FirstVertex) + "," + S(b.VertexCount) + "," + S(b.FirstBlend) + "," + S(b.BlendCount);
    for (const auto& c : mesh.TextureCoordinates) text += ";" + F(c.X) + "," + F(c.Y);
    for (const auto& b : mesh.Blends) text += ";" + S(b.Vertex) + "," + S(b.Weight);
    for (const auto& v : mesh.Vertices)
        text += ";" + F(v.Position.X) + "," + F(v.Position.Y) + "," + F(v.Position.Z) + "," + F(v.Normal.X) + "," +
                F(v.Normal.Y) + "," + F(v.Normal.Z);
    Line("mesh " + X16(Digest(AsBytes(text))));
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
            } else if (type == "BHAV") {
                const auto bhav = Bhav::Read(file, chunk);
                text += S(bhav.Signature()) + "," + S(bhav.Type()) + "," + S(bhav.ArgumentCount()) + "," +
                        S(bhav.LocalCount()) + "," + S(bhav.TreeVersion()) + "," + S(bhav.TrailingBytes());
                for (const auto& i : bhav.Instructions())
                    text += ";" + S(i.Opcode) + "," + S(i.TrueTarget) + "," + S(i.FalseTarget) + "," + Bool(i.Breakpoint) +
                            "," + HexBytes(i.Operand);
            } else if (type == "BCON") {
                const auto bcon = Bcon::Read(file, chunk);
                text += Bool(bcon.TuningOverride) + "," + Join(bcon.Constants);
            } else if (type == "OBJD") {
                const auto objd = Objd::Read(file, chunk);
                text += S(objd.Guid()) + "," + S(objd.Version()) + "," + S(objd.TypeAttributesGuid()) + "," +
                        S(objd.ThumbnailGraphicIndex()) + "," + S(objd.ThumbnailDirectionIndex()) + "," + Join(objd.Fields());
                text += " " + Join(Objf::ActionFunctions(file, chunk, objd));
            } else if (type == "OBJf") {
                for (const auto& [guard, action] : Objf::Read(file, chunk).Functions) text += ";" + S(guard) + "," + S(action);
            } else if (type == "GLOB") {
                text += Hex(Glob::Read(file, chunk).Name);
            } else if (type == "SLOT") {
                const auto slots = SlotTable::Read(file, chunk);
                text += "v" + S(slots.Version());
                for (const auto& x : slots.Slots())
                    text += ";" + S(x.Type) + "," + F(x.X) + "," + F(x.Y) + "," + F(x.Z) + "," + S(x.Standing) + "," +
                            S(x.Sitting) + "," + S(x.Ground) + "," + S(x.Flags) + "," + S(x.SnapTargetSlot) + "," +
                            S(x.MinProximity) + "," + S(x.MaxProximity) + "," + S(x.OptimalProximity) + "," +
                            S(x.MaxSize) + "," + S(x.Reserved14) + "," + F(x.Gradient) + "," + S(x.Height) + "," +
                            S(x.Facing) + "," + S(x.Resolution);
            } else if (type == "TPRP") {
                const auto tprp = TreeParameterNames::Read(file, chunk);
                text += "v" + S(tprp.Version()) + "," + Bool(tprp.Flag()) + "," + S(tprp.Value1fc()) + "," +
                        S(tprp.Value08()) + "," + HexBytes(tprp.ParameterFlags());
                text += "|" + Join(tprp.ParameterNames(), ",", Hex) + "|" + Join(tprp.LocalNames(), ",", Hex);
            } else if (type == "TRCN") {
                const auto trcn = ConstantLabels::Read(file, chunk);
                text += "v" + S(trcn.Version());
                for (const auto& x : trcn.Entries())
                    text += ";" + S(x.Flags) + "," + S(x.Value) + "," + Hex(x.Label) + "," + Hex(x.Comment) + "," +
                            Bool(x.RangeEnabled) + "," + S(x.Low) + "," + S(x.High);
            } else if (type == "TTAB") {
                const auto ttab = InteractionTable::Read(file, chunk);
                text += "v" + S(ttab.Version()) + "," + Bool(ttab.FieldEncoded());
                for (const auto& x : ttab.Interactions())
                    text += ";" + S(x.ActionTree) + "," + S(x.GuardTree) + "," + S(x.Flags) + "," + S(x.TtaIndex) + "," +
                            S(x.AttenuationCode) + "," + F(x.AttenuationValue) + "," + S(x.AutonomyThreshold) + "," +
                            S(x.JoiningIndex) + ":" + Join(x.Motives, "/", [](const MotiveAdvertisement& m) {
                                return S(m.Minimum) + "," + S(m.Delta) + "," + S(m.Personality);
                            });
            } else if (type == "Arry") {
                const auto array = LotArray::Read(file, chunk);
                text += Bool(array.OldLayout()) + "," + S(array.Field0()) + "," + S(array.Field1()) + "," + S(array.Rows()) +
                        "," + S(array.Width()) + "," + S(array.ElementSize()) + "," + Bool(array.RunLengthCoded()) + "," +
                        X(Digest(array.Data()));
                if (!array.OldLayout() && array.ElementSize() > 0) text += "," + X(Digest(array.ToChunkData(array.Data())));
            } else if (type == "objt") {
                const auto types = ObjectTypeTable::Read(file, chunk);
                text += "v" + S(types.Version());
                for (const auto& x : types.Entries())
                    text += ";" + S(x.Guid) + "," + S(x.TreeValue0) + "," + S(x.TreeValue1) + "," + S(x.TypeIndex) + "," +
                            S(x.ObjectType) + "," + Hex(x.Name) + "," + S(x.Field0x8C);
                text += " w" + X(Digest(types.Write(false, "tjbo")));
            } else if (type == "FCNS") {
                const auto constants = SimulatorConstants::Read(file, chunk);
                for (const auto& x : constants.Entries())
                    text += ";" + Hex(x.Name) + "," + F(x.Value) + "," + Hex(x.Description);
            } else if (type == "HOUS" && (chunk.Id != 1 || data.Length() < 1)) {
                return;
            } else if (type == "HOUS") {
                const auto house = House::Read(file, chunk);
                text += S(house.Version()) + "," + S(house.StoredFlags()) + "," + S(house.Global6F0088()) + "," +
                        S(house.Global6F0080()) + "," + S(house.Global6F0084()) + "," +
                        (house.CameraRotation() ? S(*house.CameraRotation()) : "") + "," + S(house.Field0x18()) + "," +
                        Bool(house.Flag0x51()) + "," + (house.RoofPitch() ? F(*house.RoofPitch()) : "") + "," +
                        Hex(house.RoofName().value_or("")) + "," + S(house.RoofOffset());
                const auto history = HouseLayoutHistory::Read(file, 7);
                text += " s" + (history ? S(history->Score()) : "");
            } else if (type == "TATT") {
                const auto attributes = TypeAttributes::Read(file, chunk);
                text += "v" + S(attributes.Version());
                for (const auto& [guid, values] : attributes.AttributesByGuid()) text += ";" + S(guid) + ":" + Join(values);
                text += " w" + X(Digest(attributes.Write())) + "," + X(Digest(attributes.Write(false, true)));
            } else if (type == "NBRS") {
                const auto neighbors = Neighbors::ReadRecoveringSupportedPrefix(file, chunk);
                text += "v" + S(neighbors.Version()) + "," + S(neighbors.SlotCount()) + "," + Bool(neighbors.IsComplete()) +
                        "," + S(neighbors.CompleteSlotPrefix());
                for (const auto& n : neighbors.Entries()) {
                    text += ";" + S(n.Slot) + "," + S(n.RecordVersion) + "," + Hex(n.Name.value_or("")) + "," +
                            S(n.Field0x1C) + "," + S(n.NeighborId) + "," + S(n.Guid) + "," + S(n.StoredFormat) + "," +
                            S(n.PersonDataTrailingWord);
                    text += ":" + (n.PersonData ? Join(*n.PersonData) : "");
                    for (const auto& [other, values] : n.Relationships) text += "/" + S(other) + "=" + Join(values);
                }
                text += " w" + X(Digest(neighbors.WriteChunkData(false))) + "," + X(Digest(neighbors.WriteChunkData(true)));
            } else if (type == "NGBH") {
                const auto ngbh = NeighborhoodData::Read(file, chunk);
                text += "v" + S(ngbh.Version()) + "," + Join(ngbh.Data()) + "," + HexBytes(ngbh.TrailingBytes());
                for (const auto& [id, items] : ngbh.Inventories())
                    text += ";" + S(id) + ":" + Join(items, "/", [](const NeighborhoodData::InventoryItem& x) {
                        return S(x.Type) + "," + S(x.GUID) + "," + S(x.Count);
                    });
                text += " w" + X(Digest(ngbh.Write()));
            } else if (type == "FAMI") {
                const auto family = Family::Read(file, chunk);
                text += S(family.Version()) + "," + S(family.HouseNumber()) + "," + Hex(family.Name().value_or("")) + "," +
                        S(family.FamilyNumber()) + "," + S(family.Budget()) + "," + S(family.Value()) + "," +
                        S(family.Field0x120()) + "," + S(family.Flags()) + "," + S(family.Field0x13C());
                text += "|" + Join(family.Members()) + "|" + Join(family.Field0x14E());
                text += " w" + X(Digest(family.Write(chunk.Id))) + "," +
                        X(Digest(family.WithMember(5).WithBudget(7).Write(1, true)));
            } else if (type == "FAMh") {
                const auto history = FamilyHistory::Read(file, chunk);
                text += "v" + S(history.Version());
                for (const auto& x : history.Entries())
                    text += ";" + Join(x.Values0x00) + "|" + Join(x.Values0x10) + "|" + Join(x.Values0x18) + "|" +
                            Join(x.Values0x28) + "|" + Join(x.Values0x40) + "|" + Join(x.Values0x48);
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
        if (EndsWith(path, ".iff") || EndsWith(path, ".far") || EndsWith(path, ".skn") || EndsWith(path, ".bmf"))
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
            if (!EndsWith(relative, ".far")) {
                DumpMesh(Base::ReadAllBytes(path), relative);
                return;
            }
            const auto archive = FarArchive::Open(path);
            for (const auto& entry : archive->Entries()) {
                Line("entry " + Hex(entry.Name) + " " + S(entry.Offset) + " " + S(entry.Size) + " " +
                     X16(Digest(archive->Read(entry))));
                if (EndsWith(entry.Name, ".iff"))
                    Guard([&] { DumpIff(archive->ReadIff(entry, relative)); });
                else if (EndsWith(entry.Name, ".skn") || EndsWith(entry.Name, ".bmf"))
                    Guard([&] { DumpMesh(archive->Read(entry), entry.Name); });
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
