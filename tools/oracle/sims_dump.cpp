// The C++ half of the differential check; see Program.cs, which this mirrors line for line.
#include <algorithm>
#include <bit>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <string>
#include <map>
#include <unordered_map>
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
#include "SimsEngine/Content/CharacterSearchPath.hpp"
#include "SimsEngine/Content/GlobalLibrary.hpp"
#include "SimsEngine/Content/ObjectRegistry.hpp"
#include "SimsEngine/Formats/AnimationCurves.hpp"
#include "SimsEngine/Formats/CareerCatalog.hpp"
#include "SimsEngine/Formats/CharacterData.hpp"
#include "SimsEngine/Formats/FscSequence.hpp"
#include "SimsEngine/Formats/LotObjects.hpp"
#include "SimsEngine/Formats/SimulationState.hpp"

using namespace SimsEngine::Formats;

// sound_dump.cpp
void DumpSound(const std::string& game, const std::string& sessionDirectory, const std::string& namesPath);
// world_dump.cpp
void DumpCoverage(const std::string& root);
void DumpWorld(const std::string& root);
void DumpCutaway(const std::string& root);
void DumpSpriteParts(const std::string& root);
void DumpVoxel(const std::string& root);
void DumpShelter(const std::string& game);
void DumpLotScene(const std::string& game, const std::string& work);
// sim_dump.cpp
void DumpSim(const std::string& game);
// anim_dump.cpp
void DumpAnim(const std::string& game);
void DumpCatalogPages(const std::string& game, const std::string& session);
void DumpPanels(const std::string& game, const std::string& work);
void DumpBootstrap(const std::string& game);
void DumpNeighborhood(const std::string& game, const std::string& work);
void DumpProfiles(const std::string& game, const std::string& work);
void DumpAudio(const std::string& game, const std::string& work, const std::string& namesPath);
void DumpAppearance(const std::string& game, const std::string& work);
void DumpAvatar(const std::string& game);
void DumpCatalogArt(const std::string& game);
// scene_dump.cpp
void DumpScene();
// foundation_dump.cpp
void DumpFoundations();
// roof_dump.cpp
void DumpRoofImages();
void DumpSort();
void DumpLeaf();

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
                Line("entry " + Hex(std::string(entry.Name)) + " " + S(entry.Offset) + " " + S(entry.Size) + " " +
                     X16(Digest(archive->Read(entry))));
                if (EndsWith(std::string(entry.Name), ".iff"))
                    Guard([&] { DumpIff(archive->ReadIff(entry, relative)); });
                else if (EndsWith(std::string(entry.Name), ".skn") || EndsWith(std::string(entry.Name), ".bmf"))
                    Guard([&] { DumpMesh(archive->Read(entry), std::string(entry.Name)); });
            }
        });
    }
}

// Lot, character, career and sequence formats. Mirrors LotDump.cs.
std::string Opt(const std::optional<std::string>& value) { return Hex(value.value_or("")); }
template <typename T>
std::string Num(const std::optional<T>& value) { return value ? S(static_cast<long long>(*value)) : ""; }
std::string Fs(const std::vector<float>& values) { return Join(values, ",", F); }
std::string X16Text(const std::string& text) { return X16(Digest(AsBytes(text))); }

struct Source {
    std::string Name;
    std::function<IffFile()> Iff;
    std::function<Base::ReadOnlyMemory()> Bytes;
};
using Definitions = std::unordered_map<std::uint32_t, Objd>;
using Curves = std::map<std::string, std::function<Base::ReadOnlyMemory()>, Base::OrdinalIgnoreCaseLess>;

void DumpCharacter(const std::string& name, const Base::ReadOnlyMemory& bytes, const Curves& curves) {
    const auto data = EndsWith(name, ".cmx") ? CharacterData::ReadText(bytes, name) : CharacterData::ReadBinary(bytes, name);
    const auto pairs = [](const std::vector<PropertyPair>& values) {
        return Join(values, "/", [](const PropertyPair& p) { return Hex(p.Name) + "=" + Hex(p.Value); });
    };
    std::string text;
    for (const auto& s : data.Skeletons) {
        text += "S" + Hex(s.Name);
        for (const auto& b : s.Bones)
            text += ";" + Hex(b.Name) + "," + Hex(b.Parent) + "," + pairs(b.Properties) + "," + F(b.Translation.X) + "," +
                    F(b.Translation.Y) + "," + F(b.Translation.Z) + "," + F(b.Rotation.X) + "," + F(b.Rotation.Y) + "," +
                    F(b.Rotation.Z) + "," + F(b.Rotation.W) + "," + Join(b.Integers) + "," + Fs(b.Floats) + "," +
                    S(b.WiggleLengthBits());
    }
    for (const auto& a : data.Appearances) {
        text += "A" + Hex(a.Name) + "," + Join(a.Integers);
        for (const auto& b : a.Bindings) text += ";" + Hex(b.Bone) + "," + Hex(b.Mesh) + "," + Join(b.Integers);
    }
    for (const auto& a : data.Animations) {
        text += "M" + Hex(a.Name) + "," + Hex(a.CurveName) + "," + Fs(a.Floats) + "," + S(a.Integer) + "," +
                S(a.TranslationCount) + "," + S(a.RotationCount) + "," + S(a.PlaybackFrameCount());
        for (const auto& m : a.Motions)
            text += ";" + Hex(m.Name) + "," + S(m.FrameCount) + "," + F(m.Float) + "," + Join(m.Integers) + "," +
                    pairs(m.Properties) + "," + Join(m.Events, "|", [&](const MotionEvent& e) {
                        return S(e.Time) + ":" + pairs(e.Properties);
                    });
    }
    Line("character " + Hex(name) + " " + X16Text(text));
    for (const auto& a : data.Animations) {
        const auto found = curves.find(a.CurveName + ".cfp");
        if (found == curves.end()) continue;
        Guard([&] {
            const auto curve = AnimationCurveFile::Read(found->second(), a.CurveName, a.TranslationCount, a.RotationCount);
            Line("curve " + Hex(a.CurveName) + " " + X16Text(Fs(curve.Translations) + "|" + Fs(curve.Rotations)));
        });
    }
}

std::string State(const std::optional<ObjectState>& optional) {
    if (!optional) return "-";
    const auto& state = *optional;
    std::string text = Join(state.Values0x108) + "," + S(state.Value0x110) + "," + Num(state.Value0x114) + "," +
                       Join(state.Attributes) + "," + Join(state.Temps) + "," + Join(state.Data) + "," + S(state.StackSize);
    for (const auto& f : state.Stack)
        text += ";f" + S(f.StackObject) + "," + S(f.Tree) + "," + S(f.Node) + "," + Join(f.Parameters) + "," +
                Join(f.Locals) + "," + S(f.Value0x08) + "," + S(f.CodeOwner);
    for (const auto& r : state.Relationships) text += !r ? ";r-" : ";r" + S(r->Value0x0C) + ":" + Join(r->Values);
    text += ";" + Join(state.Slots) + ";" + Join(state.Values0x34) + ";" + Num(state.ManagerFlags);
    if (state.Person) {
        const auto& p = *state.Person;
        const auto& c = p.Character;
        const auto pair = [](const PersonCharacter::Pair& x) { return Hex(x.first) + "=" + Hex(x.second); };
        text += ";P" + S(c.Value0xA4) + "," + S(c.Value0xA0) + "," + Join(c.Parts, ",", pair) + "," +
                Join(c.ExtraParts, ",", pair) + "," + Join(c.Names, ",", Hex) + "," + Num(c.Value0x190) + "," + Fs(c.Values);
        text += ";" + Fs(p.Values0x78C) + ";" + Fs(p.Values0x7CC) + ";" + Join(p.PersonData) + ";" + S(p.Count0xAF0);
        std::vector<PersonAction> actions{p.First, p.Second};
        actions.insert(actions.end(), p.Actions.begin(), p.Actions.end());
        for (const auto& a : actions)
            text += ";a" + S(a.Value0x00) + "," + S(a.Id) + "," + S(a.Person) + "," + S(a.Object0x08) + "," +
                    S(a.Object0x0C) + "," + S(a.Value0x10) + "," + Join(a.Values0x14) + "," + S(a.Value0x1C) + "," +
                    S(a.Value0x20) + "," + F(a.Value0x24) + "," + S(a.Flags);
        for (const auto& o : p.Objects) text += ";o" + S(o.Object) + "," + S(o.Value) + "," + Bool(o.Flag);
        for (const auto& v : p.Values) text += ";v" + S(v.Value) + "," + F(v.First) + "," + F(v.Second);
    }
    if (state.MultiTile) {
        const auto& m = *state.MultiTile;
        text += ";T" + S(m.Value0x1A0) + "," + S(m.Value0x1A4) + "," + Num(m.Value0x1A8) + "," + S(m.Value0x194) + "," +
                S(m.Value0x198) + "," + S(m.Value0x19C) + "," + S(m.LeadObject) + "," +
                (m.PortalValues ? Fs(*m.PortalValues) : "");
    }
    return text;
}

void DumpLot(const std::string& name, const IffFile& file, const IffChunk& chunk, const ObjectTypeTable* types,
             const Definitions& definitions, bool probe) {
    const LotObjects::Definitions find = [&](std::uint32_t guid) -> std::optional<Objd> {
        const auto found = definitions.find(guid);
        if (found == definitions.end()) return std::nullopt;
        return found->second;
    };
    const auto lot = LotObjects::Read(file, chunk, types, find, probe);
    Line("objm " + Hex(name) + " " + Bool(probe) + " " + S(lot.Version()) + "," + Bool(lot.FieldCoded()) + "," +
         S(lot.Object0xA8()) + "," + Join(lot.ObjectList0x38()) + "," + Opt(lot.Name()) + "," + S(lot.UnreadBytes()) + "," +
         S(static_cast<long long>(lot.Objects().size())));
    for (const auto& item : lot.Objects()) {
        const auto& h = item.Head;
        const auto head = !h ? std::string("-")
                             : Join(h->Values0x108) + "," + S(h->Value0x110) + "," + Num(h->Value0x114) + "," +
                                   Join(h->Attributes) + "," + Join(h->Temps) + "," + Join(h->Data);
        Line(" o " + S(item.ObjectId) + "," + S(item.TypeIndex) + "," + S(item.StateOffset) + "," + S(item.BlockEnd) + "," +
             X(Digest(item.State)) + "," + X(Digest(item.StateBytes)) + "," + X(Digest(AsBytes(head))) + "," +
             X(Digest(AsBytes(State(item.Decoded)))) + "," + Bool(!item.Decoded));
    }
    if (probe || !types) return;
    std::unordered_map<std::int16_t, LotObjects::ClassInfo> classes;
    for (const auto& entry : types->Entries()) {
        const auto definition = find(entry.Guid);
        if (!definition) continue;
        if (const auto objectClass = LotObjects::ClassOf(*definition))
            classes[entry.TypeIndex] = {*objectClass, LotObjects::IsPlaceholder(entry.Guid)};
    }
    for (const bool swap : {false, true})
        Line(" w " + X(Digest(LotObjects::Write(lot, swap, "Mjbo", [&](std::int16_t index) { return classes.at(index); }))));
    std::unordered_map<std::int16_t, std::uint32_t> flags;
    for (const auto& item : lot.Objects())
        if (!flags.try_emplace(item.ObjectId, 5).second) throw Base::ArgumentException("duplicate key");
    Line(" m " + X(Digest(LotObjects::WriteManagerFlags(lot.Objects(), chunk, flags))));
}

void DumpCareers(const std::string& name, const IffFile& file) {
    const auto catalog = CareerCatalog::Read(std::make_shared<const IffFile>(file));
    std::string text = Join(catalog.CareerTable());
    for (const int id : catalog.CareerTable()) {
        const auto career = static_cast<std::int16_t>(id);
        text += ";" + Opt(catalog.TrackName(career));
        for (std::int16_t level = -1; level <= 11; level++) {
            text += "|" + Opt(catalog.JobTitle(career, level)) + "," + Opt(catalog.JobOffer(career, level)) + "," +
                    Opt(catalog.JobString(career, level, 1));
            for (std::int16_t field = 0; field <= 22; field++) text += "," + Num(catalog.JobData(career, level, field));
            for (const bool female : {false, true}) {
                std::string mesh, skin;
                const bool found = catalog.TryGetCareerUniform(career, level, female, mesh, skin);
                text += std::string(",") + Bool(found) + "," + Hex(mesh) + "," + Hex(skin);
                for (const auto kind : {JobTextKind::Title, JobTextKind::Description, JobTextKind::Offer})
                    for (const std::uint8_t language : {1, 2})
                        text += "," + Opt(catalog.JobText(career, level, kind, female, language));
            }
        }
    }
    for (int grade = -1; grade < 8; grade++) text += ";" + Opt(catalog.GradeString(grade, 1));
    Line("careers " + Hex(name) + " " + X16Text(text) + " " + S(static_cast<long long>(catalog.CareerTable().size())));
}

void DumpLotChunks(const std::string& name, const IffFile& file, const Definitions& definitions) {
    const bool careers = !file.OfType(ResourceType::Parse("CARR")).empty();
    for (const auto& chunk : file.Chunks()) {
        const auto type = chunk.Type.ToString();
        if (type == "SIMI") {
            Guard([&] {
                const auto s = SimulationState::Read(file, chunk);
                std::string text = S(s.Version()) + "," + Bool(s.Swap()) + "," + Join(s.Globals()) + "," +
                                   Num(s.StoredGlobal16()) + "," + S(s.Field0x98()) + "," + S(s.Field0x1A8()) + "," +
                                   S(s.Field0x90()) + "," + S(s.Field0xAC()) + "," + S(s.StoredTime()) + "," +
                                   S(s.Field0x94()) + "," + S(s.Field0x9C()) + "," + S(s.Field0xA0()) + "," +
                                   S(s.Field0xA4());
                for (const auto& day : s.BudgetDays()) text += std::string(";") + Bool(day.Valid) + ":" + Join(day.Values);
                Line("simi " + Hex(name) + " " + X16Text(text) + " w" + X16(Digest(s.WriteChunkData())));
            });
        } else if (type == "ObjM") {
            const auto tables = file.OfType(ResourceType::Parse("objt"));
            std::optional<ObjectTypeTable> types;
            if (!tables.empty()) Guard([&] { types = ObjectTypeTable::Read(file, *tables.front()); });
            for (const bool probe : {false, true})
                Guard([&] { DumpLot(name, file, chunk, types ? &*types : nullptr, definitions, probe); });
        }
    }
    if (careers) Guard([&] { DumpCareers(name, file); });
}

void DumpLots(const std::string& root) {
    std::vector<std::string> files;
    for (const auto& item : std::filesystem::recursive_directory_iterator(root)) {
        if (item.is_directory()) continue;
        files.push_back(std::filesystem::relative(item.path(), root).generic_string());
    }
    std::sort(files.begin(), files.end(),
              [](const std::string& a, const std::string& b) { return Base::CompareOrdinal(a, b) < 0; });
    std::vector<Source> sources;
    for (const auto& relative : files) {
        const auto path = (std::filesystem::path(root) / relative).string();
        if (EndsWith(relative, ".far")) {
            Guard([&] {
                const auto archive = FarArchive::Open(path);
                for (const auto& entry : archive->Entries()) {
                    Source source{relative + ":" + std::string(entry.Name), nullptr, [archive, entry] { return archive->Read(entry); }};
                    if (EndsWith(std::string(entry.Name), ".iff"))
                        source.Iff = [archive, entry, relative] { return archive->ReadIff(entry, relative); };
                    sources.push_back(std::move(source));
                }
            });
        } else {
            Source source{relative, nullptr, [path] { return Base::ReadOnlyMemory(Base::ReadAllBytes(path)); }};
            if (EndsWith(relative, ".iff")) source.Iff = [path] { return IffFile::OpenLazyReadOnly(path); };
            sources.push_back(std::move(source));
        }
    }

    Definitions definitions;
    Curves curves;
    for (const auto& source : sources) {
        if (EndsWith(source.Name, ".cfp"))
            curves.try_emplace(source.Name.substr(source.Name.find_last_of("/\\:") + 1), source.Bytes);
        if (!source.Iff) continue;
        try {
            const auto file = source.Iff();
            for (const auto* chunk : file.OfType(ResourceType::Objd)) {
                try {
                    const auto definition = Objd::Read(file, *chunk);
                    definitions.try_emplace(definition.Guid(), definition);
                } catch (const ResourceFormatException&) {
                }
            }
        } catch (const std::exception&) {
        }
    }
    Line("definitions " + S(static_cast<long long>(definitions.size())) + " curves " +
         S(static_cast<long long>(curves.size())));

    for (const auto& source : sources) {
        if (source.Iff) {
            Guard([&] { DumpLotChunks(source.Name, source.Iff(), definitions); });
        } else if (EndsWith(source.Name, ".cmx") || EndsWith(source.Name, ".bcf")) {
            Guard([&] { DumpCharacter(source.Name, source.Bytes(), curves); });
        } else if (EndsWith(source.Name, ".fsc")) {
            Guard([&] {
                const auto bytes = source.Bytes();
                const auto q = FscSequence::Read(bytes.Span(), source.Name);
                std::string text = Hex(q.VersionCode()) + "," + S(q.MasterVolume()) + "," + S(q.Priority()) + "," +
                                   S(q.Min()) + "," + S(q.Max()) + "," + S(q.Rows()) + "," + S(q.Columns()) + "," +
                                   S(q.Tempo()) + "," + S(q.BeatsPerBar()) + "," + S(q.SelX()) + "," + S(q.SelY()) + "," +
                                   S(q.QuanX()) + "," + S(q.QuanY()) + "," + S(q.DiffX()) + "," + S(q.DiffY()) + "|" +
                                   Join(q.RandomJumpPoints());
                for (const auto& n : q.Notes())
                    text += ";" + S(n.Volume) + "," + Bool(n.Rand) + "," + S(n.LrPan) + "," + S(n.FbPan) + "," +
                            Bool(n.Rand2) + "," + S(n.Fin) + "," + S(n.Fout) + "," + S(n.Delay) + "," + Bool(n.Rand3) + "," +
                            S(n.Loop) + "," + Bool(n.Loop2) + "," + S(n.Quant) + "," + S(n.Prob) + "," + S(n.PitchL) + "," +
                            S(n.PitchR) + "," + Bool(n.Fast) + "," + S(n.GroupId) + "," + Bool(n.Stereo) + "," +
                            Hex(n.Filename);
                Line("fsc " + Hex(source.Name) + " " + text);
            });
        }
    }
}

// Mirrors ContentDump.cs.
void DumpContent(const std::string& root) {
    using namespace SimsEngine::Content;
    const auto registry = ObjectRegistry::Scan(root);
    const auto library = GlobalLibrary::Open(root);
    const auto rel = [&](std::string path) {
        for (auto at = path.find(root); at != std::string::npos; at = path.find(root, at + 1)) path.replace(at, root.size(), "$");
        return Hex(path);
    };
    const auto maybe = [](const std::optional<std::string>& value) { return value ? Hex(*value) : std::string("-"); };
    static constexpr const char* scans[] = {"Objects", "UserObjects", "People", "Downloads", "LivinLarge", "HouseParty",
                                            "HotDate", "Vacation", "Deluxe", "Unleashed", "Superstar", "ExpansionShared",
                                            "NpcDate", "Spellbound", "FanExpansion"};
    Line("mask " + S(registry->GameEditionMask()) + " entries " + S(static_cast<long long>(registry->Entries().size())) +
         " guids " + S(static_cast<long long>(registry->ByGuid().Count())) + " global " +
         (library->Folder() ? rel(*library->Folder()) : std::string("-")));
    for (const auto& [scan, folder] : registry->Folders()) Line(std::string("folder ") + scans[static_cast<int>(scan)] + " " + rel(folder));
    for (const auto& [scan, archive] : registry->Archives()) Line(std::string("archive ") + scans[static_cast<int>(scan)] + " " + rel(archive));
    for (const auto& [source, error] : registry->Unreadable()) Line("unreadable " + rel(source));
    for (const auto& issue : registry->TuningIssues) Line("tuning " + rel(issue));
    for (const auto& [guid, entry] : registry->ByGuid()) Line("guid " + S(guid) + " " + S(entry->Index));
    for (const auto& entry : registry->Entries()) {
        std::string text = "e " + S(entry->Index) + " " + scans[static_cast<int>(entry->Scan)] + " " + rel(entry->Source) +
                           " " + S(entry->Chunk->Id) + " " + S(entry->Guid()) + " " + maybe(entry->SemiGlobal) + " " +
                           Bool(entry->HasNoMasterInteractionTable());
        text += " " + maybe(entry->CatalogString(0, 1));
        text += " " + maybe(entry->CatalogString(1, 2));
        try {
            text += " f " + Join(entry->ActionFunctions());
        } catch (const ResourceFormatException&) {
            text += " f-";
        }
        const auto master = registry->FindAlternativeType(*entry);
        text += " alt " + (master ? S(master->Guid()) : "");
        try {
            const auto scope = library->ScopeOf(*entry);
            const auto table = entry->FindInteractionTable(scope ? &*scope : nullptr, 1, master);
            std::string names;
            if (table)
                for (const auto& i : table->Interactions())
                    names += ";" + S(i.ActionTree) + "," + S(i.GuardTree) + "," + maybe(i.Name) + "," + S(i.AttenuationCode) +
                             "," + F(i.AttenuationValue) + "," + Join(i.Motives, "/", [](const MotiveAdvertisement& m) {
                                 return S(m.Minimum) + "," + S(m.Delta) + "," + S(m.Personality);
                             });
            text += " t " + (table ? X(Digest(AsBytes(names))) : std::string("-"));
            if (scope) {
                std::string trees;
                for (const std::int16_t id : {0x100, 0x101, 0x102, 0x1000, 0x1001, 0x1002, 0x2000, 0x2001}) {
                    const auto tree = scope->Find(id);
                    const auto constants = scope->Constants(static_cast<std::uint16_t>(id), true);
                    trees += ";" + (tree ? S(static_cast<long long>(tree->Instructions().size())) : "") + "," +
                             (constants ? Join(*constants, "/") : std::string("-"));
                }
                trees += ";" + S(scope->FindNamedTree("main")) + "," + S(scope->FindNamedTree("Init")) + "," +
                         (scope->ObjectKey ? S(*scope->ObjectKey) : "") + "," + S(scope->AnimationTableId);
                const auto bytes = scope->StringTableBytes(0x1000, 301, 1, 1);
                trees += ";" + (bytes ? HexBytes(*bytes) : std::string("-"));
                text += " s " + X(Digest(AsBytes(trees)));
            }
        } catch (const ResourceFormatException&) {
            text += " t!";
        }
        Line(text);
    }
    for (const auto& [name, error] : library->Missing) Line("missing " + Hex(name));
    const std::pair<const char*, CharacterSearchPath::Pointer> paths[] = {
        {"skins", CharacterSearchPath::Skins(root, registry.get())},
        {"textures", CharacterSearchPath::Textures(root, registry.get())},
        {"animation", CharacterSearchPath::Animation(root, registry.get())},
        {"plain", CharacterSearchPath::Skins(root)}};
    for (const auto& [kind, path] : paths) {
        Line(std::string(kind) + " folders " + S(static_cast<long long>(path->Folders().size())) + " files " +
             S(static_cast<long long>(path->Files().size())) + " shadowed " + S(static_cast<long long>(path->Shadowed().size())));
        for (const auto& [folder, sources] : path->Folders()) Line(" d " + Hex(folder) + " " + Join(sources, ",", rel));
        for (const auto& file : path->Files()) Line(" f " + Hex(file.Name()) + " " + Hex(file.Folder()) + " " + rel(file.Source()));
        for (const std::string extension : {".cmx", ".BCF", ".bmp"})
            Line(" x " + extension + " " + Join(path->OfExtension(extension), ",", [](const CharacterFile* f) { return Hex(f->Name()); }));
        std::uint64_t total = 0;
        for (std::size_t index = 0; index < path->Files().size(); index += 97)
            total = total * 31 + Digest(path->Files()[index].Read());
        Line(" r " + X(total));
    }
}

}  // namespace

int main(int argc, char** argv) {
    if (argc >= 2 && std::string(argv[1]) == "text") {
        DumpText();
    } else if (argc >= 3 && std::string(argv[1]) == "game") {
        DumpGame(argv[2]);
    } else if (argc >= 3 && std::string(argv[1]) == "lots") {
        DumpLots(argv[2]);
    } else if (argc >= 5 && std::string(argv[1]) == "sound") {
        DumpSound(argv[2], argv[3], argv[4]);
    } else if (argc >= 3 && std::string(argv[1]) == "roofs") {
        DumpCoverage(argv[2]);
    } else if (argc >= 4 && std::string(argv[1]) == "lotscene") {
        DumpLotScene(argv[2], argv[3]);
    } else if (argc >= 3 && std::string(argv[1]) == "shelter") {
        DumpShelter(argv[2]);
    } else if (argc >= 3 && std::string(argv[1]) == "voxel") {
        DumpVoxel(argv[2]);
    } else if (argc >= 3 && std::string(argv[1]) == "spriteparts") {
        DumpSpriteParts(argv[2]);
    } else if (argc >= 3 && std::string(argv[1]) == "cutaway") {
        DumpCutaway(argv[2]);
    } else if (argc >= 3 && std::string(argv[1]) == "world") {
        DumpWorld(argv[2]);
    } else if (argc >= 2 && std::string(argv[1]) == "leaf") {
        DumpLeaf();
    } else if (argc >= 2 && std::string(argv[1]) == "sort") {
        DumpSort();
    } else if (argc >= 2 && std::string(argv[1]) == "roofs-images") {
        DumpRoofImages();
    } else if (argc >= 2 && std::string(argv[1]) == "foundations") {
        DumpFoundations();
    } else if (argc >= 2 && std::string(argv[1]) == "scene") {
        DumpScene();
    } else if (argc >= 3 && std::string(argv[1]) == "anim") {
        DumpAnim(argv[2]);
    } else if (argc >= 3 && std::string(argv[1]) == "catalogart") {
        DumpCatalogArt(argv[2]);
    } else if (argc >= 3 && std::string(argv[1]) == "avatar") {
        DumpAvatar(argv[2]);
    } else if (argc >= 5 && std::string(argv[1]) == "audio") {
        DumpAudio(argv[2], argv[3], argv[4]);
    } else if (argc >= 4 && std::string(argv[1]) == "profiles") {
        DumpProfiles(argv[2], argv[3]);
    } else if (argc >= 4 && std::string(argv[1]) == "neighborhood") {
        DumpNeighborhood(argv[2], argv[3]);
    } else if (argc >= 3 && std::string(argv[1]) == "bootstrap") {
        DumpBootstrap(argv[2]);
    } else if (argc >= 4 && std::string(argv[1]) == "panels") {
        DumpPanels(argv[2], argv[3]);
    } else if (argc >= 4 && std::string(argv[1]) == "appearance") {
        DumpAppearance(argv[2], argv[3]);
    } else if (argc >= 4 && std::string(argv[1]) == "catalogpages") {
        DumpCatalogPages(argv[2], argv[3]);
    } else if (argc >= 3 && std::string(argv[1]) == "sim") {
        DumpSim(argv[2]);
    } else if (argc >= 3 && std::string(argv[1]) == "content") {
        DumpContent(argv[2]);
    } else {
        std::fprintf(stderr, "usage: sims_dump text | game <folder>\n");
        return 2;
    }
    return 0;
}
