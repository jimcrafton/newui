#pragma once
// What an input method needs from the focused text control, for NSTextInputClient (rootview_macos.mm) and text-input-v3
// (textinput_wayland.cpp): dead keys, accent and emoji pickers and input methods type through it. Text being composed is
// put into the control itself, underlined, until committed.
#include "newui/geometry.h"

#include <cstddef>
#include <string>

namespace newui {

    class RootView;
    class SubView;
    class TextController;

    namespace detail {

        // The focused TextField / TextControl's controller; null when something else (or nothing) has the focus.
        TextController* focusedTextController(RootView& root);

        class TextComposition {
        public:
            bool active() const { return view_ != nullptr; }
            // The control it is in; compare only, it may have gone.
            const SubView* view() const { return view_; }
            std::size_t start() const { return start_; }
            std::size_t length() const { return length_; }

            // What is composed now; empty if nothing is, or the control has gone.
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
            TextController* controller(RootView& root) const;  // null if the control has gone
            void underline(TextController& text, bool on);

            SubView* view_ = nullptr;
            std::size_t start_ = 0;
            std::size_t length_ = 0;
            std::size_t clauseStart_ = 0;   // within the composed text
            std::size_t clauseLength_ = 0;
        };

        // The caret's rectangle in screen pixels, for the candidate window and the pickers; empty without a text control.
        Rect caretScreenRect(RootView& root, std::size_t offset);

    }

}
