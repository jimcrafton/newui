#pragma once

#include "newui/geometry.h"
#include "newui/text.h"

#include <cstddef>
#include <string>

namespace newui {

    // A text that is edited in a view which is no TextField or TextControl (a drawing's canvas). A view that has one set
    // (SubView::setTextInputClient()) gets the system's input methods while it has the focus: dead keys, the accent and emoji pickers
    // and composing Chinese, Japanese or Korean. Typed characters, and those chosen in an input method, reach the view's onKeyPress as
    // in any view, a whole code point at a time; the view puts them into its text itself. What is still being composed is put into the
    // text through this, to be drawn underlined.
    //
    // Offsets count UTF-16 units. Called on the UI thread only.
    //@reflect ignore=true
    class TextInputClient {
    public:
        virtual ~TextInputClient() = default;

        virtual std::size_t inputLength() const = 0;
        virtual std::u16string inputText(const text::TextRange& range) const = 0;

        // What is selected; empty, at the caret, when nothing is.
        virtual text::TextRange inputSelection() const = 0;
        // Whether the caret is at the start of the selection, not its end.
        virtual bool caretAtSelectionStart() const { return false; }
        // An empty range puts the caret there.
        virtual void selectInput(const text::TextRange& range) = 0;
        virtual void replaceInput(const text::TextRange& range, const std::u16string& text) = 0;

        // Around everything one composition changes: one undo step.
        virtual void beginComposition() {}
        virtual void endComposition() {}
        // What to underline: the composed text, and in it the clause being converted, thicker. An empty range takes the marks off.
        virtual void markComposition(const text::TextRange& composed, const text::TextRange& clause) = 0;

        // The caret's place before offset, in screen pixels: the candidate window and the pickers open there.
        virtual Rect caretScreenBounds(std::size_t offset) const = 0;

        virtual bool isInputReadOnly() const { return false; }
        // A password: no input method, and nobody is told what it says.
        virtual bool isInputSecure() const { return false; }
        virtual bool isInputMultiline() const { return false; }
    };

}
