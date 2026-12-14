#pragma once
// The places where shared controls.cpp touches the native window system. Implemented in src/win32/controls_win32.cpp,
// src/macos/controls_macos.mm and src/generic/controls_stub.cpp (the native-window hooks), and in
// src/generic/controls_fluent.cpp (Windows, Linux) and src/apple/controls_apple.cpp (the drawing hooks). Internal: not
// installed with the public headers.
#include "newui/platform.h"
#include "newui/themedstyles.h"
#include "newui/geometry.h"
#include <blend2d/blend2d.h>

namespace newui {

    class RootView;

    namespace detail {

        // A keystroke that moves or deletes by more than a character or row, as this platform spells it.
        enum class TextEditKey {
            None, WordLeft, WordRight, LineStart, LineEnd, ParagraphStart, ParagraphEnd, DocumentStart, DocumentEnd,
            // Like ParagraphStart/End, but stay put when already there.
            ThisParagraphStart, ThisParagraphEnd,
            // The deletions come last.
            DeleteWordBackward, DeleteWordForward, DeleteToLineStart, DeleteToParagraphEnd
        };
        // None for every key on Windows, where TextController's own handling covers it.
        TextEditKey textEditKey(std::uint32_t VKeyCode, std::uint32_t keyMask);

        // The system's multi-click window: its time, and how far (each way, in pixels) a click may stray from the last.
        unsigned doubleClickMilliseconds();
        float doubleClickSlopX();
        float doubleClickSlopY();

        // Tears down a popup's native window immediately (DropDownList's destructor); null or already gone: nothing.
        void destroyPopupWindow(NativeWindowHandle window);

        // The top-level native window a popup over root should be owned by: root's Frame, else the top-level window root's own
        // window lives under. Null when root has no live native window.
        NativeWindowHandle popupOwnerWindow(RootView& root);

        // The usable screen area (top/bottom, screen pixels) of the display owner is on. False if unknown.
        bool workAreaAround(NativeWindowHandle owner, float& top, float& bottom);

        // Gives keyboard focus back to root's native window.
        void focusNativeWindow(RootView& root);

        // A push button's label colour given the one it would normally use: the window's default button is drawn in the accent
        // colour on Apple, so its label turns white there. (Windows: unchanged.)
        BLRgba32 buttonLabelColor(const ThemedButtonStyle* style, BLRgba32 normal);

        // The expand/collapse glyph of a tree row (centred on cx, cy; size is its width) and the arrow of a drop-down list's button
        // (button: the arrow's cell; open: the popup is showing). Windows draws filled triangles, Apple chevrons.
        void paintExpandGlyph(BLContext& ctx, double cx, double cy, double size, bool expanded, BLRgba32 color);
        void paintDropDownArrow(BLContext& ctx, const Rect& button, bool open, bool enabled);

        // Adjusts the edit-style background of a list-like control (list, tree, table) - which, unlike a text field, wants its rows to
        // run to the border rather than sit inside text padding. Windows: nothing to do (the theme decides).
        void styleAsListEdit(ThemedEditStyle& style);

        // Whether a group box's caption sits on a window-coloured patch that hides the box's top edge behind it (a Windows group
        // box straddles its caption); Apple's box has its caption inside, so no patch.
        bool groupCaptionHasBackdrop();

    }

}
