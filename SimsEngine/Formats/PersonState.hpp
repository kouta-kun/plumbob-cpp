#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "SimsEngine/Formats/PersistStream.hpp"
#include "SimsEngine/Formats/PersistWriter.hpp"

namespace SimsEngine::Formats {

struct PersonCharacter {
    using Pair = std::pair<std::string, std::string>;

    int Value0xA4 = 0;
    int Value0xA0 = 0;
    std::vector<Pair> Parts;
    std::vector<Pair> ExtraParts;
    std::vector<std::string> Names;
    std::optional<int> Value0x190;
    std::vector<float> Values;
};

struct PersonAction {
    int Value0x00 = 0;
    int Id = 0;
    std::int16_t Person = 0;
    std::int16_t Object0x08 = 0;
    std::int16_t Object0x0C = 0;
    int Value0x10 = 0;
    std::vector<std::int16_t> Values0x14;
    int Value0x1C = 0;
    std::int16_t Value0x20 = 0;
    float Value0x24 = 0;
    int Flags = 0;
};

struct PersonObjectEntry {
    std::int16_t Object = 0;
    int Value = 0;
    bool Flag = false;
};

struct PersonValueEntry {
    int Value = 0;
    float First = 0;
    float Second = 0;
};

struct PersonState {
    PersonCharacter Character;
    std::vector<float> Values0x78C;
    std::vector<float> Values0x7CC;
    std::vector<std::int16_t> PersonData;
    int Count0xAF0 = 0;
    PersonAction First;
    PersonAction Second;
    std::vector<PersonAction> Actions;
    std::vector<PersonObjectEntry> Objects;
    std::vector<PersonValueEntry> Values;

    static PersonState Read(PersistReader& stream, int version);
    static void Write(PersistWriter& stream, const PersonState& state, int version);

private:
    static PersonCharacter ReadCharacter(PersistReader& stream, int version);
    static PersonAction ReadAction(PersistReader& stream, int version);
    static void WriteCharacter(PersistWriter& stream, const PersonCharacter& character, int version);
    static void WriteAction(PersistWriter& stream, const PersonAction& action, int version);
    static std::vector<float> Singles(PersistReader& stream, int count);
};

}  // namespace SimsEngine::Formats
