#include "SimsEngine/Formats/FscSequence.hpp"

#include <optional>

#include "Base/Number.hpp"
#include "Base/Text.hpp"
#include "SimsEngine/Formats/ResourceReader.hpp"

namespace SimsEngine::Formats {

namespace {
struct Line {
    std::string Text;
    int Offset = 0;
};

// ushort.TryParse and short.TryParse with NumberStyles.None / AllowLeadingSign, which also accept trailing NULs.
std::optional<int> ParseDigits(std::string_view text, bool allowSign, int minimum, int maximum) {
    while (!text.empty() && text.back() == '\0') text.remove_suffix(1);
    bool negative = false;
    if (allowSign && !text.empty() && (text[0] == '+' || text[0] == '-')) {
        negative = text[0] == '-';
        text.remove_prefix(1);
    }
    if (text.empty()) return std::nullopt;
    int value = 0;
    for (const char c : text) {
        if (c < '0' || c > '9') return std::nullopt;
        value = value * 10 + (c - '0');
        if (value > 100000) return std::nullopt;
    }
    if (negative) value = -value;
    if (value < minimum || value > maximum) return std::nullopt;
    return value;
}

std::uint16_t Number(const std::string& source, int offset, std::string_view value) {
    if (const auto result = ParseDigits(value, false, 0, 65535)) return static_cast<std::uint16_t>(*result);
    throw ResourceFormatException(source, std::nullopt, offset, "'" + std::string(value) + "' is not a number");
}

std::int16_t Signed(const std::string& source, int offset, std::string_view value) {
    if (const auto result = ParseDigits(value, true, -32768, 32767)) return static_cast<std::int16_t>(*result);
    throw ResourceFormatException(source, std::nullopt, offset, "'" + std::string(value) + "' is not a number");
}

bool Flag(std::string_view value) { return value != "0"; }
}  // namespace

FscSequence FscSequence::Read(Base::ByteSpan bytes, const std::string& source) {
    auto data = bytes;
    if (data.size() >= 3 && data[0] == 0xEF && data[1] == 0xBB && data[2] == 0xBF) data = data.subspan(3);
    const auto length = static_cast<int>(data.size());
    std::vector<Line> lines;
    int start = 0;
    for (int index = 0; index <= length; index++) {
        const bool breaks = index == length || data[index] == '\r' || data[index] == '\n';
        if (!breaks) continue;
        lines.push_back(Line{Base::Encoding::UTF8().GetString(data.subspan(start, index - start)), start});
        if (index < length && data[index] == '\r' && index + 1 < length && data[index + 1] == '\n') index++;
        start = index + 1;
    }
    std::size_t number = 0;
    const auto next = [&]() -> const Line& {
        while (number < lines.size()) {
            const auto& line = lines[number++];
            if (!line.Text.starts_with('#')) return line;
        }
        throw ResourceFormatException(source, std::nullopt, length, "missing header line");
    };

    const auto& versionCode = next();
    const auto& headerLine = next();
    const auto headerFields = Base::Split(headerLine.Text, '\t');
    if (headerFields.size() < 15)
        throw ResourceFormatException(source, std::nullopt, headerLine.Offset,
                                      "header has " + std::to_string(headerFields.size()) + " columns, expected at least 15");
    std::vector<std::uint16_t> header(14);
    for (int index = 0; index < 14; index++) {
        const auto field = std::string_view(headerFields[index + 1]);
        const auto bad = [&] {
            return ResourceFormatException(source, std::nullopt, headerLine.Offset,
                                           "header column " + std::to_string(index + 1) + " is '" + std::string(field) + "'");
        };
        if (field.starts_with('-')) {
            if (index != 10 && index != 11) throw bad();
            header[index] = 0;
        } else {
            const auto value = ParseDigits(field, false, 0, 65535);
            if (!value) throw bad();
            header[index] = static_cast<std::uint16_t>(*value);
        }
    }

    std::vector<FscNote> notes;
    std::vector<int> randomJumpPoints;
    while (number < lines.size()) {
        const auto& [text, offset] = lines[number++];
        if (text.starts_with('#')) continue;
        if (text.starts_with("cells")) continue;
        if (text.empty()) continue;
        const auto values = Base::Split(text, '\t');
        if (values.size() != 20) continue;
        // Braces: the first failing column is the one reported.
        FscNote note{Number(source, offset, values[1]), Flag(values[2]), Number(source, offset, values[3]),
                     Number(source, offset, values[4]), Flag(values[5]), Number(source, offset, values[6]),
                     Number(source, offset, values[7]), Number(source, offset, values[8]), Flag(values[9]),
                     Number(source, offset, values[10]), Flag(values[11]), Number(source, offset, values[12]),
                     Number(source, offset, values[13]), Signed(source, offset, values[14]), Signed(source, offset, values[15]),
                     Flag(values[16]), Number(source, offset, values[17]), Flag(values[18]), std::string(values[19])};
        if (note.Rand) randomJumpPoints.push_back(static_cast<int>(notes.size()));
        notes.push_back(std::move(note));
    }
    return FscSequence(versionCode.Text, std::move(header), std::move(notes), std::move(randomJumpPoints));
}

}  // namespace SimsEngine::Formats
