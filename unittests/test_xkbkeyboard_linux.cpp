// The Wayland backend's keyboard translation (src/linux/wayland/xkbkeyboard.h) against keymaps built from layout names:
// virtual keys that follow the layout, typed text, modifiers, AltGr, dead keys, and the Latin fallback for shortcuts on
// non-Latin layouts. Needs xkbcommon's keymap data (xkeyboard-config); skips without it.
#include "xkbkeyboard.h"
#include "newui/keyboard_constants.h"

#include <linux/input-event-codes.h>

#include <gtest/gtest.h>

using newui::detail::XkbKeyboard;

namespace {

    // xkb keycodes are evdev codes + 8.
    constexpr std::uint32_t xkb(std::uint32_t evdev) { return evdev + 8; }

    // A keyboard with layout, the compose table fixed to en_US.UTF-8 so the user's locale doesn't matter.
    bool load(XkbKeyboard& keyboard, const char* layout) {
        return keyboard.setKeymapNames(layout);
    }

    // Presses and releases key with the modifier keys in mods held (each a evdev code), returning what the press gave.
    XkbKeyboard::Key typeWith(XkbKeyboard& keyboard, std::uint32_t key, std::initializer_list<std::uint32_t> mods = {}) {
        for (std::uint32_t mod : mods) {
            keyboard.updateKeyState(xkb(mod), true);
        }
        keyboard.updateKeyState(xkb(key), true);
        XkbKeyboard::Key result = keyboard.press(xkb(key));
        keyboard.updateKeyState(xkb(key), false);
        for (std::uint32_t mod : mods) {
            keyboard.updateKeyState(xkb(mod), false);
        }
        return result;
    }

}

#define REQUIRE_LAYOUT(keyboard, layout) \
    if (!load(keyboard, layout)) { GTEST_SKIP() << "no xkb keymap data for layout " << layout; }

TEST(XkbKeyboard, UsLettersDigitsAndText) {
    XkbKeyboard keyboard("en_US.UTF-8");
    REQUIRE_LAYOUT(keyboard, "us");
    auto a = typeWith(keyboard, KEY_A);
    EXPECT_EQ(a.vk, std::uint32_t(newui::vkLetterA));
    EXPECT_EQ(a.text, "a");
    auto shifted = typeWith(keyboard, KEY_A, { KEY_LEFTSHIFT });
    EXPECT_EQ(shifted.vk, std::uint32_t(newui::vkLetterA));
    EXPECT_EQ(shifted.text, "A");
    auto one = typeWith(keyboard, KEY_1);
    EXPECT_EQ(one.vk, std::uint32_t(newui::vkNumber1));
    EXPECT_EQ(one.text, "1");
    auto semicolon = typeWith(keyboard, KEY_SEMICOLON);
    EXPECT_EQ(semicolon.vk, std::uint32_t(newui::vkSemiColon));
    EXPECT_EQ(semicolon.text, ";");
}

TEST(XkbKeyboard, NamedKeys) {
    XkbKeyboard keyboard("en_US.UTF-8");
    REQUIRE_LAYOUT(keyboard, "us");
    EXPECT_EQ(typeWith(keyboard, KEY_ENTER).vk, std::uint32_t(newui::vkReturn));
    EXPECT_EQ(typeWith(keyboard, KEY_ENTER).text, "\r");
    EXPECT_EQ(typeWith(keyboard, KEY_KPENTER).vk, std::uint32_t(newui::vkReturn));
    EXPECT_EQ(typeWith(keyboard, KEY_BACKSPACE).vk, std::uint32_t(newui::vkBackSpace));
    EXPECT_EQ(typeWith(keyboard, KEY_BACKSPACE).text, "\b");
    EXPECT_EQ(typeWith(keyboard, KEY_TAB).vk, std::uint32_t(newui::vkTab));
    EXPECT_EQ(typeWith(keyboard, KEY_ESC).vk, std::uint32_t(newui::vkEscape));
    EXPECT_EQ(typeWith(keyboard, KEY_DELETE).vk, std::uint32_t(newui::vkDelete));
    EXPECT_EQ(typeWith(keyboard, KEY_LEFT).vk, std::uint32_t(newui::vkLeftArrow));
    EXPECT_EQ(typeWith(keyboard, KEY_PAGEDOWN).vk, std::uint32_t(newui::vkPgDown));
    auto f5 = typeWith(keyboard, KEY_F5);
    EXPECT_EQ(f5.vk, std::uint32_t(newui::vkF5));
    EXPECT_TRUE(f5.text.empty());
    EXPECT_EQ(typeWith(keyboard, KEY_LEFTSHIFT).vk, std::uint32_t(newui::vkShift));
    EXPECT_EQ(typeWith(keyboard, KEY_RIGHTCTRL).vk, std::uint32_t(newui::vkCtrl));
    EXPECT_EQ(typeWith(keyboard, KEY_LEFTALT).vk, std::uint32_t(newui::vkAlt));
}

TEST(XkbKeyboard, ModifierMask) {
    XkbKeyboard keyboard("en_US.UTF-8");
    REQUIRE_LAYOUT(keyboard, "us");
    EXPECT_EQ(keyboard.keyMask(), std::uint32_t(newui::kmUndefined));
    keyboard.updateKeyState(xkb(KEY_LEFTCTRL), true);
    keyboard.updateKeyState(xkb(KEY_LEFTSHIFT), true);
    EXPECT_EQ(keyboard.keyMask(), std::uint32_t(newui::kmCtrl | newui::kmShift));
    keyboard.updateKeyState(xkb(KEY_LEFTCTRL), false);
    keyboard.updateKeyState(xkb(KEY_LEFTSHIFT), false);
    keyboard.updateKeyState(xkb(KEY_LEFTALT), true);
    EXPECT_EQ(keyboard.keyMask(), std::uint32_t(newui::kmAlt));
    keyboard.updateKeyState(xkb(KEY_LEFTALT), false);
    EXPECT_EQ(keyboard.keyMask(), std::uint32_t(newui::kmUndefined));
}

TEST(XkbKeyboard, Repeats) {
    XkbKeyboard keyboard("en_US.UTF-8");
    REQUIRE_LAYOUT(keyboard, "us");
    EXPECT_TRUE(keyboard.repeats(xkb(KEY_A)));
    EXPECT_TRUE(keyboard.repeats(xkb(KEY_LEFT)));
    EXPECT_FALSE(keyboard.repeats(xkb(KEY_LEFTSHIFT)));
}

// Shortcuts follow the layout, as on Windows: on German QWERTZ the key that types z is Ctrl+Z.
TEST(XkbKeyboard, GermanKeysFollowTheLayout) {
    XkbKeyboard keyboard("en_US.UTF-8");
    REQUIRE_LAYOUT(keyboard, "de");
    auto y = typeWith(keyboard, KEY_Y);
    EXPECT_EQ(y.text, "z");
    EXPECT_EQ(y.vk, std::uint32_t(newui::vkLetterZ));
    auto z = typeWith(keyboard, KEY_Z);
    EXPECT_EQ(z.text, "y");
    EXPECT_EQ(z.vk, std::uint32_t(newui::vkLetterY));
    EXPECT_EQ(typeWith(keyboard, KEY_SEMICOLON).text, "\xC3\xB6");  // ö
}

// AltGr is the third level, not Alt: what it types must still be typed (keyDown drops text under Ctrl or Alt).
TEST(XkbKeyboard, GermanAltGrIsNotAlt) {
    XkbKeyboard keyboard("en_US.UTF-8");
    REQUIRE_LAYOUT(keyboard, "de");
    keyboard.updateKeyState(xkb(KEY_RIGHTALT), true);
    EXPECT_EQ(keyboard.keyMask() & (newui::kmAlt | newui::kmCtrl), 0u);
    auto at = keyboard.press(xkb(KEY_Q));
    keyboard.updateKeyState(xkb(KEY_RIGHTALT), false);
    EXPECT_EQ(at.text, "@");
}

TEST(XkbKeyboard, GermanDeadKeyComposes) {
    XkbKeyboard keyboard("en_US.UTF-8");
    REQUIRE_LAYOUT(keyboard, "de");
    auto dead = typeWith(keyboard, KEY_EQUAL);   // ´, a dead key on German layouts
    EXPECT_TRUE(dead.text.empty());
    auto e = typeWith(keyboard, KEY_E);
    if (e.text == "e") {
        GTEST_SKIP() << "no compose table for en_US.UTF-8";
    }
    EXPECT_EQ(e.text, "\xC3\xA9");  // é
    EXPECT_EQ(e.vk, std::uint32_t(newui::vkLetterE));
    // The sequence is over: the next e is plain.
    EXPECT_EQ(typeWith(keyboard, KEY_E).text, "e");
}

TEST(XkbKeyboard, ResetComposeDropsAHalfTypedSequence) {
    XkbKeyboard keyboard("en_US.UTF-8");
    REQUIRE_LAYOUT(keyboard, "de");
    EXPECT_TRUE(typeWith(keyboard, KEY_EQUAL).text.empty());
    keyboard.resetCompose();
    EXPECT_EQ(typeWith(keyboard, KEY_E).text, "e");
}

// A Russian layout types Cyrillic, yet Ctrl+C is still copy: the letter comes from another layout, or the key's place.
TEST(XkbKeyboard, RussianShortcutsUseLatinLetters) {
    XkbKeyboard keyboard("en_US.UTF-8");
    REQUIRE_LAYOUT(keyboard, "ru");
    auto c = typeWith(keyboard, KEY_C);
    EXPECT_EQ(c.text, "\xD1\x81");  // с
    EXPECT_EQ(c.vk, std::uint32_t(newui::vkLetterC));

    XkbKeyboard both("en_US.UTF-8");
    REQUIRE_LAYOUT(both, "us,ru");
    both.updateModifiers(0, 0, 0, 1);   // the second layout active
    auto c2 = both.press(xkb(KEY_C));
    EXPECT_EQ(c2.text, "\xD1\x81");
    EXPECT_EQ(c2.vk, std::uint32_t(newui::vkLetterC));
}

// The top row types digits with Shift on these layouts, yet Ctrl+1 is Ctrl and that key, as on Windows.
TEST(XkbKeyboard, TopRowDigitsWhereTheyNeedShift) {
    XkbKeyboard french("en_US.UTF-8");
    REQUIRE_LAYOUT(french, "fr");
    auto one = typeWith(french, KEY_1);
    EXPECT_EQ(one.text, "&");
    EXPECT_EQ(one.vk, std::uint32_t(newui::vkNumber1));
    EXPECT_EQ(typeWith(french, KEY_1, { KEY_LEFTCTRL }).vk, std::uint32_t(newui::vkNumber1));
    EXPECT_EQ(typeWith(french, KEY_0, { KEY_LEFTSHIFT }).text, "0");

    XkbKeyboard czech("en_US.UTF-8");
    REQUIRE_LAYOUT(czech, "cz");
    auto two = typeWith(czech, KEY_2);
    EXPECT_EQ(two.text, "\xC4\x9B");  // ě
    EXPECT_EQ(two.vk, std::uint32_t(newui::vkNumber2));

    XkbKeyboard us("en_US.UTF-8");
    REQUIRE_LAYOUT(us, "us");
    EXPECT_EQ(typeWith(us, KEY_3, { KEY_LEFTCTRL, KEY_LEFTSHIFT }).vk, std::uint32_t(newui::vkNumber3));
}

TEST(XkbKeyboard, FrenchAzertyLetters) {
    XkbKeyboard keyboard("en_US.UTF-8");
    REQUIRE_LAYOUT(keyboard, "fr");
    auto q = typeWith(keyboard, KEY_Q);
    EXPECT_EQ(q.text, "a");
    EXPECT_EQ(q.vk, std::uint32_t(newui::vkLetterA));
}
