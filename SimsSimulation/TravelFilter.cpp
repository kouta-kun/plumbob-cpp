#include "SimsSimulation/TravelFilter.hpp"

#include "Base/File.hpp"
#include "Base/Number.hpp"
#include "Base/Path.hpp"
#include "SimsEngine/Formats/IffFile.hpp"
#include "SimsEngine/Formats/StringTable.hpp"

namespace SimsSimulation {

using namespace SimsEngine::Formats;

namespace {

int Atoi(const std::string& text) {
    std::size_t at = 0;
    while (at < text.size() && Base::IsWhiteSpace(static_cast<unsigned char>(text[at]))) at++;
    const bool negative = at < text.size() && text[at] == '-';
    if (at < text.size() && (text[at] == '-' || text[at] == '+')) at++;
    std::int32_t value = 0;
    while (at < text.size() && text[at] >= '0' && text[at] <= '9')
        value = static_cast<std::int32_t>(static_cast<std::uint32_t>(value) * 10u + static_cast<std::uint32_t>(text[at++] - '0'));
    return negative ? static_cast<int>(0u - static_cast<std::uint32_t>(value)) : value;
}

}  // namespace

int TravelFilter::Load(const std::string& userData, int number, std::uint8_t language, int fallback) {
    const std::string path = Base::Path::Combine(userData, "LotLocations.iff");
    if (!Base::FileExists(path)) return fallback;
    const IffFile file = IffFile::Open(path);
    const IffChunk* chunk = file.Find(ResourceType::Str, 6);
    if (!chunk) return fallback;
    const auto strings = StringTable::Read(file, *chunk).ForLanguage(language);
    return number <= static_cast<int>(strings.size()) ? Atoi(strings[static_cast<std::size_t>(number - 1)]) : 0;
}

void TravelFilter::Save(const std::string& userData, int number, int filter, std::uint8_t language) {
    if (filter == 0) return;
    const std::string path = Base::Path::Combine(userData, "LotLocations.iff");
    if (!Base::FileExists(path)) return;
    const IffFile file = IffFile::Open(path);
    const IffChunk* chunk = file.Find(ResourceType::Str, 6);
    if (!chunk) return;
    const auto data = StringTable::Read(file, *chunk).WriteWithValue(number, std::to_string(filter), language);
    const std::string temporary = path + ".save-" + Base::NewGuidN();
    const auto resized = file.WithChunkDataResized(ResourceType::Str, 6, Base::ReadOnlyMemory(data));
    Base::WriteAllBytes(temporary, resized.Bytes().Span());
    Base::MoveFile(temporary, path, true);
}

}  // namespace SimsSimulation
