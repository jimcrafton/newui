#pragma once
// Input methods on Windows (IMM32; the TSF ones answer through it too): text being composed goes into the focused text control
// through TextComposition, as on macOS and Linux, and the input method's own windows (the candidate list) go to the caret.
#include "../textcomposition.h"

#include "newui/win32/winheaders.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace newui {

    class RootView;
    class TextController;

    namespace detail {

        // One WM_IME_COMPOSITION: what was chosen, then what is being composed now (empty: nothing). Offsets are UTF-16 units into it.
        struct ImeChange {
            std::u16string result;
            std::u16string composition;
            std::size_t caret = 0;
            std::size_t clauseStart = 0;
            std::size_t clauseLength = 0;
        };

        // The clause being converted, from GCS_COMPATTR's byte per unit: where it starts and its length, 0 when there is none.
        std::pair<std::size_t, std::size_t> convertedClause(const std::vector<std::uint8_t>& attributes);

        class Win32TextInput {
        public:
            Win32TextInput(RootView& root, HWND window) : root_(root), window_(window) {}

            // True when the message is dealt with. Typing what was chosen may close the window: the root view may be gone afterwards.
            bool handleMessage(UINT message, WPARAM wParam, LPARAM lParam, LRESULT& outLRESULT);
            // After every message: ends a composition whose control lost the focus, and turns the input method on for a control that takes
            // text and off for anything else (a password, a read-only text, a canvas with letter shortcuts).
            void update();
            void apply(const ImeChange& change);

            const TextComposition& composition() const { return composition_; }

        private:
            TextController* editableText() const;   // null when the focus is on nothing an input method may type into
            void finishComposition();               // keeps the text as it stands and tells the input method to start over
            void placeWindows();
            std::size_t compositionStart() const;   // or the caret, when nothing is composed

            RootView& root_;
            HWND window_;
            TextComposition composition_;
            bool enabled_ = true;   // a new window has the thread's input method
        };

    }

}
