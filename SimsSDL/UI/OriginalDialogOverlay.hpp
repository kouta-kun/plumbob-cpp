#pragma once

// OriginalDialogOverlay.cs, with LiveUI.DrawDialog and the dialog keys of LiveController: the message, question, text
// entry and phone book dialogs. The book screens are shown as plain messages.
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "SimsSDL/Core/DialogAndPersonalityModels.hpp"
#include "SimsSDL/Core/OriginalMessageDialogLayout.hpp"
#include "SimsSDL/UI/UIOverlay.hpp"

namespace SimsSDL {

class LiveUI;

class OriginalDialogOverlay : public UIOverlay {
public:
    // Called with the button's code and the text of the answer.
    using Response = std::function<void(std::uint8_t code, const std::string& text)>;

    // Keeps references to the interface. Throws if the dialog is not valid or the game's art cannot be read.
    OriginalDialogOverlay(GameDialog dialog, const LiveUI& ui, const std::string& sceneDirectory, Response respond);

    const GameDialog& Dialog() const { return dialog_; }
    // Set once answered; the dialog stays up, greyed, until the simulation takes it away.
    bool Submitting = false;

    bool AcceptsTextInput() const { return dialog_.Kind == 3 && !Submitting && (dialog_.Blocking || inputFocused_); }
    // Typed text, UTF-8.
    void TextInput(std::string_view text);
    const std::string& EnteredText() const { return text_; }
    void SetText(std::string text) { text_ = std::move(text); }

    void Draw(const UIFrame& frame, std::vector<UIDraw>& draws) override;
    bool Covers(const UIFrame& frame, CGPoint point) const override;
    bool Modal() const override { return dialog_.Blocking && !Submitting; }
    bool Press(const UIFrame& frame, CGPoint point) override;
    void Release(const UIFrame& frame, CGPoint point) override;
    void Hover(const UIFrame& frame, CGPoint point) override;
    void Leave() override;
    bool Wheel(const UIFrame& frame, CGPoint point, int steps) override;
    bool KeyDown(std::uint32_t key, bool shift) override;

private:
    struct Sheet {
        UIImage Image;
        int Columns = 1, Rows = 1;

        explicit operator bool() const { return static_cast<bool>(Image.Texture); }
        CGSize FrameSize() const { return {Image.Size.Width / Columns, Image.Size.Height / Rows}; }
        Base::Vector4 TopLeftUV() const { return {0, 0, 1.0f / Columns, 1.0f / Rows}; }
        Base::Vector4 FrameUV() const {
            return {0, (Columns == 1 && Rows == 3 ? 1.0f : 0.0f) / Rows, 1.0f / Columns, 1.0f / Rows};
        }
    };
    struct ListRow {
        int Index = 0;
        CGRect Rect;
    };

    bool HasCloseBox() const { return static_cast<bool>(closeBox_); }
    bool PhoneBook() const { return dialog_.Kind == 10; }
    // Lays the dialog out for a canvas.
    void Prepare(const UIFrame& frame);
    void PreparePhoneBook(CGSize viewport);
    void Click(CGPoint local);
    void PhoneBookClick(CGPoint local);
    void Answer(std::uint8_t code, std::optional<std::string> text = std::nullopt);
    // Answers with the first of these codes that a button has.
    void Dismiss();

    const std::vector<GameDialog::PhoneBookContact>* Contacts() const;
    std::optional<int> SelectedContact() const;
    void MovePhoneBookSelection(int delta);
    void MovePhoneBookFamily(int delta);

    const UIImage& Label(const SimsBitmapFont& font, const std::string& text, std::uint32_t color);
    void AppendButton(std::vector<UIDraw>& draws, const CGRect& bounds, int state, float scale) const;
    void AppendScrollbar(std::vector<UIDraw>& draws, const CGRect& bar, int scroll, int maxScroll, float scale) const;
    int MaxMessageScroll() const;
    int VisibleLineCount() const;

    GameDialog dialog_;
    const LiveUI& ui_;
    Response respond_;
    SimsBitmapFont titleFont_, bodyFont_, buttonFont_;

    UIImage popup_, buttonSheet_, scrollbar_, inputBackground_, borderFocused_, borderUnfocused_;
    Sheet illustration_, peopleTemplate_, stub_, unknownFace_, closeBox_, phoneBackground_, phoneIcon_;
    bool usesStub_ = false;
    std::vector<std::vector<Sheet>> portraits_;  // by family and contact
    std::map<std::pair<const SimsBitmapFont*, std::pair<std::uint32_t, std::string>>, UIImage> labels_;

    CGSize viewport_{};
    OriginalMessageDialogLayout::Result layout_;
    std::vector<CGRect> buttonRects_;
    int scroll_ = 0, familyScroll_ = 0, contactScroll_ = 0, selectedFamily_ = 0;
    std::optional<int> selectedContact_;
    std::vector<ListRow> familyRows_, contactRows_;
    CGRect familyRect_, contactRect_, familyBar_, contactBar_, messageBar_;
    std::optional<int> hovered_, pressed_;
    std::optional<CGPoint> pointer_;  // on the logical canvas
    std::string text_;
    bool inputFocused_ = false;
};

}  // namespace SimsSDL
