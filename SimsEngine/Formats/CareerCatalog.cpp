#include "SimsEngine/Formats/CareerCatalog.hpp"

#include <algorithm>

#include "SimsEngine/Formats/StringTable.hpp"

namespace SimsEngine::Formats {

namespace {
constexpr auto CarrType = ResourceType::Parse("CARR");

class FieldDecoder {
public:
    FieldDecoder(Base::ByteSpan bytes, int start, const std::string& source, const std::string& chunk)
        : bytes_(bytes), source_(source), chunk_(chunk), byte_(start) {}

    int ReadInt32() {
        static constexpr int widths[] = {6, 11, 21, 32};
        if (ReadBit() == 0) return 0;
        const auto selector = static_cast<int>(ReadBits(2));
        const auto width = widths[selector];
        const auto raw = ReadBits(width);
        const auto shift = 32 - width;
        return static_cast<std::int32_t>(raw << shift) >> shift;
    }

    std::string ReadString(bool nextField) {
        const int startAt = bit_ == 0 || bit_ == 8 ? byte_ : byte_ + 1;
        if (startAt < 0 || startAt >= Length()) throw Error(startAt, "missing career string");
        const auto from = bytes_.subspan(startAt);
        const auto found = std::find(from.begin(), from.end(), std::uint8_t{0});
        if (found == from.end()) throw Error(startAt, "unterminated career string");
        const auto end = static_cast<int>(found - from.begin());
        auto value = ResourceReader::Latin1(from.first(end));
        int after = startAt + end + 1;
        if ((after & 1) != 0) after++;
        if (after > Length()) throw Error(after, "career string padding runs past the chunk");
        byte_ = after;
        bit_ = nextField ? 0 : 8;
        return value;
    }

private:
    int Length() const { return static_cast<int>(bytes_.size()); }
    ResourceFormatException Error(int offset, const std::string& problem) const {
        return ResourceFormatException(source_, chunk_, offset, problem);
    }
    std::uint32_t ReadBits(int count) {
        std::uint32_t value = 0;
        for (int i = 0; i < count; i++) value = (value << 1) | ReadBit();
        return value;
    }
    std::uint32_t ReadBit() {
        if (byte_ >= Length()) throw Error(byte_, "truncated field-encoded career data");
        // bit_ is 8 right after a string; C# then shifts by -1, which reads bit 31 of the byte: always 0.
        const auto value = static_cast<std::uint32_t>((bytes_[byte_] >> ((7 - bit_) & 31)) & 1);
        if (++bit_ == 8) {
            bit_ = 0;
            byte_++;
        }
        return value;
    }

    Base::ByteSpan bytes_;
    std::string source_;
    std::string chunk_;
    int byte_;
    int bit_ = 0;
};
}  // namespace

const CareerCatalog::Track* CareerCatalog::FindTrack(std::int16_t career) const {
    const auto found = tracks_.find(career);
    return found == tracks_.end() ? nullptr : &found->second;
}

std::optional<std::string> CareerCatalog::TrackName(std::int16_t career) const {
    const auto* track = FindTrack(career);
    if (!track) return std::nullopt;
    return track->Name;
}

std::optional<std::string> CareerCatalog::JobTitle(std::int16_t career, std::int16_t level) const {
    const auto* track = FindTrack(career);
    if (!track || level < 0 || level >= static_cast<int>(track->JobNames.size())) return std::nullopt;
    return track->JobNames[level];
}

std::optional<std::string> CareerCatalog::JobOffer(std::int16_t career, int level) const {
    const auto* track = FindTrack(career);
    if (!track) return std::nullopt;
    const auto count = static_cast<int>(track->JobNames.size());
    const auto job = count == 0 ? std::string() : track->JobNames[std::clamp(level, 0, count - 1)];
    return track->Name + " career track for a " + job + ".";
}

std::optional<std::string> CareerCatalog::JobString(std::int16_t career, int index, std::uint8_t language) const {
    const auto* track = FindTrack(career);
    if (!track || index < 0) return std::nullopt;
    const auto& file = track->Strings ? *track->Strings : *file_;
    const auto* chunk = file.Find(ResourceType::Str, static_cast<std::uint16_t>(career));
    if (!chunk) return std::nullopt;
    const auto& strings = StringTable::CachedLanguage(file, *chunk, language);
    if (index >= static_cast<int>(strings.size())) return std::nullopt;
    return strings[index];
}

std::optional<std::string> CareerCatalog::JobText(std::int16_t career, int level, JobTextKind kind, bool female,
                                                  std::uint8_t language) const {
    const auto* track = FindTrack(career);
    if (!track || level < 0 || level >= static_cast<int>(track->Levels.size())) return std::nullopt;
    const auto& file = track->Strings ? *track->Strings : *file_;
    const auto* chunk = file.Find(ResourceType::Str, static_cast<std::uint16_t>(career));
    if (!chunk) return std::nullopt;
    const auto& strings = StringTable::CachedLanguage(file, *chunk, language);
    const auto at = [&](int index) -> std::optional<std::string> {
        if (index < 0 || index >= static_cast<int>(strings.size())) return std::nullopt;
        return strings[index];
    };
    const auto pick = [&](int male, int femaleIndex) {
        const auto other = at(femaleIndex);
        return female && other && !other->empty() ? other : at(male);
    };
    switch (kind) {
        case JobTextKind::Title:
            return pick(3 + 2 * level, 23 + level);
        case JobTextKind::Description:
            return at(4 + 2 * level);
        default:
            return pick(1, 2);
    }
}

std::optional<std::string> CareerCatalog::GradeString(int performance, std::uint8_t language) const {
    const auto* chunk = file_->Find(ResourceType::Str, SchoolGradeStringTableId);
    if (!chunk || performance < 0) return std::nullopt;
    const auto& strings = StringTable::CachedLanguage(*file_, *chunk, language);
    return performance < static_cast<int>(strings.size()) ? strings[performance] : std::string("?");
}

std::optional<std::int16_t> CareerCatalog::JobData(std::int16_t career, std::int16_t level, std::int16_t field) const {
    const auto checkedShort = [](int value) {
        if (value < -32768 || value > 32767) throw Base::OverflowException("Arithmetic operation resulted in an overflow.");
        return static_cast<std::int16_t>(value);
    };
    const auto* track = FindTrack(career);
    if (!track) return std::nullopt;
    if (field == 0) return checkedShort(static_cast<int>(track->Levels.size()));
    if (level < 0 || level >= static_cast<int>(track->Levels.size())) return std::nullopt;
    const auto& entry = track->Levels[level];
    if (field == 1) return checkedShort(entry.Salary);
    if (field >= 2 && field <= 11) return checkedShort(entry.Requirements[field - 2]);
    if (field == 12) return checkedShort(entry.StartHour);
    if (field == 13) return checkedShort(entry.EndHour);
    if (field >= 14 && field <= 20) return checkedShort(entry.MotiveDeltas[field - 14]);
    if (field == 21) return checkedShort(entry.CarType);
    if (field == 22) return checkedShort(entry.MaleUniformMesh.empty() ? 0 : 1);
    return std::nullopt;
}

bool CareerCatalog::TryGetCareerUniform(std::int16_t career, std::int16_t level, bool female, std::string& meshTemplate,
                                        std::string& skinTemplate) const {
    const auto* track = FindTrack(career);
    if (track && level >= 0 && level < static_cast<int>(track->Levels.size())) {
        const auto& entry = track->Levels[level];
        meshTemplate = female && !entry.FemaleUniformMesh.empty() ? entry.FemaleUniformMesh : entry.MaleUniformMesh;
        skinTemplate = entry.UniformSkin;
        return !meshTemplate.empty();
    }
    meshTemplate.clear();
    skinTemplate.clear();
    return false;
}

CareerCatalog CareerCatalog::Read(std::shared_ptr<const IffFile> file) {
    std::unordered_map<std::int16_t, Track> tracks;
    std::vector<int> ids;
    for (const auto* chunk : file->OfType(CarrType)) {
        auto track = ReadTrack(*file, *chunk);
        const auto key = static_cast<std::int16_t>(track.Id);
        const auto id = track.Id;
        if (!tracks.try_emplace(key, std::move(track)).second)
            throw ResourceFormatException(file->Source(), chunk->ToString(), 0, "duplicate career id " + std::to_string(id));
        ids.push_back(key);
    }
    return CareerCatalog(std::move(file), std::move(tracks), std::move(ids));
}

CareerCatalog CareerCatalog::WithExtraCareers(const std::shared_ptr<const IffFile>& extra) const {
    auto tracks = tracks_;
    auto ids = ids_;
    for (const auto* chunk : extra->OfType(CarrType)) {
        const auto key = static_cast<std::int16_t>(chunk->Id);
        if (key <= 0 || tracks.contains(key)) continue;
        Track track;
        try {
            track = ReadTrack(*extra, *chunk);
            track.Strings = extra;
        } catch (const ResourceFormatException&) {
            continue;
        }
        if (track.Levels.size() != 10) continue;
        tracks[key] = std::move(track);
        ids.push_back(key);
    }
    return CareerCatalog(file_, std::move(tracks), std::move(ids));
}

CareerCatalog::Track CareerCatalog::ReadTrack(const IffFile& file, const IffChunk& chunk) {
    const auto data = chunk.Data();
    const auto bytes = data.Span();
    const auto length = static_cast<int>(bytes.size());
    const auto error = [&](int offset, const std::string& problem) {
        return ResourceFormatException(file.Source(), chunk.ToString(), offset, problem);
    };
    constexpr int headerLength = 13;
    if (length < headerLength) throw error(0, "truncated CARR header");
    if (bytes[12] != 1) throw error(12, "unsupported CARR compression code " + std::to_string(bytes[12]));

    const auto rest = bytes.subspan(headerLength);
    const auto terminator = std::find(rest.begin(), rest.end(), std::uint8_t{0});
    if (terminator == rest.end()) throw error(headerLength, "unterminated career name");
    const auto nameEnd = static_cast<int>(terminator - rest.begin());
    auto name = ResourceReader::Latin1(rest.first(nameEnd));
    int fieldStart = headerLength + nameEnd + 1;
    // Latin-1: one byte per C# character.
    if ((nameEnd & 1) != 0) fieldStart++;
    if (fieldStart > length) throw error(fieldStart, "career name padding runs past the chunk");

    FieldDecoder decoder(bytes, fieldStart, file.Source(), chunk.ToString());
    const auto count = decoder.ReadInt32();
    if (count < 1 || count > 64) throw error(fieldStart, "invalid career level count " + std::to_string(count));
    std::vector<Level> levels(count);
    std::vector<std::string> jobNames(count);
    for (int index = 0; index < count; index++) {
        auto& level = levels[index];
        level.Requirements.resize(10);
        for (auto& value : level.Requirements) value = decoder.ReadInt32();
        level.MotiveDeltas.resize(7);
        for (auto& value : level.MotiveDeltas) value = decoder.ReadInt32();
        level.Salary = decoder.ReadInt32();
        level.StartHour = decoder.ReadInt32();
        level.EndHour = decoder.ReadInt32();
        level.CarType = decoder.ReadInt32();
        jobNames[index] = decoder.ReadString(false);
        level.MaleUniformMesh = decoder.ReadString(false);
        level.FemaleUniformMesh = decoder.ReadString(false);
        level.UniformSkin = decoder.ReadString(false);
        decoder.ReadString(index + 1 < count);
    }
    return Track{chunk.Id, std::move(name), std::move(jobNames), std::move(levels), nullptr};
}

}  // namespace SimsEngine::Formats
