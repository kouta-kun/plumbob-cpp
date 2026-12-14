#include "SimsEngine/Formats/PersonState.hpp"

namespace SimsEngine::Formats {

PersonState PersonState::Read(PersistReader& stream, int version) {
    PersonState state;
    state.Character = ReadCharacter(stream, version);
    state.Values0x78C = Singles(stream, 0x10);
    state.Values0x7CC = Singles(stream, 0x10);
    state.PersonData = stream.Int16s(version < 0x47 ? 0x50 : 0x100);
    state.Count0xAF0 = stream.Int32();
    if (state.Count0xAF0 < 0) throw stream.Error(std::to_string(state.Count0xAF0) + " entries at +0xaf0");

    state.First = ReadAction(stream, version);
    state.Second = ReadAction(stream, version);
    state.Actions.resize(stream.Count(2));
    for (auto& action : state.Actions) action = ReadAction(stream, version);

    state.Objects.resize(stream.Count(1));
    for (auto& entry : state.Objects) entry = PersonObjectEntry{stream.Int16(), stream.Int32(), stream.Bool()};
    state.Values.resize(stream.Count(1));
    for (auto& entry : state.Values) entry = PersonValueEntry{stream.Int32(), stream.Single(), stream.Single()};

    return state;
}

PersonCharacter PersonState::ReadCharacter(PersistReader& stream, int version) {
    PersonCharacter character;
    character.Value0xA4 = stream.Int32();
    character.Value0xA0 = stream.Int32();
    if (version >= 0x33) {
        for (int index = 0; index < 5; index++)
            character.Parts.push_back(PersonCharacter::Pair{stream.String(), stream.String()});
        const auto count = stream.Count(2);
        for (int index = 0; index < count; index++)
            character.ExtraParts.push_back(PersonCharacter::Pair{stream.String(), stream.String()});
    }
    if (version > 0x3a)
        for (int index = 0; index < 3; index++) character.Names.push_back(stream.String());
    if (version > 0x3c) {
        character.Value0x190 = stream.Int32();
        character.Values = Singles(stream, 9);
    }
    return character;
}

PersonAction PersonState::ReadAction(PersistReader& stream, int version) {
    PersonAction action;
    action.Value0x00 = stream.Int32();
    action.Id = stream.Int32();
    action.Person = stream.Int16();
    action.Object0x08 = stream.Int16();
    action.Object0x0C = stream.Int16();
    action.Value0x10 = stream.Int32();
    action.Values0x14 = stream.Int16s(4);
    action.Value0x1C = stream.Int32();
    action.Value0x20 = stream.Int16();
    action.Value0x24 = stream.Single();
    int flags;
    if (version >= 0x3e) {
        flags = stream.Int32();
    } else {
        flags = stream.Bool() ? 4 : 0;
        flags |= stream.Bool() ? 0x20 : 0;
        if ((flags & 4) != 0) {
            flags |= stream.Bool() ? 8 : 0;
            flags |= stream.Bool() ? 0x10 : 0;
        }
        if (version > 0x3b) flags |= stream.Bool() ? 2 : 0;
    }
    action.Flags = flags;
    return action;
}

void PersonState::Write(PersistWriter& stream, const PersonState& state, int version) {
    WriteCharacter(stream, state.Character, version);
    for (const auto value : state.Values0x78C) stream.Single(value);
    for (const auto value : state.Values0x7CC) stream.Single(value);
    stream.Int16s(state.PersonData);
    stream.Int32(state.Count0xAF0);
    WriteAction(stream, state.First, version);
    WriteAction(stream, state.Second, version);
    stream.Int32(static_cast<int>(state.Actions.size()));
    for (const auto& action : state.Actions) WriteAction(stream, action, version);
    stream.Int32(static_cast<int>(state.Objects.size()));
    for (const auto& entry : state.Objects) {
        stream.Int16(entry.Object);
        stream.Int32(entry.Value);
        stream.Bool(entry.Flag);
    }
    stream.Int32(static_cast<int>(state.Values.size()));
    for (const auto& entry : state.Values) {
        stream.Int32(entry.Value);
        stream.Single(entry.First);
        stream.Single(entry.Second);
    }
}

void PersonState::WriteCharacter(PersistWriter& stream, const PersonCharacter& character, int version) {
    stream.Int32(character.Value0xA4);
    stream.Int32(character.Value0xA0);
    if (version >= 0x33) {
        for (int index = 0; index < 5; index++) {
            stream.String(character.Parts.at(index).first);
            stream.String(character.Parts.at(index).second);
        }
        stream.Int32(static_cast<int>(character.ExtraParts.size()));
        for (const auto& [first, second] : character.ExtraParts) {
            stream.String(first);
            stream.String(second);
        }
    }
    if (version > 0x3a)
        for (int index = 0; index < 3; index++) stream.String(character.Names.at(index));
    if (version > 0x3c) {
        if (!character.Value0x190) throw Base::InvalidDataException("The character has no +0x190 value to write.");
        stream.Int32(*character.Value0x190);
        for (const auto value : character.Values) stream.Single(value);
    }
}

void PersonState::WriteAction(PersistWriter& stream, const PersonAction& action, int version) {
    stream.Int32(action.Value0x00);
    stream.Int32(action.Id);
    stream.Int16(action.Person);
    stream.Int16(action.Object0x08);
    stream.Int16(action.Object0x0C);
    stream.Int32(action.Value0x10);
    stream.Int16s(action.Values0x14);
    stream.Int32(action.Value0x1C);
    stream.Int16(action.Value0x20);
    stream.Single(action.Value0x24);
    if (version >= 0x3e) {
        stream.Int32(action.Flags);
        return;
    }
    stream.Bool((action.Flags & 4) != 0);
    stream.Bool((action.Flags & 0x20) != 0);
    if ((action.Flags & 4) != 0) {
        stream.Bool((action.Flags & 8) != 0);
        stream.Bool((action.Flags & 0x10) != 0);
    }
    if (version > 0x3b) stream.Bool((action.Flags & 2) != 0);
}

std::vector<float> PersonState::Singles(PersistReader& stream, int count) {
    std::vector<float> values(count);
    for (auto& value : values) value = stream.Single();
    return values;
}

}  // namespace SimsEngine::Formats
