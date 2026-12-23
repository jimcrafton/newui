#pragma once
// A message box newui draws itself, for platforms with no native one (Linux; plan 7.14): a Dialog with an icon, the
// text wrapped to a comfortable width, and a strip of buttons along the bottom, in the Fluent style the controls use.
// It behaves as Windows' MessageBox does: the first button is the default (Enter), Escape and the close button choose
// Cancel where there is one (OK on an OK-only box) and do nothing where there is none (Yes/No, Abort/Retry/Ignore).
// The platform half sizes the window around the client area this asks for and runs it modally (dialogs_wayland.cpp).
// Internal: not installed with the public headers.
#include <functional>
#include <string>
#include <vector>

#include "newui/dialogs.h"
#include "newui/font.h"
#include "newui/geometry.h"

namespace newui {

    class RootView;

    namespace detail {

        // A box's buttons, left to right as shown (the first is the default), with the result each gives and the name
        // a GUI test finds it by ("messageBoxOk", "messageBoxCancel", ...).
        struct MessageBoxChoice {
            std::string label;
            DialogResult result = DialogResult::None;
            std::string name;
        };
        std::vector<MessageBoxChoice> messageBoxChoices(MessageBoxButtons buttons);

        // The result Escape and the close button give, or None when the box can't be dismissed that way.
        DialogResult messageBoxDismissResult(MessageBoxButtons buttons);

        // text broken into lines no wider than maxWidth in font: at line breaks ("\n", "\r\n"), between words, and inside
        // a word that is wider than a line by itself. An empty text is one empty line.
        std::vector<std::string> wrapText(const std::string& text, const Font& font, float maxWidth);

        // Fills dialog (title, the views of its root view, its closing rules) with a message box. Returns the client
        // area the box needs, in device pixels; the platform makes the window that size (Dialog bounds include the
        // frame). Named views: "messageBoxRoot" (the root view), "messageBoxIcon", "messageBoxText", and the buttons.
        Size buildMessageBox(Dialog& dialog, const std::string& text, const std::string& title, MessageBoxButtons buttons,
                             MessageBoxIcon icon);

        // What showMessageBox() returns for a box closed with result: a box closed by Escape or its close button gets
        // messageBoxDismissResult() (Dialog itself reports Cancel).
        DialogResult messageBoxResult(MessageBoxButtons buttons, DialogResult result);

        // Called with each message box's root view before it is shown. GUI automation sets it (automation_wayland.cpp)
        // to expose the box's views, since the app never sees them.
        void setMessageBoxShownHook(std::function<void(RootView&)> hook);
        void messageBoxShown(RootView& root);

    }

}
