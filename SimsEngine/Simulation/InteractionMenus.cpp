#include "SimsEngine/Simulation/InteractionMenus.hpp"

#include <algorithm>
#include <charconv>
#include <cstdio>

#include "Base/Number.hpp"
#include "Base/Text.hpp"
#include "SimsEngine/Content/GlobalLibrary.hpp"
#include "SimsEngine/Content/ObjectRegistry.hpp"
#include "SimsEngine/Formats/CareerCatalog.hpp"
#include "SimsEngine/Formats/IffFile.hpp"
#include "SimsEngine/Formats/InteractionTable.hpp"
#include "SimsEngine/Formats/StringTable.hpp"
#include "SimsEngine/Simulation/InteractionTestEvaluator.hpp"
#include "SimsEngine/Simulation/MenuTextSources.hpp"
#include "SimsEngine/Simulation/OffLotTransit.hpp"
#include "SimsEngine/Simulation/SimulationWorld.hpp"
#include "SimsEngine/Simulation/WorldEntities.hpp"

namespace SimsEngine::Simulation {

namespace {

// The C# expression is
// \$(?<name>...)(?=[:]|[^A-Za-z0-9]|$)(?::(?<first>[0-9]+)(?::(?<second>[0-9]+))?)? , ignoring case.
struct MenuToken {
    std::size_t Start = 0;
    std::size_t End = 0;
    std::string_view Name;
    std::string_view First;
    std::string_view Second;
};

// The order of the alternatives in the expression.
constexpr std::string_view MenuTokenNames[] = {
    "TokenNameLocal", "NameLocal", "NameAttrib", "CatalogLocal", "FameTitleLocal", "TimeLocal",
    "JobOffer",       "JobDesc",   "NeighborLocal", "Neighbor",  "Attrib",         "Local",
    "Job",            "Grade",     "FamilyAssets",  "Family",    "Object",         "Me",
};

bool IsAsciiDigit(char c) { return c >= '0' && c <= '9'; }

bool IsAsciiLetterOrDigit(char c) { return IsAsciiDigit(c) || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z'); }

std::optional<MenuToken> FindMenuToken(std::string_view text, std::size_t from) {
    for (auto at = text.find('$', from); at != std::string_view::npos; at = text.find('$', at + 1)) {
        for (const auto name : MenuTokenNames) {
            if (text.size() - at - 1 < name.size()) continue;
            if (!Base::EqualsOrdinalIgnoreCase(text.substr(at + 1, name.size()), name)) continue;
            auto end = at + 1 + name.size();
            if (end < text.size() && IsAsciiLetterOrDigit(text[end])) continue;
            MenuToken token{at, end, text.substr(at + 1, name.size()), {}, {}};
            const auto number = [&text](std::size_t& position) -> std::string_view {
                if (position + 1 >= text.size() || text[position] != ':' || !IsAsciiDigit(text[position + 1]))
                    return {};
                const auto start = ++position;
                while (position < text.size() && IsAsciiDigit(text[position])) position++;
                return text.substr(start, position - start);
            };
            token.First = number(token.End);
            if (!token.First.empty()) token.Second = number(token.End);
            return token;
        }
    }
    return std::nullopt;
}

int ParseArgument(std::string_view digits) {
    if (digits.empty()) return -1;
    int value = 0;
    const auto result = std::from_chars(digits.data(), digits.data() + digits.size(), value);
    if (result.ec != std::errc())
        throw Base::OverflowException("Value was either too large or too small for an Int32.");
    return value;
}

std::string Missing(const std::string& token, int index) {
    return "Native dynamic interaction token " + token + ":" + std::to_string(index) + " has no value.";
}

const Formats::Interaction* FirstByTtaIndex(const std::shared_ptr<const Formats::InteractionTable>& table, int index,
                                            std::uint32_t requiredFlags = 0) {
    if (!table) return nullptr;
    for (const auto& entry : table->Interactions())
        if (entry.TtaIndex == index && (requiredFlags == 0 || (entry.Flags & requiredFlags) != 0)) return &entry;
    return nullptr;
}

std::int16_t DefinitionAt(const XObject* item, Formats::ObjdField field) {
    return item->Definition.at(static_cast<std::size_t>(field));
}

bool DefinitionHas(const XObject* item, Formats::ObjdField field) {
    return item->Definition.size() > static_cast<std::size_t>(field);
}

}  // namespace

void InteractionMenuContext::AddBase(std::shared_ptr<ActionQueueSlot> action) {
    auto copy = action->Copy();
    std::optional<std::string> rawText = copy->ActionText;
    if (!rawText) {
        const auto table = world_->EffectiveInteractions(action->Owner);
        if (const auto* entry = FirstByTtaIndex(table, action->RawDword10)) rawText = entry->Name;
    }
    if (!rawText)
        throw Base::NotSupportedException(
            "Native interaction name is unavailable in TTAs or the action BHAV label.");
    if (rawText->find('$') != std::string::npos) {
        StackFrame frame(copy->Owner ? copy->Owner->Id : std::int16_t{0}, {}, {});
        copy->ActionText = SubstituteMenuText(*rawText, copy->Person, copy->Owner, frame, 0, false);
    } else {
        copy->ActionText = *rawText;
    }
    Choices.push_back(std::move(copy));
}

void InteractionMenuContext::Add(const std::string& text, std::int16_t stackObject, StackFrame& frame) {
    if (!Current) throw Base::InvalidOperationException("No native menu candidate is being checked.");
    auto copy = Current->Copy();
    copy->Flags = (copy->Flags & ~InteractionTestEvaluator::Hidden) | InteractionTestEvaluator::Evaluated |
                  InteractionTestEvaluator::Passed;
    copy->ActionText = SubstituteMenuText(text, copy->Person, copy->Owner, frame, 0);
    copy->Parameters.at(0) = NeighborOutput != 0 ? NeighborOutput : stackObject;
    if (FamilyOutput != 0) copy->Parameters.at(1) = FamilyOutput;
    Choices.push_back(std::move(copy));
}

std::string InteractionMenuContext::Expand(const std::string& text, XObject* actor, StackFrame& frame) {
    return SubstituteMenuText(text, actor, actor, frame, 0, false);
}

std::string InteractionMenuContext::SubstituteMenuText(const std::string& text, XObject* actor, XObject* owner,
                                                       StackFrame& frame, int depth, bool strict) {
    if (depth > 10) return text;
    if (depth == 0) {
        FamilyOutput = 0;
        NeighborOutput = 0;
    }
    auto* person = dynamic_cast<XPerson*>(actor);
    const auto actorName = ObjectName(actor);
    auto* stackObject = person ? world_->ObjectByStackObject(person, frame.StackObject)
                               : world_->ObjectById(frame.StackObject);
    if (!stackObject) stackObject = owner;
    const auto objectName = ObjectName(stackObject);
    bool neighborLocalAborted = false;

    const auto replace = [&](const MenuToken& match, const std::string& value) -> std::string {
        const int first = ParseArgument(match.First);
        const int second = ParseArgument(match.Second);
        const auto is = [&match](std::string_view name) {
            return Base::EqualsOrdinalIgnoreCase(match.Name, name);
        };
        try {
            if (is("Me")) return actorName.value_or("");
            if (is("Object")) return objectName.value_or("");
            if (is("NameLocal"))
                return ObjectName(ResolveReferencedObject(actor, Read(&frame.Locals, first, "$NameLocal")))
                    .value_or("");
            if (is("NameAttrib")) {
                const auto attrVal = ReadAttributeValue(stackObject, owner, first, "$NameAttrib");
                return ObjectName(ResolveReferencedObject(actor, attrVal)).value_or(value);
            }
            if (is("TokenNameLocal"))
                return TokenNameLocal(person, Read(&frame.Locals, first, "$TokenNameLocal"));
            if (is("CatalogLocal")) {
                auto* item = ResolveReferencedObject(actor, Read(&frame.Locals, first, "$CatalogLocal"));
                return item && item->TypeRecord ? item->TypeRecord->CatalogDescription.value_or("") : std::string();
            }
            if (is("Local")) return std::to_string(Read(&frame.Locals, first, "$Local"));
            if (is("Attrib"))
                return !stackObject && !owner
                           ? std::string()
                           : std::to_string(ReadAttributeValue(stackObject, owner, first, "$Attrib"));
            if (is("TimeLocal")) return FormatTime(frame.Locals, first, second);
            if (is("JobOffer")) return JobOffer(person, frame.Locals, first, second);
            if (is("Job")) return JobString(person, frame.Locals, first, second, false);
            if (is("JobDesc")) return JobString(person, frame.Locals, first, second, true);
            if (is("Neighbor")) return NeighborName(frame.StackObject);
            if (is("NeighborLocal")) {
                if (neighborLocalAborted) return value;
                return NeighborLocal(Read(&frame.Locals, first, "$NeighborLocal"), neighborLocalAborted)
                    .value_or(value);
            }
            if (is("Family")) return FamilyOfNeighbor(frame.StackObject).value_or(value);
            if (is("FamilyAssets")) {
                if (!world_->MenuTextSources) return value;
                const auto assets = world_->MenuTextSources->FamilyAssets(
                    FamilyNumberOfLocal(Read(&frame.Locals, first, "$FamilyAssets")));
                return assets ? std::to_string(*assets) : value;
            }
            if (is("Grade")) return Grade(frame.Locals, first);
            if (is("FameTitleLocal"))
                return FameTitle(Read(&frame.Locals, first, "$FameTitleLocal")).value_or(value);
            return value;
        } catch (const UnresolvedMenuToken&) {
            return value;
        } catch (const Base::NotSupportedException&) {
            if (strict) throw;
            return value;
        }
    };

    std::string expanded;
    std::size_t copied = 0;
    while (const auto match = FindMenuToken(text, copied)) {
        expanded.append(text, copied, match->Start - copied);
        expanded += replace(*match, text.substr(match->Start, match->End - match->Start));
        copied = match->End;
    }
    expanded.append(text, copied, std::string::npos);
    return expanded;
}

XObject* InteractionMenuContext::ResolveReferencedObject(XObject* actor, std::int16_t refId) {
    if (refId == 0) return nullptr;
    if (actor)
        if (auto* byStack = world_->ObjectByStackObject(actor, refId)) return byStack;
    if (auto* entry = world_->ObjectTableEntry(refId)) return entry;
    return world_->ObjectById(refId);
}

std::int16_t InteractionMenuContext::ReadAttributeValue(XObject* stackObject, XObject* owner, int index,
                                                        const std::string& token) {
    if (stackObject && static_cast<std::size_t>(static_cast<std::uint32_t>(index)) < stackObject->Attributes.size())
        return stackObject->Attributes[index];
    if (owner && owner != stackObject &&
        static_cast<std::size_t>(static_cast<std::uint32_t>(index)) < owner->Attributes.size())
        return owner->Attributes[index];
    throw UnresolvedMenuToken(Missing(token, index));
}

std::string InteractionMenuContext::Grade(const std::vector<std::int16_t>& locals, int index) {
    if (static_cast<std::size_t>(static_cast<std::uint32_t>(index)) >= locals.size()) return {};
    const auto* careers = dynamic_cast<const Formats::CareerCatalog*>(world_->CareerHost);
    return careers ? careers->GradeString(index, world_->Language).value_or("") : std::string();
}

std::optional<std::string> InteractionMenuContext::FameTitle(int level) {
    if (static_cast<std::uint32_t>(level) > 10) return std::string();
    if (!world_->MenuTextSources) return std::nullopt;
    return world_->MenuTextSources->FameTitle(level);
}

std::optional<std::string> InteractionMenuContext::FamilyOfNeighbor(std::int16_t oneBasedNeighborId) {
    const auto neighbor = world_->NeighborManagerEntry(oneBasedNeighborId);
    if (!neighbor) return std::nullopt;
    const auto number = neighbor->PersonData.at(static_cast<std::size_t>(PersonData::FamilyNumber));
    if (!world_->MenuTextSources) return std::nullopt;
    auto name = world_->MenuTextSources->FamilyName(number);
    if (name) FamilyOutput = number;
    return name;
}

std::optional<std::string> InteractionMenuContext::NeighborLocal(int index, bool& aborted) {
    const auto id = static_cast<std::int16_t>(index);
    std::shared_ptr<NeighborState> neighbor;
    if (auto* entry = world_->NeighborTableEntry(id)) {
        const int key = entry->TypeRecord ? entry->TypeRecord->Key : 0;
        for (const auto& candidate : world_->NeighborWalkOrder)
            if (candidate && candidate->TypeRecordKey == key) {
                neighbor = candidate;
                break;
            }
    } else {
        neighbor = world_->NeighborManagerEntry(id);
        if (!neighbor) neighbor = world_->Neighbors.GetValueOrDefault(id);
    }
    if (!neighbor) {
        aborted = true;
        return std::nullopt;
    }
    const auto name = NeighborDisplayName(*neighbor).value_or("");
    std::optional<std::string> family;
    if (world_->MenuTextSources)
        family = world_->MenuTextSources->FamilyName(
            neighbor->PersonData.at(static_cast<std::size_t>(PersonData::FamilyNumber)));
    if (!family || family->empty()) return name;
    if (name.empty()) return std::nullopt;
    const auto language = world_->Language;
    const bool eastAsianFamilyFirst = language == 15 || language == 17 || language == 18 || language == 20;
    return eastAsianFamilyFirst ? *family + " " + name : name + " " + *family;
}

std::string InteractionMenuContext::TokenNameLocal(XPerson* person, int index) {
    if (!person || index < 0 || !world_->ObjectRegistry) return {};
    const auto neighborId = (*person)[PersonData::NeighborId];
    const auto* inventory = world_->NeighborInventories.Find(neighborId);
    if (!inventory || index >= static_cast<int>(inventory->size())) return {};
    const auto entry = world_->ObjectRegistry->Find((*inventory)[index].GUID);
    return entry ? entry->CatalogString(0, world_->Language).value_or("") : std::string();
}

InteractionMenuContext::Job InteractionMenuContext::JobArguments(XPerson* person,
                                                                 const std::vector<std::int16_t>& locals,
                                                                 int careerIndex, int levelIndex,
                                                                 const std::string& token) {
    if (careerIndex < 0 || levelIndex < 0) {
        if (!person) throw Base::NotSupportedException("Native dynamic interaction token " + token + " needs a Sim.");
        return {(*person)[PersonData::JobType], (*person)[PersonData::JobPromotionLevel]};
    }
    const auto career = Read(&locals, careerIndex, token + ":career");
    const auto level = Read(&locals, levelIndex, token + ":level");
    return {career, level};
}

std::string InteractionMenuContext::JobOffer(XPerson* person, const std::vector<std::int16_t>& locals,
                                             int careerIndex, int levelIndex) {
    const auto job = JobArguments(person, locals, careerIndex, levelIndex, "$JobOffer");
    const auto* careers = dynamic_cast<const Formats::CareerCatalog*>(world_->CareerHost);
    if (!careers) return {};
    const auto text = careers->JobText(job.Career, job.Level, Formats::JobTextKind::Offer, IsFemale(person),
                                       world_->Language);
    if (text && !text->empty()) return *text;
    return careers->JobOffer(job.Career, static_cast<std::int16_t>(job.Level)).value_or("");
}

std::string InteractionMenuContext::JobString(XPerson* person, const std::vector<std::int16_t>& locals,
                                              int careerIndex, int levelIndex, bool description) {
    const auto* careers = dynamic_cast<const Formats::CareerCatalog*>(world_->CareerHost);
    if (!careers) return {};
    const auto job = JobArguments(person, locals, careerIndex, levelIndex, description ? "$JobDesc" : "$Job");
    return careers
        ->JobText(job.Career, job.Level,
                  description ? Formats::JobTextKind::Description : Formats::JobTextKind::Title, IsFemale(person),
                  world_->Language)
        .value_or("");
}

bool InteractionMenuContext::IsFemale(XPerson* person) {
    return person && ((*person)[PersonData::Gender] & 1) != 0;
}

std::string InteractionMenuContext::NeighborName(std::int16_t oneBasedNeighborId) {
    auto neighbor = world_->NeighborManagerEntry(oneBasedNeighborId);
    if (!neighbor) neighbor = world_->Neighbors.GetValueOrDefault(oneBasedNeighborId);
    if (!neighbor) return "Unknown";
    if (neighbor->TypeRecordKey != 0) NeighborOutput = oneBasedNeighborId;
    return NeighborDisplayName(*neighbor).value_or("Unknown");
}

bool InteractionMenuContext::IsInternalUserLabel(const std::optional<std::string>& value) {
    if (!value || Base::Trim(*value).empty()) return true;
    if (value->size() < 5 || !Base::EqualsOrdinalIgnoreCase(std::string_view(*value).substr(0, 4), "user"))
        return false;
    return std::all_of(value->begin() + 4, value->end(), IsAsciiDigit);
}

std::optional<std::string> InteractionMenuContext::NeighborDisplayName(const NeighborState& neighbor) {
    XObject* liveObject = nullptr;
    if (neighbor.TypeRecordKey != 0) {
        liveObject = world_->ObjectByTypeRecordKey(neighbor.TypeRecordKey);
        if (liveObject && !IsInternalUserLabel(liveObject->Name)) return liveObject->Name;
        if (liveObject && liveObject->TypeRecord) {
            const auto& catalogName = liveObject->TypeRecord->CatalogName;
            if (catalogName && !catalogName->empty()) return catalogName;
        }
        if (world_->ObjectRegistry) {
            if (const auto entry =
                    world_->ObjectRegistry->Find(static_cast<std::uint32_t>(neighbor.TypeRecordKey))) {
                try {
                    const auto catalogName = entry->CatalogString(0, world_->Language);
                    if (catalogName && !catalogName->empty()) return catalogName;
                } catch (const Base::InvalidDataException&) {
                }
            }
        }
    }
    if (!IsInternalUserLabel(neighbor.Name)) return neighbor.Name;
    if (auto name = ObjectName(liveObject)) return name;
    return !neighbor.Name || neighbor.Name->empty() ? std::nullopt : neighbor.Name;
}

std::optional<std::string> InteractionMenuContext::ObjectName(XObject* item) {
    if (!item) return std::nullopt;
    if (!IsInternalUserLabel(item->Name)) return item->Name;
    if (item->TypeRecord && item->TypeRecord->CatalogName && !item->TypeRecord->CatalogName->empty())
        return item->TypeRecord->CatalogName;
    if (auto* p = dynamic_cast<XPerson*>(item)) {
        if (const auto nb = world_->Neighbors.GetValueOrDefault((*p)[PersonData::NeighborId])) {
            if (!IsInternalUserLabel(nb->Name)) return nb->Name;
            if (nb->TypeRecordKey != 0 && world_->ObjectRegistry) {
                if (const auto entry =
                        world_->ObjectRegistry->Find(static_cast<std::uint32_t>(nb->TypeRecordKey))) {
                    try {
                        const auto catalogName = entry->CatalogString(0, world_->Language);
                        if (catalogName && !catalogName->empty()) return catalogName;
                    } catch (const Base::InvalidDataException&) {
                    }
                }
            }
        }
    }
    if (item->Name && !item->Name->empty()) return item->Name;
    if (!item->TypeRecord) return std::nullopt;
    if (item->TypeRecord->Name && !item->TypeRecord->Name->empty()) return item->TypeRecord->Name;
    char key[16];
    std::snprintf(key, sizeof key, "%08X", static_cast<std::uint32_t>(item->TypeRecord->Key));
    return std::string(key);
}

std::int16_t InteractionMenuContext::Read(const std::vector<std::int16_t>* values, int index,
                                          const std::string& token) {
    if (!values || static_cast<std::size_t>(static_cast<std::uint32_t>(index)) >= values->size())
        throw UnresolvedMenuToken(Missing(token, index));
    return (*values)[index];
}

std::string InteractionMenuContext::FormatTime(const std::vector<std::int16_t>& values, int hourIndex,
                                               int minuteIndex) {
    const auto hours = Read(&values, hourIndex, "$TimeLocal");
    if (hours < 0 || hours >= 24)
        throw UnresolvedMenuToken("Native dynamic interaction token $TimeLocal hour " + std::to_string(hours) +
                                  " is out of range.");
    int minutes = 0;
    if (minuteIndex >= 0 && static_cast<std::size_t>(minuteIndex) < values.size() && values[minuteIndex] >= 0 &&
        values[minuteIndex] < 60)
        minutes = values[minuteIndex];
    const char* suffix = hours >= 12 ? "pm" : "am";
    const int displayHour = hours % 12 == 0 ? 12 : hours % 12;
    return std::to_string(displayHour) + ":" + (minutes < 10 ? "0" : "") + std::to_string(minutes) + suffix;
}

XObject* InteractionMenus::Target(SimulationWorld& world, XObject* clicked) {
    using Formats::ObjdField;
    if (!DefinitionHas(clicked, ObjdField::MasterId)) return clicked;
    if (DefinitionAt(clicked, ObjdField::MasterId) == 0) return clicked;
    const int group = DefinitionAt(clicked, ObjdField::InteractionGroup);
    if (group <= 0) return clicked;

    const auto next = [&world](XObject* part) {
        return part->MultiTileNextId == 0 ? nullptr : world.ObjectById(part->MultiTileNextId);
    };
    const auto isHead = [group](const XObject* part) {
        return DefinitionHas(part, ObjdField::InteractionGroup) &&
               DefinitionAt(part, ObjdField::InteractionGroup) == -group;
    };
    auto* lead = clicked->MultiTileMasterId == 0 ? clicked : world.ObjectById(clicked->MultiTileMasterId);
    Base::HashSet<std::int16_t> visited;
    for (auto* part = lead; part && visited.Add(part->Id); part = next(part))
        if (isHead(part)) return part;
    if (clicked->MultiTileMasterId == 0) {
        // Saved lots occasionally omit MultiTileMasterId on a sub-part while the head still links via
        // MultiTileNextId.
        for (auto* obj : world.WalkOrder) {
            if (obj->MultiTileNextId == 0) continue;
            visited.Clear();
            XObject* groupLead = nullptr;
            bool containsClicked = false;
            for (auto* part = obj; part && visited.Add(part->Id); part = next(part)) {
                if (!groupLead && isHead(part)) groupLead = part;
                if (part->Id == clicked->Id) containsClicked = true;
                if (containsClicked && groupLead) return groupLead;
            }
        }
    }
    return clicked;
}

std::vector<std::shared_ptr<ActionQueueSlot>> InteractionMenus::Read(SimulationWorld& world, XPerson* person,
                                                                     XObject* clicked) {
    using Formats::ObjdField;
    if (world.OffLotTransit.IsEntityOutsideLotBounds(world, clicked->Id)) return {};
    auto* target = Target(world, clicked);
    if (world.OffLotTransit.IsEntityOutsideLotBounds(world, target->Id)) return {};

    InteractionMenuContext context(world);
    struct Restore {
        SimulationWorld& World;
        InteractionMenuContext* Saved;
        ~Restore() { World.InteractionMenu = Saved; }
    } restore{world, world.InteractionMenu};
    world.InteractionMenu = &context;

    AppendForTarget(world, person, target, context);
    if (context.Choices.empty()) {
        const int tileX = clicked->Position.X >> 4;
        const int tileY = clicked->Position.Y >> 4;
        std::vector<XObject*> ordered;
        for (const auto& [id, item] : world.Objects) ordered.push_back(item);
        std::ranges::stable_sort(ordered, {}, [](const XObject* item) { return item->ClockManagerIndex; });
        for (auto* item : ordered) {
            if (item->Id == clicked->Id || item->Position.Height != clicked->Position.Height ||
                (item->Position.X >> 4) != tileX || (item->Position.Y >> 4) != tileY)
                continue;
            int objectType = 0;
            if (item->TypeRecord)
                objectType = item->TypeRecord->ObjectType;
            else if (DefinitionHas(item, ObjdField::Type))
                objectType = DefinitionAt(item, ObjdField::Type);
            if (objectType == 8 || item->Definition.size() <= 91 || (item->Definition[91] & 1) == 0) continue;
            auto* peerTarget = Target(world, item);
            if (peerTarget->Id != target->Id) AppendForTarget(world, person, peerTarget, context);
        }
    }
    return context.Choices;
}

void InteractionMenus::AppendForTarget(SimulationWorld& world, XPerson* person, XObject* target,
                                       [[maybe_unused]] InteractionMenuContext& context) {
    using Formats::ObjdField;
    // Pets only expose pie-menu interactions on Destination.iff (GUID 0x7C4).
    if ((person->AnimatorBodyStringMode & 6) != 0) {
        const auto guid =
            static_cast<std::uint32_t>(static_cast<std::uint16_t>(DefinitionAt(target, ObjdField::Guid1))) |
            (static_cast<std::uint32_t>(static_cast<std::uint16_t>(DefinitionAt(target, ObjdField::Guid2))) << 16);
        if ((!target->TypeRecord || target->TypeRecord->Key != 0x7c4) && guid != 0x7c4u) return;
    }
    const auto table = target->TypeRecord ? target->TypeRecord->Interactions : nullptr;
    if (!table) return;
    const auto candidate = [&](const Formats::Interaction& entry) {
        auto slot = std::make_shared<ActionQueueSlot>();
        slot->Person = person;
        slot->Owner = target;
        slot->Secondary = target;
        slot->RawDword10 = entry.TtaIndex;
        slot->Threshold = 50;
        slot->ActionTree = entry.ActionTree;
        slot->Flags = (entry.Flags & 0x100) != 0 ? 1 : 0;
        return slot;
    };
    std::vector<std::shared_ptr<ActionQueueSlot>> candidates;
    for (const auto& entry : table->Interactions()) candidates.push_back(candidate(entry));
    InteractionTestEvaluator::Evaluate(world, person, candidates, false);

    if (!dynamic_cast<XPerson*>(target)) return;
    const auto active = person->CurrentActionRecord;
    if (!active || !active->Owner) return;
    const auto activeTable = world.EffectiveInteractions(active->Owner);
    const auto* activeEntry = FirstByTtaIndex(activeTable, active->RawDword10, 2);
    if (!activeEntry) return;
    std::vector<std::shared_ptr<ActionQueueSlot>> joinCandidates;
    for (const auto& entry : table->Interactions()) {
        if (entry.JoiningIndex != activeEntry->TtaIndex) continue;
        auto slot = candidate(entry);
        slot->RecordKind = 1;
        slot->Parameters = {person->ClockManagerIndex, 0, 0, 0};
        joinCandidates.push_back(std::move(slot));
    }
    InteractionTestEvaluator::Evaluate(world, person, joinCandidates, false);
}

std::optional<std::string> InteractionMenus::String(StackFrame& frame, std::int16_t table, int index,
                                                    std::uint8_t language) {
    const auto* scope = dynamic_cast<const Content::BehaviorScope*>(frame.Table.get());
    if (!scope) return std::nullopt;
    return String(*scope->Private, static_cast<std::uint16_t>(table), static_cast<std::uint16_t>(index), language);
}

std::optional<std::string> InteractionMenus::String(const Formats::IffFile& file, std::uint16_t table,
                                                    std::uint16_t index, std::uint8_t language) {
    const auto* chunk = file.Find(Formats::ResourceType::Str, table);
    if (!chunk) return std::nullopt;
    const auto strings = Formats::StringTable::Read(file, *chunk).ForLanguage(language);
    return index < strings.size() ? std::optional<std::string>(strings[index]) : std::nullopt;
}

}  // namespace SimsEngine::Simulation
