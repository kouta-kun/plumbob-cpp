#include "SimsEngine/Simulation/DialogPrimitive.hpp"

#include <algorithm>
#include <cstdio>
#include <limits>
#include <string_view>

#include "Base/Exceptions.hpp"
#include "Base/Number.hpp"
#include "Base/Text.hpp"
#include "SimsEngine/Content/GlobalLibrary.hpp"
#include "SimsEngine/Formats/StringTable.hpp"
#include "SimsEngine/Simulation/InteractionMenus.hpp"
#include "SimsEngine/Simulation/SimulationWorld.hpp"
#include "SimsEngine/Simulation/Variables.hpp"
#include "SimsEngine/World/MaterialFiles.hpp"

namespace SimsEngine::Simulation {

namespace {

// $"{value:X8}" of an int or uint.
std::string Hex8(std::uint32_t value) {
    char text[9];
    std::snprintf(text, sizeof(text), "%08X", static_cast<unsigned>(value));
    return text;
}

// char.IsLetter. Exact below U+0100; above, only the main letter blocks of the game's languages are known.
bool IsLetter(char32_t c) {
    if (c < 0x80) return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
    if (c < 0x100) return c == 0xAA || c == 0xB5 || c == 0xBA || (c >= 0xC0 && c != 0xD7 && c != 0xF7);
    return c <= 0x02C1 || (c >= 0x0388 && c <= 0x0481 && c != 0x03F6) || (c >= 0x048A && c <= 0x052F) ||
           (c >= 0x05D0 && c <= 0x05EA) || (c >= 0x0E01 && c <= 0x0E30) || c == 0x0E32 || c == 0x0E33 ||
           (c >= 0x0E40 && c <= 0x0E46) || (c >= 0x1100 && c <= 0x11FF) || (c >= 0x3041 && c <= 0x3096) ||
           (c >= 0x309D && c <= 0x309F) || (c >= 0x30A1 && c <= 0x30FA) || (c >= 0x30FC && c <= 0x30FF) ||
           (c >= 0x3131 && c <= 0x318E) || (c >= 0x3400 && c <= 0x4DBF) || (c >= 0x4E00 && c <= 0x9FFF) ||
           (c >= 0xAC00 && c <= 0xD7A3) || (c >= 0xF900 && c <= 0xFAFF) || (c >= 0xFF21 && c <= 0xFF3A) ||
           (c >= 0xFF41 && c <= 0xFF5A) || (c >= 0xFF66 && c <= 0xFFDC);
}

// value[..maximum], counted in UTF-16 units. A surrogate pair that would be split is left out whole.
std::string Utf16Prefix(const std::string& value, std::size_t maximum) {
    std::size_t units = 0;
    std::size_t at = 0;
    while (at < value.size()) {
        std::size_t next = at;
        const char32_t code = Base::NextCodePoint(value, next);
        units += code > 0xFFFF ? 2 : 1;
        if (units > maximum) break;
        at = next;
    }
    return value.substr(0, at);
}

bool IsNumberSpace(char c) { return c == ' ' || (c >= '\t' && c <= '\r'); }

// The syntax of .NET's integer parsing with NumberStyles.Integer or NumberStyles.HexNumber. The magnitude stops growing
// above 32 bits, where every caller rejects it.
bool ParseNumber(std::string_view text, bool hex, bool& negative, std::uint64_t& magnitude) {
    negative = false;
    magnitude = 0;
    std::size_t at = 0;
    while (at < text.size() && IsNumberSpace(text[at])) at++;
    if (!hex && at < text.size() && (text[at] == '+' || text[at] == '-')) {
        negative = text[at] == '-';
        at++;
    }
    const std::size_t first = at;
    for (; at < text.size(); at++) {
        const char c = text[at];
        int digit = -1;
        if (c >= '0' && c <= '9')
            digit = c - '0';
        else if (hex && c >= 'a' && c <= 'f')
            digit = c - 'a' + 10;
        else if (hex && c >= 'A' && c <= 'F')
            digit = c - 'A' + 10;
        if (digit < 0) break;
        if (magnitude <= 0xFFFFFFFFu) magnitude = magnitude * (hex ? 16u : 10u) + static_cast<unsigned>(digit);
    }
    if (at == first) return false;
    while (at < text.size() && IsNumberSpace(text[at])) at++;
    while (at < text.size() && text[at] == '\0') at++;
    return at == text.size();
}

bool HasHexPrefix(const std::string& text) {
    return text.size() >= 2 && text[0] == '0' && (text[1] == 'x' || text[1] == 'X');
}

const Content::BehaviorScope* AsBehaviorScope(const ITreeTable* table) {
    return dynamic_cast<const Content::BehaviorScope*>(table);
}

}  // namespace

PrimitiveResult DialogPrimitive::Execute(const TreeContext& context, Base::ByteSpan operand) {
    SimulationWorld& world = *context.World;
    XObject* me = context.Me;
    ISimulationHost* host = world.Host;
    std::optional<int> state;
    if (host != nullptr) state = host->DialogRecordState(me);
    if (!state) state = world.DialogRecordState(me);
    if (state == 1) {
        if (host != nullptr)
            host->DismissDialogRecord(me);
        else
            world.DismissDialogRecord(me);
        if (host == nullptr) {
            if (const auto dismissedAfterAbort = world.DialogRecord(me)) world.CompleteDialogRecord(dismissedAfterAbort);
        }
        state = std::nullopt;
    } else if (state == 5) {
        if (host == nullptr) {
            if (const auto terminalRecord = world.DialogRecord(me)) world.CompleteDialogRecord(terminalRecord);
        }
        state = std::nullopt;
    }
    if ((operand[7] & 1) != 0) {
        CreateNativeMessageDialog(context, operand, (operand[7] & 0x80) == 0, false);
        return PrimitiveResult::True;
    }

    DialogWords& words = world.Dialog;
    switch (operand[5] & 0x7f) {
        case 5: return TakeOrReserve(context, words, 0xea, 5);
        case 7: return TakeOrReserve(context, words, 0xec, 7);
        case 8: return TakeOrReserve(context, words, 0xf2, 8);
        case 0xb: return TakeOrReserve(context, words, 0xee, 0xb);
        case 0xd:
            if (words[0xf0] == 0) {
                if ((host != nullptr ? host->DialogGlobalFlagF8() : 0) == 0) {
                    words[0xf0] = Reserved;
                    QueueLotScreenDialog(context, 0xd);
                }
                return PrimitiveResult::Stop;
            }
            return TakeOrReserve(context, words, 0xf0, 0xd);
        case 6: return Holder(context, words, 0xf8, 0xf4, 6);
        case 0xe: return Holder(context, words, 0xfc, 0xf6, 0xe);
        case 9: return StackObjectHolder(context, words);
        case 0xa: return NeighborIdExchange(context, words);
        case 0xc: return ShowDialog(host, world, me, 0);
        case 0xf: return ShowDialog(host, world, me, 1);
        default: return NativeMessageDialog(context, operand, state);
    }
}

Base::InvalidOperationException DialogPrimitive::MissingHost(SimulationWorld& world, const std::string& operation) {
    const std::optional<std::string> location = world.CurrentExecutionLocation();
    return Base::InvalidOperationException(
        location ? "This dialog operation needs a simulation host for " + operation + " (" + *location + ")."
                 : "This dialog operation needs a simulation host for " + operation + ".");
}

PrimitiveResult DialogPrimitive::NativeMessageDialog(const TreeContext& context, Base::ByteSpan operand,
                                                     std::optional<int> state) {
    SimulationWorld& world = *context.World;
    XObject* me = context.Me;
    StackFrame& frame = *context.Frame;
    ISimulationHost* host = world.Host;

    if (!state) {
        if (host != nullptr ? host->HasVisibleDialog(world) : world.HasVisibleBlockingDialog()) {
            if (world.DeferringDialogSoundOwner == me) world.BlockedOnVisibleDialogThisSlice = true;
            return PrimitiveResult::Stop;
        }
        CreateNativeMessageDialog(context, operand, (operand[7] & 0x80) == 0, true);
        return PrimitiveResult::Stop;
    }

    std::shared_ptr<SimulationDialogRecord> record;
    if (host != nullptr) record = host->DialogRecordFor(world, me);
    if (record == nullptr) record = world.DialogRecord(me);
    if (record == nullptr) return state == 0 || state == 1 ? PrimitiveResult::Stop : PrimitiveResult::True;
    switch (*state) {
        case 0:
        case 1: return PrimitiveResult::Stop;
        case 2:
            if (record->Kind == 3 && record->ResponseText && !record->ResponseText->empty()) {
                XObject* target = me;
                if (frame.StackObject != 0) {
                    XObject* found = world.ObjectByStackObject(me, frame.StackObject);
                    if (found != nullptr) target = found;
                }
                target->Name = Utf16Prefix(*record->ResponseText, 64);
                world.NewCharacterName = *target->Name;
                if (auto* namedPerson = dynamic_cast<XPerson*>(target)) {
                    if (const auto* neighbor = world.Neighbors.Find((*namedPerson)[PersonData::NeighborId]))
                        (*neighbor)->Name = target->Name;
                }
            }
            CompleteRecord(world, record);
            return PrimitiveResult::True;
        case 3:
        case 4:
            if (record->Kind == 2) {
                const int tempIndex = (operand[7] >> 4) & 7;
                me->Temporaries.at(static_cast<std::size_t>(tempIndex)) =
                    *state == 3 ? static_cast<std::int16_t>(0) : static_cast<std::int16_t>(1);
            }
            if (*state == 3) world.Dialog[0x100] = Reserved;
            CompleteRecord(world, record);
            return PrimitiveResult::False;
        default:
            CompleteRecord(world, record);
            return PrimitiveResult::True;
    }
}

void DialogPrimitive::CompleteRecord(SimulationWorld& world, const std::shared_ptr<SimulationDialogRecord>& record) {
    if (ISimulationHost* host = world.Host)
        host->CompleteDialogRecord(world, record);
    else
        world.CompleteDialogRecord(record);
}

std::shared_ptr<SimulationDialogRecord> DialogPrimitive::CreateNativeMessageDialog(const TreeContext& context,
                                                                                   Base::ByteSpan operand,
                                                                                   bool blocking, bool awaitsResponse) {
    SimulationWorld& world = *context.World;
    XObject* me = context.Me;
    StackFrame& frame = *context.Frame;
    const auto kind = static_cast<std::uint8_t>(operand[5] & 0x7f);
    XObject* stackIcon = world.ObjectByStackObject(me, frame.StackObject);
    if (kind == 5 || kind == 7 || kind == 8 || kind == 0xb || kind == 0xd) {
        if (ISimulationHost* screenHost = world.Host)
            return screenHost->CreateDialogRecord(world, me, stackIcon, "", "", std::nullopt, std::nullopt,
                                                  std::nullopt, kind, blocking, awaitsResponse);
        return world.CreateMessageDialog(me, stackIcon, "", "", std::nullopt, std::nullopt, std::nullopt, kind,
                                         blocking, awaitsResponse);
    }
    AutoIconToken autoToken = AutoIconToken::None;
    std::optional<std::string> yes =
        NonEmptyOrNull(ReadDialogString(frame, world, stackIcon, me, operand[3], autoToken));
    if (!yes) {
        if (kind == 1 || kind == 2)
            yes = DefaultDialogButton(world, me, frame, 2, "Yes");
        else if (blocking || me != world.TutorialOwner)
            yes = DefaultDialogButton(world, me, frame, 0, "OK");
    }
    std::optional<std::string> no;
    if (kind == 1 || kind == 2 || kind == 10 || kind == 14) {
        no = NonEmptyOrNull(ReadDialogString(frame, world, stackIcon, me, operand[4], autoToken));
        if (!no && (kind == 1 || kind == 2)) no = DefaultDialogButton(world, me, frame, 3, "No");
    }
    std::optional<std::string> cancel;
    if (kind == 2) {
        cancel = NonEmptyOrNull(ReadDialogString(frame, world, stackIcon, me, operand[0], autoToken));
        if (!cancel) cancel = DefaultDialogButton(world, me, frame, 1, "Cancel");
    }
    // In classic Sims.exe (0x004360c1 / 0x00436a83), mTitle.c_str() is passed as its own fallback
    // after mTitle is cleared to "", so missing/empty title strings always resolve to "" rather
    // than leaking hidden controller catalog names like "Tragic Clown Generator".
    const std::string title =
        ReadDialogString(frame, world, stackIcon, me, operand[6], autoToken).value_or(std::string());
    const std::string message =
        ReadDialogString(frame, world, stackIcon, me, operand[2], autoToken).value_or(std::string());

    const int iconMode = (operand[7] >> 1) & 7;
    std::optional<std::string> neighborSpec;
    XObject* icon = ResolveDialogIcon(world, me, frame, stackIcon, iconMode, autoToken, neighborSpec);
    ISimulationHost* host = world.Host;
    const std::shared_ptr<SimulationDialogRecord> created =
        host != nullptr ? host->CreateDialogRecord(world, me, icon, title, message, yes, no, cancel, kind, blocking,
                                                   awaitsResponse)
                        : world.CreateMessageDialog(me, icon, title, message, yes, no, cancel, kind, blocking,
                                                    awaitsResponse);
    if (created != nullptr)
        ApplyDialogImageMetadata(*created, world, me, frame, stackIcon, iconMode, operand[1], neighborSpec);
    return created;
}

XObject* DialogPrimitive::ResolveMasterObject(SimulationWorld& world, XObject* obj) {
    if (obj != nullptr && obj->MultiTileMasterId != 0 && obj->MultiTileMasterId != obj->Id) {
        if (XObject* master = world.ObjectById(obj->MultiTileMasterId)) return master;
    }
    return obj;
}

XPerson* DialogPrimitive::FindPersonForNeighbor(SimulationWorld& world, std::int16_t neighborId,
                                                const NeighborState& entry) {
    for (const auto& pair : world.Objects) {
        auto* candidate = dynamic_cast<XPerson*>(pair.second);
        if (candidate == nullptr) continue;
        if ((*candidate)[PersonData::NeighborId] == neighborId ||
            (entry.TypeRecordKey != 0 && candidate->TypeRecord != nullptr &&
             candidate->TypeRecord->Key == entry.TypeRecordKey))
            return candidate;
    }
    return nullptr;
}

std::shared_ptr<NeighborState> DialogPrimitive::ResolveNeighborByIdOrSlot(SimulationWorld& world,
                                                                          std::int16_t idOrSlot) {
    std::shared_ptr<NeighborState> entry = world.NeighborManagerEntry(idOrSlot);
    if (entry != nullptr) return entry;
    return world.Neighbors.GetValueOrDefault(idOrSlot);
}

XObject* DialogPrimitive::ResolveDialogIcon(SimulationWorld& world, XObject* me, StackFrame& frame, XObject* stackIcon,
                                            int iconMode, AutoIconToken autoToken,
                                            std::optional<std::string>& neighborSpec) {
    neighborSpec = std::nullopt;
    const auto spec = [](const NeighborState& neighbor) {
        return "dialog-neighbor:" + Hex8(static_cast<std::uint32_t>(neighbor.TypeRecordKey)) + ":" +
               neighbor.Name.value_or(std::string());
    };
    switch (iconMode) {
        case IconModeAuto:
            if (autoToken == AutoIconToken::Neighbor) {
                if (const auto autoNeighbor = ResolveNeighborByIdOrSlot(world, frame.StackObject)) {
                    neighborSpec = spec(*autoNeighbor);
                    return FindPersonForNeighbor(world, frame.StackObject, *autoNeighbor);
                }
            }
            return ResolveMasterObject(world, stackIcon);
        case IconModeNone:
        case IconModeIndexed:
        case IconModeDynamicString:
            return nullptr;
        case IconModeNeighbor:
            if (const auto neighbor = ResolveNeighborByIdOrSlot(world, frame.StackObject)) {
                neighborSpec = spec(*neighbor);
                XPerson* person = FindPersonForNeighbor(world, frame.StackObject, *neighbor);
                return person != nullptr ? person : ResolveMasterObject(world, stackIcon);
            }
            return ResolveMasterObject(world, stackIcon != nullptr ? stackIcon : me);
        default:
            return ResolveMasterObject(world, stackIcon);
    }
}

const Base::Bytes& DialogPrimitive::EmptyIffHeader() {
    static const Base::Bytes header = MakeEmptyIffHeader();
    return header;
}

Base::Bytes DialogPrimitive::MakeEmptyIffHeader() {
    Base::Bytes bytes(Formats::IffFile::HeaderSize);
    static constexpr char Signature[] = "IFF FILE 2.5:TYPE FOLLOWED BY SIZE";  // with its terminator
    std::copy(std::begin(Signature), std::end(Signature), bytes.begin());
    return bytes;
}

std::shared_ptr<Formats::IffFile> DialogPrimitive::CreateSpecIff(const std::string& specSource) {
    return std::make_shared<Formats::IffFile>(Base::ReadOnlyMemory(Base::Bytes(EmptyIffHeader())), specSource);
}

void DialogPrimitive::ApplyDialogImageMetadata(SimulationDialogRecord& created, SimulationWorld& world, XObject* me,
                                               StackFrame& frame, XObject* stackIcon, int iconMode,
                                               std::uint8_t iconOperand,
                                               const std::optional<std::string>& neighborSpec) {
    const Content::BehaviorScope* imageScope = AsBehaviorScope(frame.Table.get());
    if (imageScope == nullptr && me->TypeRecord != nullptr)
        imageScope = AsBehaviorScope(me->TypeRecord->BehaviorScope.get());
    if (iconMode == IconModeIndexed) {
        if (imageScope != nullptr) {
            created.ImageFile = imageScope->Private;
            created.ImageBitmapId = static_cast<std::uint16_t>(5000 + iconOperand);
        }
        return;
    }
    if (iconMode == IconModeDynamicString) {
        AutoIconToken dummyToken = AutoIconToken::None;
        const std::optional<std::string> raw =
            ReadDialogString(frame, world, stackIcon, me, iconOperand, dummyToken);
        if (!raw) return;
        const std::string spec{Base::Trim(*raw)};
        if (spec.empty()) return;
        const std::size_t spaceIndex = spec.find(' ');
        const std::string command{
            Base::Trim(spaceIndex == std::string::npos ? spec : spec.substr(0, spaceIndex))};
        std::string rest = spaceIndex == std::string::npos ? std::string() : spec.substr(spaceIndex + 1);
        rest.erase(std::remove(rest.begin(), rest.end(), ' '), rest.end());
        const std::string arg{Base::Trim(rest)};
        std::uint16_t myBitmapId = 0;
        if (Base::EqualsOrdinalIgnoreCase(command, "my") && TryParseUshortSpec(arg, myBitmapId)) {
            const Content::BehaviorScope* meScope =
                me->TypeRecord != nullptr ? AsBehaviorScope(me->TypeRecord->BehaviorScope.get()) : nullptr;
            if (meScope == nullptr) meScope = imageScope;
            if (meScope != nullptr) {
                created.ImageFile = meScope->Private;
                created.ImageBitmapId = myBitmapId;
            }
            return;
        }
        std::uint16_t directBitmapId = 0;
        if (arg.empty() && TryParseUshortSpec(command, directBitmapId)) {
            if (imageScope != nullptr) {
                created.ImageFile = imageScope->Private;
                created.ImageBitmapId = directBitmapId;
            }
            return;
        }
        if (Base::EqualsOrdinalIgnoreCase(command, "rel")) {
            std::uint32_t relGuid = 0;
            if (const auto relNeighbor = ResolveNeighborByIdOrSlot(world, frame.StackObject))
                relGuid = static_cast<std::uint32_t>(relNeighbor->TypeRecordKey);
            else if (stackIcon != nullptr && stackIcon->TypeRecord != nullptr)
                relGuid = static_cast<std::uint32_t>(stackIcon->TypeRecord->Key);
            created.ImageFile = CreateSpecIff("dialog-spec:rel 0x" + Hex8(relGuid));
            created.ImageBitmapId = 2003;
            return;
        }
        const std::string normalizedSpec =
            arg.empty() ? World::MaterialFiles::ToLowerInvariant(command)
                        : World::MaterialFiles::ToLowerInvariant(command) + " " + arg;
        created.ImageFile = CreateSpecIff("dialog-spec:" + normalizedSpec);
        std::uint16_t parsedUshort = 0;
        std::uint32_t parsedUint = 0;
        if (TryParseUshortSpec(arg, parsedUshort))
            created.ImageBitmapId = parsedUshort;
        else if (TryParseUintSpec(arg, parsedUint))
            created.ImageBitmapId = static_cast<std::uint16_t>(parsedUint != 0 ? parsedUint : 1);
        else
            created.ImageBitmapId = 1;
        return;
    }
    if (neighborSpec) {
        bool hasPersonPortrait = false;
        if (auto* person = dynamic_cast<XPerson*>(created.Icon); person != nullptr && person->TypeRecord != nullptr) {
            const Content::BehaviorScope* scope = AsBehaviorScope(person->TypeRecord->BehaviorScope.get());
            hasPersonPortrait =
                scope != nullptr && scope->Private->Find(Formats::ResourceType::Parse("BMP_"), 2002) != nullptr;
        }
        if (!hasPersonPortrait) {
            created.ImageFile = CreateSpecIff(*neighborSpec);
            created.ImageBitmapId = static_cast<std::uint16_t>(frame.StackObject);
        }
    }
}

bool DialogPrimitive::TryParseUshortSpec(const std::string& text, std::uint16_t& value) {
    value = 0;
    const bool hex = HasHexPrefix(text);
    bool negative = false;
    std::uint64_t magnitude = 0;
    if (!ParseNumber(std::string_view(text).substr(hex ? 2 : 0), hex, negative, magnitude)) return false;
    if (magnitude > std::numeric_limits<std::uint16_t>::max() || (negative && magnitude != 0)) return false;
    value = static_cast<std::uint16_t>(magnitude);
    return true;
}

bool DialogPrimitive::TryParseUintSpec(const std::string& text, std::uint32_t& value) {
    value = 0;
    const bool hex = HasHexPrefix(text);
    bool negative = false;
    std::uint64_t magnitude = 0;
    if (!ParseNumber(std::string_view(text).substr(hex ? 2 : 0), hex, negative, magnitude)) return false;
    if (magnitude <= std::numeric_limits<std::uint32_t>::max() && (!negative || magnitude == 0)) {
        value = static_cast<std::uint32_t>(magnitude);
        return true;
    }
    // The int fallback: only negative numbers are left to it.
    if (!hex && negative && magnitude <= 0x80000000u) {
        value = 0u - static_cast<std::uint32_t>(magnitude);
        return true;
    }
    return false;
}

std::optional<std::string> DialogPrimitive::NonEmptyOrNull(const std::optional<std::string>& value) {
    return value && !value->empty() ? value : std::nullopt;
}

std::string DialogPrimitive::DefaultDialogButton(SimulationWorld& world, XObject* me, StackFrame& frame,
                                                 int zeroBasedIndex, const std::string& fallback) {
    const std::optional<std::string> found = world.UiTextString(142, zeroBasedIndex);
    const std::string& raw = found ? *found : fallback;
    return InteractionMenuContext(world).Expand(raw, me, frame);
}

std::optional<std::string> DialogPrimitive::ReadDialogString(StackFrame& frame, SimulationWorld& world, XObject* icon,
                                                             XObject* me, std::uint8_t oneBasedIndex,
                                                             AutoIconToken& autoToken) {
    if (oneBasedIndex == 0) return std::nullopt;
    // Shared routines resolve STR# 301 from the frame's code-owner IFF, which may differ from me.
    std::optional<std::string> value;
    if (const Content::BehaviorScope* scope = AsBehaviorScope(frame.Table.get())) {
        const auto file = scope->Private;
        if (const Formats::IffChunk* chunk = file->Find(Formats::ResourceType::Str, 301)) {
            const std::vector<std::string> strings =
                Formats::StringTable::Read(*file, *chunk).ForLanguage(world.Language);
            const int index = oneBasedIndex - 1;
            if (index < static_cast<int>(strings.size())) value = strings[static_cast<std::size_t>(index)];
        }
    } else {
        value = world.StringTableEntry(icon, me, 301, oneBasedIndex - 1);
    }
    if (!value) return std::nullopt;
    TrackAutoIconTokens(*value, world, me, frame, autoToken);
    return InteractionMenuContext(world).Expand(*value, me, frame);
}

void DialogPrimitive::TrackAutoIconTokens(const std::string& text, SimulationWorld& world, XObject* me,
                                          StackFrame& frame, AutoIconToken& autoToken) {
    for (std::size_t i = 0; i < text.size(); i++) {
        if (text[i] != '$') continue;
        const std::size_t start = i + 1;
        std::size_t end = start;
        while (end < text.size()) {
            std::size_t next = end;
            if (!IsLetter(Base::NextCodePoint(text, next))) break;
            end = next;
        }
        const std::string_view token = std::string_view(text).substr(start, end - start);
        if (Base::EqualsOrdinalIgnoreCase(token, "Object")) {
            if (world.ObjectByStackObject(me, frame.StackObject) != nullptr) autoToken = AutoIconToken::Object;
        } else if (Base::EqualsOrdinalIgnoreCase(token, "Neighbor")) {
            if (ResolveNeighborByIdOrSlot(world, frame.StackObject) != nullptr) autoToken = AutoIconToken::Neighbor;
        }
        i = end - 1;
    }
}

PrimitiveResult DialogPrimitive::ShowDialog(ISimulationHost* host, SimulationWorld& world, XObject* me,
                                            std::uint8_t style) {
    auto* person = dynamic_cast<XPerson*>(me);
    if (person == nullptr) throw SimulationException(SimulationError::ObjectReferredToMustBeAPerson);
    if (host != nullptr)
        host->ShowDialog(person, style);
    else
        world.CreateBookDialog(person, style);
    return PrimitiveResult::True;
}

void DialogPrimitive::QueueLotScreenDialog(const TreeContext& context, std::uint8_t kind, XObject* customIcon) {
    SimulationWorld& world = *context.World;
    XObject* me = context.Me;
    StackFrame& frame = *context.Frame;
    if (world.Host != nullptr) return;
    if (std::any_of(world.DialogRecords.begin(), world.DialogRecords.end(),
                    [kind](const auto& record) { return record->Kind == kind && record->State < 2; }))
        return;
    XObject* icon = customIcon != nullptr ? customIcon : world.ObjectByStackObject(me, frame.StackObject);
    world.CreateMessageDialog(me, icon, "", "", std::nullopt, std::nullopt, std::nullopt, kind, true, true);
}

bool DialogPrimitive::IsLotScreenDialogPending(SimulationWorld& world, std::uint8_t kind) {
    return world.Host == nullptr &&
           std::any_of(world.DialogRecords.begin(), world.DialogRecords.end(),
                       [kind](const auto& record) { return record->Kind == kind && record->State < 2; });
}

PrimitiveResult DialogPrimitive::TakeOrReserve(const TreeContext& context, DialogWords& words, int offset,
                                               std::uint8_t kind) {
    SimulationWorld& world = *context.World;
    XObject* me = context.Me;
    if (words[offset] == 0) {
        words[offset] = Reserved;
        QueueLotScreenDialog(context, kind);
        return PrimitiveResult::Stop;
    }
    if (IsLotScreenDialogPending(world, kind)) return PrimitiveResult::Stop;
    me->Temporaries.at(0) = words[offset];
    words[offset] = 0;
    return PrimitiveResult::True;
}

PrimitiveResult DialogPrimitive::Holder(const TreeContext& context, DialogWords& words, int holderOffset,
                                        int savedOffset, std::uint8_t kind) {
    SimulationWorld& world = *context.World;
    XObject* me = context.Me;
    if (me->Definition.at(DefinitionTypeField) != XPerson::PersonType)
        throw SimulationException(SimulationError::ObjectReferredToMustBeAPerson);
    const std::int16_t holder = words[holderOffset];
    if (holder == 0) {
        words[savedOffset] = me->Temporaries.at(0);
        words[holderOffset] = me->Id;
        QueueLotScreenDialog(context, kind);
        return PrimitiveResult::Stop;
    }
    if (holder == me->Id) {
        if (IsLotScreenDialogPending(world, kind)) return PrimitiveResult::Stop;
        me->Temporaries.at(0) = words[0xf6];
        const bool released = words[0xf4] == ReleaseMark;
        words[savedOffset] = 0;
        words[holderOffset] = 0;
        return released ? PrimitiveResult::True : PrimitiveResult::False;
    }
    words[savedOffset] = 0;
    words[holderOffset] = 0;
    me->Temporaries.at(0) = 0;
    return PrimitiveResult::False;
}

PrimitiveResult DialogPrimitive::StackObjectHolder(const TreeContext& context, DialogWords& words) {
    XObject* selected = context.World->ObjectByStackObject(context.Me, context.Frame->StackObject);
    auto* person = dynamic_cast<XPerson*>(selected);
    if (person == nullptr) throw SimulationException(SimulationError::ObjectReferredToMustBeAPerson);

    const std::int16_t holder = words[0x104];
    if (holder == 0) {
        words[0x104] = person->Id;
        QueueLotScreenDialog(context, 9, person);
        return PrimitiveResult::Stop;
    }

    if (holder == person->Id) {
        if (IsLotScreenDialogPending(*context.World, 9)) return PrimitiveResult::Stop;
        context.Me->Temporaries.at(0) = words[0x100];
        if (words[0x108] == ReleaseMark) {
            words[0x104] = 0;
            return PrimitiveResult::True;
        }
    } else {
        context.Me->Temporaries.at(0) = 0;
    }

    words[0x100] = Reserved;
    words[0x104] = 0;
    return PrimitiveResult::False;
}

PrimitiveResult DialogPrimitive::NeighborIdExchange(const TreeContext& context, DialogWords& words) {
    SimulationWorld& world = *context.World;
    XObject* me = context.Me;
    auto* person = dynamic_cast<XPerson*>(me);
    if (person == nullptr) throw SimulationException(SimulationError::ObjectReferredToMustBeAPerson);

    const std::int16_t value = words[0xe8];
    if (value != 0) {
        if (IsLotScreenDialogPending(world, 10)) return PrimitiveResult::Stop;
        if (value > 0) me->Temporaries.at(0) = value;
        words[0xe8] = 0;
        return value > 0 ? PrimitiveResult::True : PrimitiveResult::False;
    }

    words[0xe8] = static_cast<std::int16_t>(-(*person)[PersonData::NeighborId]);
    QueueLotScreenDialog(context, 10);
    return PrimitiveResult::Stop;
}

}  // namespace SimsEngine::Simulation
