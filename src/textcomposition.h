#pragma once
// What an input method needs from the focused text, for NSTextInputClient (rootview_macos.mm), text-input-v3
// (textinput_wayland.cpp) and IMM32 (textinput_win32.cpp): dead keys, accent and emoji pickers and input methods type through it.
// Text being composed is put into the text itself, underlined, until committed.
#include "newui/geometry.h"
#include "newui/textinputclient.h"

#include <cstddef>
#include <memory>
#include <string>

namespace newui {

    class RootView;
    class SubView;

    namespace detail {

        // The text of the focused view: a TextField's or TextControl's, or the TextInputClient a view has set. Null when something
        // else (or nothing) has the focus. Not to be kept: the view may go.
        std::shared_ptr<TextInputClient> focusedText(RootView& root);

        class TextComposition {
        public:
            bool active() const { return view_ != nullptr; }
            // The view it is in; compare only, it may have gone.
            const SubView* view() const { return view_; }
            // Whether what it is composed in no longer has the focus, or is no longer edited: it is to be finished.
            bool lost(RootView& root) const;
            std::size_t start() const { return start_; }
            std::size_t length() const { return length_; }

            // What is composed now; empty if nothing is, or the view has gone.
            std::u16string text(RootView& root) const;

            // Replaces the composed text (starting a composition over the selection if there is none). The caret goes
            // caretAt code units into it. The clause the input method is converting, clauseLength code units from
            // clauseStart, gets a thicker underline than the rest. An empty text ends the composition.
            void set(RootView& root, const std::u16string& text, std::size_t caretAt, std::size_t clauseStart = 0,
                     std::size_t clauseLength = 0);
            // Keeps what is composed, as typed text.
            void finish(RootView& root);
            // Takes the composed text out, for what was chosen to be typed in its place; end() then closes the undo step.
            void remove(RootView& root);
            void end(RootView& root);

        private:
            std::shared_ptr<TextInputClient> client(RootView& root) const;  // null if the view, or its text, has gone

            SubView* view_ = nullptr;
            const TextInputClient* set_ = nullptr;   // the view's own client, compared only; null for a text control
            std::size_t start_ = 0;
            std::size_t length_ = 0;
        };

        // The caret's rectangle in screen pixels, for the candidate window and the pickers; empty without a text.
        Rect caretScreenRect(RootView& root, std::size_t offset);

    }

}
