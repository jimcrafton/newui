#pragma once
// A keyboard's xkbcommon state, apart from Wayland so it can be tested with keymaps built from layout names
// (unittests/test_xkbkeyboard_linux.cpp): keymap and modifier state, keys to newui's virtual keys, typed text with dead
// keys and compose sequences. keyboard_wayland.cpp feeds it the compositor's keymap, modifiers and keys.
// Internal: not installed with the public headers.
#include <cstdint>
#include <string>

struct xkb_context;
struct xkb_keymap;
struct xkb_state;
struct xkb_compose_table;
struct xkb_compose_state;

namespace newui {

    namespace detail {

        class XkbKeyboard {
        public:
            // composeLocale: whose compose table to use; empty: the user's ($LC_ALL, $LC_CTYPE, $LANG), else en_US.UTF-8.
            explicit XkbKeyboard(const std::string& composeLocale = std::string());
            ~XkbKeyboard();

            XkbKeyboard(const XkbKeyboard&) = delete;
            XkbKeyboard& operator=(const XkbKeyboard&) = delete;

            // A keymap in xkb's text format (what wl_keyboard.keymap sends). False if it doesn't compile; the old one stays.
            bool setKeymap(const char* text);
            // A keymap from RMLVO names, e.g. layout "de", or "us,ru" for two layouts. Empty names: xkb's defaults.
            bool setKeymapNames(const std::string& layout, const std::string& variant = std::string(),
                                const std::string& options = std::string());
            bool ready() const { return state_ != nullptr; }

            // The compositor's modifier state (wl_keyboard.modifiers).
            void updateModifiers(std::uint32_t depressed, std::uint32_t latched, std::uint32_t locked, std::uint32_t group);
            // A key going down or up changes the modifier state itself: what a compositor works out and sends as
            // modifiers. For tests, and for keymaps used without one.
            void updateKeyState(std::uint32_t keycode, bool pressed);

            // newui's key mask (kmShift, kmCtrl, kmAlt) for the modifiers held now.
            std::uint32_t keyMask() const { return keyMask_; }

            struct Key {
                std::uint32_t vk = 0;   // newui's virtual key (keyboard_constants.h)
                std::string text;       // what the key typed, UTF-8; empty while a dead key or compose sequence waits
            };
            // A key pressed (xkb keycode: evdev code + 8). A repeat types again without going through compose.
            Key press(std::uint32_t keycode, bool repeat = false);
            // A key released: its virtual key.
            std::uint32_t release(std::uint32_t keycode) const;
            // Whether the keymap says the key repeats when held.
            bool repeats(std::uint32_t keycode) const;
            // Drops a half-typed compose sequence (focus left).
            void resetCompose();

        private:
            bool adopt(xkb_keymap* keymap);
            void refreshMask();
            std::uint32_t virtualKey(std::uint32_t keycode) const;

            std::string composeLocale_;
            xkb_context* context_ = nullptr;
            xkb_keymap* keymap_ = nullptr;
            xkb_state* state_ = nullptr;
            xkb_compose_table* composeTable_ = nullptr;
            xkb_compose_state* compose_ = nullptr;
            bool composeTried_ = false;
            std::uint32_t keyMask_ = 0;
        };

    }

}
