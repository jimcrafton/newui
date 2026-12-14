#pragma once

// Hooks between the shared text.cpp (Caret, TextSelection, TextStorage, TextModel, decorations)
// and the per-platform text.cpp halves (win32/text_win32.cpp: DirectWrite/Direct2D;
// apple/text_apple.cpp: Core Text). Caret::systemCaretWidth() is defined per platform too.

namespace newui::text::detail {

    // The system caret blink interval in milliseconds, or 0 when blinking is disabled.
    unsigned caretBlinkMilliseconds();

}
