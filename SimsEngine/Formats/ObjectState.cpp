#include "SimsEngine/Formats/ObjectState.hpp"

namespace SimsEngine::Formats {

ObjectHead ObjectHead::Read(PersistReader& stream, int version) {
    if (version < 0x2f)
        throw stream.Error("object states are not stored before version 0x2f (version " + std::to_string(version) + ")");
    ObjectHead head;
    head.Values0x108 = std::vector<std::int32_t>{stream.Int32(), stream.Int32(), stream.Int32(),
                                                 stream.Int32(), stream.Int32(), stream.Int32()};
    head.Value0x110 = stream.Int32();
    stream.Int16();
    if (version == 0x37) head.Value0x114 = stream.Int32();
    head.Attributes = stream.Int16s(ObjectState::Count16(stream));
    head.Temps = stream.Int16s(8);
    head.Data = stream.Int16s(0x48);
    return head;
}

ObjectState ObjectState::Read(PersistReader& stream, int version, ObjectClass objectClass, bool placeholder) {
    auto head = ObjectHead::Read(stream, version);
    stream.Int16();
    ObjectState state;

    const auto frameCount = stream.Count(6);
    state.StackSize = stream.Int32();
    state.Stack.resize(frameCount);
    for (auto& frame : state.Stack) {
        frame.StackObject = stream.Int16();
        frame.Tree = static_cast<std::uint16_t>(stream.Int16());
        frame.Node = stream.Int16();
        const auto localCount = stream.Byte();
        const auto parameterCount = stream.Byte();
        frame.Parameters = stream.Int16s(parameterCount);
        frame.Locals = stream.Int16s(localCount);
        frame.Value0x08 = stream.Int32();
        frame.CodeOwner = stream.Int16();
    }

    auto relationshipCount = stream.Int32();
    const bool sparse = relationshipCount < 0;
    if (sparse)
        relationshipCount = stream.Count(4);
    else if (relationshipCount > (stream.FieldCoded() ? stream.Remaining() * 8 + 8 : stream.Remaining() / 8))
        throw stream.Error(std::to_string(relationshipCount) + " relationships do not fit the chunk");
    state.Relationships.resize(relationshipCount);
    for (auto& entry : state.Relationships) {
        if (sparse && stream.Int32() == 0) continue;
        ObjectRelationship relationship;
        relationship.Value0x0C = stream.Int32();
        relationship.Values.resize(stream.Count(4));
        for (auto& value : relationship.Values) value = stream.Int32();
        entry = std::move(relationship);
    }

    state.Slots.resize(Count16(stream));
    for (auto& slot : state.Slots) {
        stream.Int16();
        slot = stream.Int16();
    }
    state.Values0x34 = stream.Int16s(Count16(stream));

    if (objectClass == ObjectClass::Person) {
        state.Person = PersonState::Read(stream, version);
    } else if (objectClass != ObjectClass::Object) {
        MultiTileState multiTile;
        multiTile.Value0x1A0 = stream.Int32();
        multiTile.Value0x1A4 = stream.Int32();
        if (version > 0x39) multiTile.Value0x1A8 = stream.Int32();
        multiTile.Value0x194 = stream.Int32();
        multiTile.Value0x198 = stream.Int32();
        multiTile.Value0x19C = stream.Int32();
        multiTile.LeadObject = stream.Int16();
        if (objectClass == ObjectClass::Portal) {
            std::vector<float> values(stream.Count(1));
            for (auto& value : values) value = stream.Single();
            multiTile.PortalValues = std::move(values);
        }
        state.MultiTile = std::move(multiTile);
    }
    if (!placeholder && version > 0x35) state.ManagerFlags = stream.Int32();
    state.Values0x108 = std::move(head.Values0x108);
    state.Value0x110 = head.Value0x110;
    state.Value0x114 = head.Value0x114;
    state.Attributes = std::move(head.Attributes);
    state.Temps = std::move(head.Temps);
    state.Data = std::move(head.Data);
    return state;
}

void ObjectState::Write(PersistWriter& stream, const ObjectState& state, int version, ObjectClass objectClass,
                        bool placeholder) {
    WriteHead(stream, state, version);
    stream.Int16(0);
    stream.Int32(static_cast<int>(state.Stack.size()));
    stream.Int32(state.StackSize);
    for (const auto& frame : state.Stack) {
        stream.Int16(frame.StackObject);
        stream.Int16(static_cast<std::int16_t>(frame.Tree));
        stream.Int16(frame.Node);
        stream.Byte(static_cast<std::uint8_t>(frame.Locals.size()));
        stream.Byte(static_cast<std::uint8_t>(frame.Parameters.size()));
        stream.Int16s(frame.Parameters);
        stream.Int16s(frame.Locals);
        stream.Int32(frame.Value0x08);
        stream.Int16(frame.CodeOwner);
    }
    stream.Int32(SparseRelationshipTableMarker);
    stream.Int32(static_cast<int>(state.Relationships.size()));
    for (const auto& relationship : state.Relationships) {
        if (!relationship) {
            stream.Int32(0);
            continue;
        }
        stream.Int32(1);
        stream.Int32(relationship->Value0x0C);
        stream.Int32(static_cast<int>(relationship->Values.size()));
        for (const auto value : relationship->Values) stream.Int32(value);
    }
    stream.Int16(static_cast<std::int16_t>(state.Slots.size()));
    for (const auto value : state.Slots) {
        stream.Int16(0);
        stream.Int16(value);
    }
    stream.Int16(static_cast<std::int16_t>(state.Values0x34.size()));
    stream.Int16s(state.Values0x34);
    if (objectClass == ObjectClass::Person) {
        if (!state.Person) throw Base::InvalidDataException("A person state has no person fields.");
        PersonState::Write(stream, *state.Person, version);
    } else if (objectClass != ObjectClass::Object) {
        if (!state.MultiTile) throw Base::InvalidDataException("A multi-tile state has no multi-tile fields.");
        const auto& multiTile = *state.MultiTile;
        stream.Int32(multiTile.Value0x1A0);
        stream.Int32(multiTile.Value0x1A4);
        if (version > 0x39) {
            if (!multiTile.Value0x1A8) throw Base::InvalidDataException("The multi-tile state has no +0x1a8 value to write.");
            stream.Int32(*multiTile.Value0x1A8);
        }
        stream.Int32(multiTile.Value0x194);
        stream.Int32(multiTile.Value0x198);
        stream.Int32(multiTile.Value0x19C);
        stream.Int16(multiTile.LeadObject);
        if (objectClass == ObjectClass::Portal) {
            if (!multiTile.PortalValues) throw Base::InvalidDataException("A portal state has no portal values.");
            stream.Int32(static_cast<int>(multiTile.PortalValues->size()));
            for (const auto value : *multiTile.PortalValues) stream.Single(value);
        }
    }
    if (!placeholder && version > 0x35) stream.Int32(state.ManagerFlags.value_or(0));
}

void ObjectState::WriteHead(PersistWriter& stream, const ObjectState& state, int version) {
    for (const auto value : state.Values0x108) stream.Int32(value);
    stream.Int32(state.Value0x110);
    stream.Int16(1);
    if (version == 0x37) {
        if (!state.Value0x114)
            throw Base::InvalidDataException("The object state has no +0x114 value to write for version 0x37.");
        stream.Int32(*state.Value0x114);
    }
    stream.Int16(static_cast<std::int16_t>(state.Attributes.size()));
    stream.Int16s(state.Attributes);
    stream.Int16s(state.Temps);
    stream.Int16s(state.Data);
}

int ObjectState::Count16(PersistReader& stream) {
    const auto count = stream.Int16();
    if (count < 0 || count > (stream.FieldCoded() ? stream.Remaining() * 8 + 8 : stream.Remaining() / 2))
        throw stream.Error(std::to_string(count) + " values do not fit the chunk");
    return count;
}

}  // namespace SimsEngine::Formats
