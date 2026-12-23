#pragma once

#include <newui/dialogs.h>

#include <string>

namespace newui {

    class Button;
    class Label;
    class ScrollView;
    class TextControl;
    class TextField;

    // Asks for one piece of text: a message, a one-line field or a multi-line box, OK and Cancel. Loaded from
    // Resources/textinputdialog.newui (newui's Resources folder, copied next to the app).
    //   std::u16string text;
    //   if (TextInputDialog::ask(frame, "Rename", "New name:", text)) { ... }
    class TextInputDialog : public Dialog {
    public:
        static constexpr float kMultiLineHeight = 340.0f;   // the dialog's height with the multi-line box

        TextInputDialog();

        void setMessage(const std::string& message);
        // Multi-line: Enter adds a line; OK or Ctrl+Enter accepts. One line (the default): Enter accepts.
        void setMultiLine(bool multiLine);
        bool multiLine() const { return multiLine_; }
        void setText(const std::u16string& text);
        std::u16string text() const;
        void setOkText(const std::string& text);

        // Shows it modally over owner; true on OK. `text` is the starting text, and afterwards what the box held (on
        // Cancel too).
        static bool ask(Frame* owner, const std::string& title, const std::string& message, std::u16string& text,
                        bool multiLine = false);

    private:
        void accept();

        Label* message_ = nullptr;
        TextField* line_ = nullptr;
        ScrollView* scroll_ = nullptr;
        TextControl* box_ = nullptr;
        Button* ok_ = nullptr;
        Button* cancel_ = nullptr;
        bool multiLine_ = false;
    };

}
