// LiveController.HouseholdAndOutfits.cs, the household creation part and the outfit picker. The C# opens the creation
// screen over a lot that the daemon or the controller has loaded (OpenNeighborhoodHouse with createHousehold, or
// OpenHouseholdCreationInDaemon); this client has no daemon, so the controller of a lot started with
// LiveOptions::CreateHousehold shows it. Cancelling, or finishing for the family bin, hands over to a controller of the
// map (Next), with the family picker reopened where the C# reopens it. Left out: the daemon paths, audio, the
// tutorial and the sims call state. The outfit picker answers the dialogs of kind 6 and 9; sounds are left out.
#include <cstdio>
#include <filesystem>

#include "Base/Exceptions.hpp"
#include "SimsSDL/Core/GeometryAndJsonPrimitives.hpp"
#include "SimsSDL/LiveController.hpp"

namespace SimsSDL {

namespace {

std::string Text(const Base::Json& message, const char* name) {
    const auto* value = message.Find(name);
    return value && value->IsString() ? value->GetString() : std::string();
}

std::optional<int> Whole(const Base::Json& object, const char* name) {
    const auto* value = object.Find(name);
    return value && value->IsNumber() ? value->TryInt32() : std::nullopt;
}

std::optional<bool> Flag(const Base::Json& object, const char* name) {
    const auto* value = object.Find(name);
    if (value && value->kind() == Base::Json::Kind::True) return true;
    if (value && value->kind() == Base::Json::Kind::False) return false;
    return std::nullopt;
}

}  // namespace

// --- opening -----------------------------------------------------------------------------------------------------

// ApplyHouseholdState: the lot is up and nobody lives on it.
void LiveController::ApplyHouseholdState(const Base::Json& state) {
    const auto* sims = state.Find("sims");
    if (!creationLot_ || creation_ || !sims || !sims->IsArray()) return;
    const int house = Whole(state, "house").value_or(options_.House);
    bool emptyLot = true;
    for (const auto& entry : sims->Items())
        if (Flag(entry, "household").value_or(false)) emptyLot = false;
    if (house == *creationLot_ && emptyLot) {
        OpenHouseholdCreationOverlay(*creationLot_);
        PrewarmHouseholdAppearanceCatalog();
    }
}

// The creation screen as a layer: its quads, with the Sim pictures of the renderer between the background and the rest.
class HouseholdCreationScreen : public UIOverlay {
public:
    HouseholdCreationScreen(OriginalHouseholdCreationOverlay& creation, LotRenderer& renderer)
        : creation_(creation), renderer_(renderer) {}
    ~HouseholdCreationScreen() override { renderer_.PreviewPlacement.reset(); }

    void Draw(const UIFrame& frame, std::vector<UIDraw>& draws) override {
        const CGSize canvas{frame.Canvas.X, frame.Canvas.Y};
        const Uint64 now = SDL_GetTicks();
        renderer_.AdvancePreviewTurntable(last_ ? static_cast<float>(now - last_) / 1000.0f : 0.0f,
                                          !creation_.ShowsFamilyPage());
        last_ = now;
        Append(draws, creation_.DrawItems(canvas, 1.0f), 1.0f);
        std::map<int, Base::Vector4> rects;
        for (const auto& [key, rect] : creation_.PreviewRects(canvas, 1.0f)) rects[key] = ScaledRect(rect, 1.0f);
        renderer_.PreviewPlacement =  // after the background
            std::make_pair(BackgroundStripCount - 1, std::move(rects));
    }
    bool Covers(const UIFrame&, CGPoint) const override { return true; }
    bool Modal() const override { return true; }

private:
    OriginalHouseholdCreationOverlay& creation_;
    LotRenderer& renderer_;
    Uint64 last_ = 0;
};

void LiveController::OpenHouseholdCreationOverlay(int lot) {
    if (creation_) return;
    try {
        creation_ = std::make_unique<OriginalHouseholdCreationOverlay>(content_);
    } catch (const std::exception& error) {
        std::fprintf(stderr, "Household creation: %s\n", error.what());
        PresentLocalFeedback(ui_.Strings.MoveInErrorTitle(), error.what(), [this] { CancelHouseholdCreation(); });
        return;
    }
    creation_->PlaySound = [](const std::string&) {};  // audio is not ported
    creation_->ConfirmUnspent = [this](std::function<void()> finish) {
        PresentLocalConfirmation(ui_.Strings.Sim(13, "More Personality!"),
                                 ui_.Strings.Sim(14, "You haven't used all the personality points. Are you really done?"),
                                 ui_.Strings.YesButton(), ui_.Strings.NoButton(), std::nullopt,
                                 [finish = std::move(finish)](std::uint8_t code) {
                                     if (code == 0) finish();
                                 });
    };
    creation_->ClearPreview = [this] { ClearAppearancePreview(0); };
    creationScreen_ = std::make_unique<HouseholdCreationScreen>(*creation_, renderer_);
    ui_.ShowScreen(creationScreen_.get());
    DismissMenu();
    std::fprintf(stderr, "create a family on lot %d\n", lot);
}

// --- leaving -----------------------------------------------------------------------------------------------------

void LiveController::ConfirmCancelHouseholdCreation() {
    if (!creation_) return;
    PresentLocalConfirmation(ui_.Strings.FamilyCancelConfirmationTitle(), ui_.Strings.FamilyCancelConfirmationMessage(),
                             ui_.Strings.YesButton(), ui_.Strings.NoButton(), std::nullopt, [this](std::uint8_t code) {
                                 if (code == 0) CancelHouseholdCreation();
                             });
}

// RestoreNeighborhoodAfterHouseholdCreation and CancelHouseholdCreation: back to the map, which the program opens in a
// controller of its own (it stops this lot's server without saving). The picker reopens if it was where this came from.
void LiveController::CancelHouseholdCreation() {
    ClearAppearancePreview();
    next_ = options_;
    next_->House = 0;
    next_->MoveInFamily.reset();
    next_->LotSaveDisabled = false;
    next_->ReopenFamilyPicker = creationUnhoused_;
}

// --- the appearance requests ---------------------------------------------------------------------------------------

void LiveController::PrewarmHouseholdAppearanceCatalog() {
    if (!pendingAppearanceCatalogId_.empty()) return;
    pendingAppearanceCatalogKey_ = "m|adult|med";
    prewarmingAppearanceCatalog_ = true;
    pendingAppearanceCatalogId_ = bridge_.Send(
        "appearanceCatalog", Base::Json::Object({{"gender", "m"}, {"age", "adult"}, {"skin", "med"}}));
}

void LiveController::RequestHouseholdAppearanceCatalog(const std::string& gender, const std::string& age,
                                                       const std::string& skin) {
    if (!creation_) return;
    const std::string key = gender + "|" + age + "|" + skin;
    if (const auto cached = cachedAppearanceCatalogs_.find(key); cached != cachedAppearanceCatalogs_.end()) {
        queuedAppearanceCatalog_.reset();
        creation_->SetAppearanceCatalog(cached->second);
        if (const auto selection = creation_->AppearancePreviewSelection())
            RequestHouseholdAppearancePreview(selection->Gender, selection->Age, selection->Skin, selection->HeadChoice,
                                              selection->BodyChoice);
        return;
    }
    if (!pendingAppearanceCatalogId_.empty()) {
        queuedAppearanceCatalog_ = std::make_tuple(gender, age, skin);
        return;
    }
    pendingAppearanceCatalogKey_ = key;
    prewarmingAppearanceCatalog_ = false;
    pendingAppearanceCatalogId_ =
        bridge_.Send("appearanceCatalog", Base::Json::Object({{"gender", gender}, {"age", age}, {"skin", skin}}));
}

void LiveController::RequestHouseholdAppearancePreview(const std::string& gender, const std::string& age,
                                                       const std::string& skin, const std::string& head,
                                                       const std::string& body) {
    if (!creation_) return;
    if (creation_->ShowsFamilyPage()) {
        queuedAppearancePreview_.reset();
        return;
    }
    if (!pendingAppearancePreviewId_.empty()) {
        queuedAppearancePreview_ = std::make_tuple(gender, age, skin, head, body);
        return;
    }
    pendingAppearancePreviewId_ = bridge_.Send("appearancePreview", Base::Json::Object({{"gender", gender},
                                                                                         {"age", age},
                                                                                         {"skin", skin},
                                                                                         {"headChoice", head},
                                                                                         {"bodyChoice", body}}));
    pendingAppearancePreviewKey_ = 0;
}

std::string LiveController::Signature(const PreviewSelection& selection) {
    return selection.Gender + "|" + selection.Age + "|" + selection.Skin + "|" + selection.HeadChoice + "|" +
           selection.BodyChoice;
}

// The server writes every appearancePreview to the one cas-preview/preview.json, so the requests go one at a time.
void LiveController::SyncFamilyPortraits() {
    if (!creation_ || !creation_->ShowsFamilyPage()) return;
    const auto wanted = creation_->MemberPreviewSelections();
    for (auto it = familyPortraits_.begin(); it != familyPortraits_.end();) {
        if (wanted.count(it->first)) {
            ++it;
            continue;
        }
        ClearAppearancePreview(it->first);
        it = familyPortraits_.erase(it);
    }
    if (!pendingAppearancePreviewId_.empty() || !pendingAppearanceCatalogId_.empty()) return;
    for (const auto& [key, selection] : wanted) {  // in the order of the keys
        const auto signature = Signature(selection);
        if (const auto existing = familyPortraits_.find(key); existing != familyPortraits_.end() && existing->second == signature)
            continue;
        pendingAppearancePreviewId_ = bridge_.Send("appearancePreview", Base::Json::Object({{"gender", selection.Gender},
                                                                                             {"age", selection.Age},
                                                                                             {"skin", selection.Skin},
                                                                                             {"headChoice", selection.HeadChoice},
                                                                                             {"bodyChoice", selection.BodyChoice},
                                                                                             {"portrait", true}}));
        pendingAppearancePreviewKey_ = key;
        pendingAppearancePreviewSignature_ = signature;
        break;
    }
}

// Reads the preview the server has written and gives it to the renderer.
void LiveController::LoadAppearancePreview(const Base::Json& message, int key) {
    const auto* result = message.Find("result");
    if (Flag(message, "ok") != true || !result || !result->IsObject() ||
        Text(*result, "file") != "cas-preview/preview.json")
        throw ContentError(Text(message, "error").empty() ? "The preview response is invalid" : Text(message, "error"));
    const auto session = LotScene::ResolveRealPath(bridge_.Session());
    const auto url = LotScene::ResolveRealPath(session + "/cas-preview/preview.json");
    if (url.rfind(session + "/", 0) != 0) throw ContentError("The preview file escaped its session directory");
    const auto [preview, pixels] = HouseholdAppearancePreview::Load(url);
    renderer_.UpdateAppearancePreview(preview, pixels, key);
}

void LiveController::ClearAppearancePreview(std::optional<int> key) {
    renderer_.ClearAppearancePreview(key);
}

// --- submitting --------------------------------------------------------------------------------------------------

void LiveController::SubmitHouseholdCreation(const HouseholdCreationRequest& request) {
    PresentLocalConfirmation(
        ui_.Strings.FamilyDoneConfirmationTitle(), ui_.Strings.FamilyDoneConfirmationMessage(), ui_.Strings.YesButton(),
        ui_.Strings.NoButton(), std::nullopt, [this, request](std::uint8_t code) {
            if (code != 0 || !creation_) return;
            creation_->BeginSubmission();
            try {
                bridge_.Send("speed", Base::Json::Object({{"value", 0}}));
                std::vector<Base::Json> members;
                for (const auto& member : request.Members) {
                    auto fields = Base::Json::Object({{"name", member.Name},
                                                      {"bio", member.Bio},
                                                      {"code", member.Code},
                                                      {"skin", member.Skin}});
                    std::vector<Base::Json> personality;
                    for (const int value : member.Personality) personality.push_back(value);
                    fields.Set("personality", Base::Json::Array(std::move(personality)));
                    if (member.HeadChoice) fields.Set("headChoice", *member.HeadChoice);
                    if (member.BodyChoice) fields.Set("bodyChoice", *member.BodyChoice);
                    if (member.Zodiac) fields.Set("zodiac", *member.Zodiac);
                    members.push_back(std::move(fields));
                }
                auto payload = Base::Json::Object({{"familyName", request.FamilyName}});
                payload.Set("members", Base::Json::Array(std::move(members)));
                payload.Set("moveIn", !creationUnhoused_);
                if (!creationUnhoused_ && creationLot_ && *creationLot_ > 0) payload.Set("house", *creationLot_);
                const auto viewport = renderer_.SceneViewportAt(canvas_);
                if (const auto center = viewport ? renderer_.GroundTileAt({viewport->Size.X / 2, viewport->Size.Y / 2}, canvas_)
                                                 : std::nullopt) {
                    payload.Set("centerX", center->X);
                    payload.Set("centerY", center->Y);
                }
                pendingCreationId_ = bridge_.Send("createHousehold", std::move(payload));
            } catch (const std::exception& error) {
                creation_->Failed(error.what());
            }
        });
}

// --- input -------------------------------------------------------------------------------------------------------

void LiveController::ClickHouseholdCreation(Base::Vector2 point) {
    if (!creation_) return;
    creation_->Click(
        {point.X, point.Y}, {canvas_.X, canvas_.Y}, Scale(),
        [this](const HouseholdCreationRequest& request) { SubmitHouseholdCreation(request); },
        [this] { ConfirmCancelHouseholdCreation(); },
        [this](int index) {
            PresentLocalConfirmation(ui_.Strings.FamilyDeleteConfirmationTitle(),
                                     ui_.Strings.FamilyDeleteConfirmationMessage(), ui_.Strings.YesButton(),
                                     ui_.Strings.NoButton(), std::nullopt, [this, index](std::uint8_t code) {
                                         if (code == 0 && creation_) creation_->DeleteMember(index);
                                     });
        },
        [this](const std::string& gender, const std::string& age, const std::string& skin) {
            RequestHouseholdAppearanceCatalog(gender, age, skin);
        },
        [this](const std::string& gender, const std::string& age, const std::string& skin, const std::string& head,
               const std::string& body) { RequestHouseholdAppearancePreview(gender, age, skin, head, body); });
}

// ScreenKey: the keys the screen uses are sent to it in the codes of the C# (the NSEvent ones for the arrows).
bool LiveController::HouseholdCreationKey(SDL_Keycode key, bool) {
    if (!creation_) return false;
    const auto cancel = [this] { ConfirmCancelHouseholdCreation(); };
    if ((key == SDLK_RETURN || key == SDLK_KP_ENTER) && creation_->ShowsFamilyPage() &&
        creation_->SubmitFamilyIfReady([this](const HouseholdCreationRequest& request) { SubmitHouseholdCreation(request); }))
        return true;
    const char* code = nullptr;
    switch (key) {
        case SDLK_ESCAPE: code = "\x1b"; break;
        case SDLK_RETURN:
        case SDLK_KP_ENTER: code = "\r"; break;
        case SDLK_BACKSPACE: code = "\x7f"; break;
        case SDLK_DELETE: code = "\xEF\xA0\xA8"; break;     // U+F728
        case SDLK_LEFT: code = "\xEF\x9C\x82"; break;       // U+F702
        case SDLK_RIGHT: code = "\xEF\x9C\x83"; break;      // U+F703
        case SDLK_UP: code = "\xEF\x9C\x80"; break;         // U+F700
        case SDLK_DOWN: code = "\xEF\x9C\x81"; break;       // U+F701
        case SDLK_TAB: code = "\t"; break;
        case SDLK_PAGEUP: code = "\xEF\x9C\xAC"; break;     // U+F72C
        case SDLK_PAGEDOWN: code = "\xEF\x9C\xAD"; break;   // U+F72D
        case SDLK_HOME: code = "\xEF\x9C\xA9"; break;       // U+F729
        case SDLK_END: code = "\xEF\x9C\xAB"; break;        // U+F72B
        default: return true;  // letters arrive as text
    }
    creation_->Key(code, cancel);
    return true;
}

// Typed text goes in a character at a time.
void LiveController::HouseholdCreationText(std::string_view text) {
    for (std::size_t at = 0; at < text.size() && creation_;) {
        const auto lead = static_cast<unsigned char>(text[at]);
        const std::size_t length = lead < 0x80 ? 1 : lead < 0xE0 ? 2 : lead < 0xF0 ? 3 : 4;
        creation_->Key(std::string(text.substr(at, length)), [this] { ConfirmCancelHouseholdCreation(); });
        at += length;
    }
}

// --- what the server answers -------------------------------------------------------------------------------------

void LiveController::HouseholdResponse(const Base::Json& message) {
    if (Text(message, "type") != "response") return;
    const auto id = Text(message, "id");
    const bool ok = Flag(message, "ok").value_or(false);

    if (!id.empty() && id == pendingAppearanceCatalogId_) {
        pendingAppearanceCatalogId_.clear();
        const auto catalogKey = std::exchange(pendingAppearanceCatalogKey_, std::string());
        const bool wasPrewarm = std::exchange(prewarmingAppearanceCatalog_, false);
        std::optional<HouseholdAppearanceCatalog> catalog;
        if (const auto* result = message.Find("result"); ok && result && result->IsObject()) {
            try {
                catalog = HouseholdAppearanceCatalog::FromJson(*result);
            } catch (const std::exception&) {
                catalog.reset();
            }
        }
        const auto askQueued = [this] {
            if (!queuedAppearanceCatalog_) return;
            const auto [gender, age, skin] = *std::exchange(queuedAppearanceCatalog_, std::nullopt);
            RequestHouseholdAppearanceCatalog(gender, age, skin);
        };
        if (catalog) {
            if (!catalogKey.empty()) cachedAppearanceCatalogs_[catalogKey] = *catalog;
            if (queuedAppearanceCatalog_) {
                askQueued();
            } else if (!wasPrewarm && creation_) {
                creation_->SetAppearanceCatalog(*catalog);
                if (const auto selection = creation_->AppearancePreviewSelection())
                    RequestHouseholdAppearancePreview(selection->Gender, selection->Age, selection->Skin,
                                                      selection->HeadChoice, selection->BodyChoice);
            }
        } else if (!wasPrewarm) {
            queuedAppearanceCatalog_.reset();
            if (creation_)
                creation_->Failed(Text(message, "error").empty() ? "Appearance choices could not be loaded."
                                                                 : Text(message, "error"));
        } else {
            askQueued();
        }
    }

    if (!id.empty() && id == pendingAppearancePreviewId_) {
        pendingAppearancePreviewId_.clear();
        const int key = pendingAppearancePreviewKey_;
        if (key == 0) {
            if (creation_ && !creation_->ShowsFamilyPage()) {
                try {
                    LoadAppearancePreview(message);
                } catch (const std::exception& error) {
                    creation_->PreviewFailed(std::string("The Sim preview could not be loaded: ") + error.what());
                }
            } else {
                ClearAppearancePreview(0);
            }
        } else if (creation_) {
            const auto selections = creation_->MemberPreviewSelections();
            if (const auto found = selections.find(key);
                found != selections.end() && Signature(found->second) == pendingAppearancePreviewSignature_) {
                // Recorded before loading, so that a preview that fails is not asked for every frame.
                familyPortraits_[key] = pendingAppearancePreviewSignature_;
                try {
                    LoadAppearancePreview(message, key);
                } catch (const std::exception& error) {
                    std::fprintf(stderr, "Family member preview: %s\n", error.what());
                }
            }
        }
        if (queuedAppearancePreview_ && creation_) {
            const auto [gender, age, skin, head, body] = *std::exchange(queuedAppearancePreview_, std::nullopt);
            if (!creation_->ShowsFamilyPage()) RequestHouseholdAppearancePreview(gender, age, skin, head, body);
        } else {
            queuedAppearancePreview_.reset();
        }
    }

    if (!id.empty() && id == pendingCreationId_) {
        pendingCreationId_.clear();
        if (ok && creationUnhoused_) {
            // The family is in the bin; back to the map with the picker.
            std::fprintf(stderr, "household created in the family bin\n");
            CancelHouseholdCreation();
        } else if (ok) {
            ui_.ShowScreen(nullptr);
            ClearAppearancePreview();
            creation_.reset();
            creationScreen_.reset();
            familyPortraits_.clear();
            pendingAppearancePreviewId_.clear();
            creationLot_.reset();
            homeHouse_ = options_.House;
            std::fprintf(stderr, "household moved in\n");
            centreOnSelected_ = options_.AutoCenter;
            if (options_.Speed) bridge_.Send("speed", Base::Json::Object({{"value", *options_.Speed}}));
        } else {
            const auto reason = Text(message, "error");
            if (!reason.empty()) std::fprintf(stderr, "Household creation: %s\n", reason.c_str());
            if (creation_) creation_->Failed(ui_.Strings.MoveInErrorMessage());
        }
    }
}

// --- the outfit picker -------------------------------------------------------------------------------------------

void LiveController::OpenOutfitPicker(const std::string& token) {
    DismissMenu();
    pendingOutfitChoicesId_ = bridge_.Send("outfitChoices");
    pendingOutfitChoicesToken_ = token;
}

void LiveController::SendOutfitAnswer(const std::string& token, int code, const std::string& text) {
    bridge_.Send("dialogResponse", Base::Json::Object({{"token", token}, {"code", code}, {"text", text}}));
}

void LiveController::FinishOpeningOutfitPicker(const Base::Json& message, const std::string& token) {
    const auto* result = message.Find("result");
    std::vector<std::string> names;
    std::vector<int> values;
    if (result && result->IsObject())
        if (const auto* choices = result->Find("choices"); choices && choices->IsArray())
            for (const auto& choice : choices->Items()) {
                const auto* name = choice.Find("name");
                if (!name || !name->IsString()) continue;
                names.push_back(name->GetString());
                const auto number = Whole(choice, "value");
                values.push_back(number && *number >= 0 ? *number : static_cast<int>(values.size()));
            }
    if (Flag(message, "ok") != true || names.empty()) {
        if (const auto reason = Text(message, "error"); !reason.empty())
            std::fprintf(stderr, "Outfit choices: %s\n", reason.c_str());
        SendOutfitAnswer(token, 0, "-1");
        return;
    }
    try {
        outfit_ = std::make_unique<OriginalOutfitPickerOverlay>(
            token, result && Flag(*result, "pet").value_or(false), std::move(names), content_, ui_.Font, ui_.Strings);
        outfitPickerValues_ = std::move(values);
        if (const auto start = Whole(*result, "start"); start && *start > 0) outfit_->Move(*start);
        outfit_->OnAction = [this](const OriginalOutfitPickerOverlay::Action& action) { HandleOutfitPicker(action); };
        outfit_->OnDrawn = [this](int last, const Base::Vector4& rect) {
            const Uint64 now = SDL_GetTicks();
            renderer_.AdvancePreviewTurntable(outfitTicks_ ? static_cast<float>(now - outfitTicks_) / 1000.0f : 0.0f,
                                              !blockingDialog_);
            outfitTicks_ = now;
            renderer_.PreviewPlacement = std::make_pair(last, std::map<int, Base::Vector4>{{0, rect}});
        };
        ui_.Layers.Attach(UILayer::Dialog, *outfit_);
        RequestOutfitPreview();
        if (options_.AnswerDialogs) HandleOutfitPicker({OriginalOutfitPickerOverlay::ActionKind::Cancel, 0});
    } catch (const std::exception& error) {
        std::fprintf(stderr, "Outfit picker: %s\n", error.what());
        CloseOutfitPicker();
        SendOutfitAnswer(token, 0, "-1");
    }
}

void LiveController::RequestOutfitPreview() {
    if (!outfit_) return;
    pendingOutfitPreviewId_ = bridge_.Send("outfitPreview", Base::Json::Object({{"index", outfit_->Index()}}));
}

void LiveController::HandleOutfitPicker(const OriginalOutfitPickerOverlay::Action& action) {
    if (!outfit_) return;
    using Kind = OriginalOutfitPickerOverlay::ActionKind;
    switch (action.Kind) {
        case Kind::Previous:
        case Kind::Next:
            outfit_->Move(action.Kind == Kind::Previous ? -1 : 1);
            RequestOutfitPreview();
            break;
        case Kind::Buy: {
            const auto token = outfit_->Token();
            answeredDialogs_.insert(token);
            const auto index = static_cast<std::size_t>(action.Index);
            SendOutfitAnswer(token, 1,
                             std::to_string(index < outfitPickerValues_.size() ? outfitPickerValues_[index] : action.Index));
            CloseOutfitPicker();
            break;
        }
        case Kind::Cancel: {
            const auto token = outfit_->Token();
            answeredDialogs_.insert(token);
            SendOutfitAnswer(token, 0, "-1");
            CloseOutfitPicker();
            break;
        }
    }
}

void LiveController::CloseOutfitPicker() {
    pendingOutfitPreviewId_.clear();
    if (!outfit_) return;
    ui_.Layers.Detach(*outfit_);
    outfit_.reset();
    outfitTicks_ = 0;
    renderer_.PreviewPlacement.reset();
    ClearAppearancePreview();
    ui_.Gameplay().SetHoveredPeopleTip(std::nullopt);
}

void LiveController::OutfitResponse(const Base::Json& message) {
    if (Text(message, "type") != "response") return;
    const auto id = Text(message, "id");
    if (id.empty()) return;
    if (id == pendingOutfitChoicesId_) {
        pendingOutfitChoicesId_.clear();
        FinishOpeningOutfitPicker(message, std::exchange(pendingOutfitChoicesToken_, std::string()));
    } else if (id == pendingOutfitPreviewId_) {
        pendingOutfitPreviewId_.clear();
        if (!outfit_) return;
        try {
            LoadAppearancePreview(message);
        } catch (const std::exception& error) {
            ClearAppearancePreview();
            std::fprintf(stderr, "Outfit preview: %s\n", error.what());
        }
    }
}

}  // namespace SimsSDL
