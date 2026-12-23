// The keyboard (docs/linux-wayland-port-plan.md 7.6): XkbKeyboard (the keymap through xkbcommon, keysyms to newui's
// virtual keys, typed text with dead keys and compose from the locale's compose table) and the Wayland side: the
// compositor's keymap and modifiers, client-side key repeat, keyboard focus. Text input methods (text-input-v3) are
// Phase 2b.
//
// Each press is delivered as Windows delivers it: a key down (registered hotkeys get it first), then one key press per
// UTF-16 unit of what it typed. A key held with Ctrl or Alt types nothing (Windows sends WM_SYSCHAR / control characters
// there, the Mac nothing). Repeats are a key down and its text again, each with a repeat count of 1.
#include "wayland.h"
#include "dragndrop_wayland.h"
#include "xkbkeyboard.h"
#include "newui/keyboard_constants.h"
#include "newui/runloop.h"

#include <xkbcommon/xkbcommon.h>
#include <xkbcommon/xkbcommon-compose.h>

#include <sys/mman.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <cstring>

namespace newui {

    namespace detail {

        namespace {

            // newui's key for a printable ASCII character: letters and digits, and the punctuation it names.
            std::uint32_t characterKey(std::uint32_t ch) {
                if (ch >= 'a' && ch <= 'z') return vkLetterA + (ch - 'a');
                if (ch >= 'A' && ch <= 'Z') return vkLetterA + (ch - 'A');
                if (ch >= '0' && ch <= '9') return vkNumber0 + (ch - '0');
                switch (ch) {
                    case ' ': return vkSpaceBar;
                    case '`': return vkLeftApostrophe;
                    case '~': return vkTilde;
                    case '!': return vkExclamation;
                    case '@': return vkCommercialAt;
                    case '#': return vkNumberSign;
                    case '$': return vkDollarSign;
                    case '%': return vkPercent;
                    case '^': return vkCircumflex;
                    case '&': return vkAmpersand;
                    case '*': return vkAsterix;
                    case '(': return vkOpenParen;
                    case ')': return vkCloseParen;
                    case '-': return vkHyphen;
                    case '_': return vkUnderbar;
                    case '=': return vkEqualsSign;
                    case '+': return vkPlusSign;
                    case '|': return vkUprightBar;
                    case '\\': return vkBackSlash;
                    case '[': return vkOpenBracket;
                    case '{': return vkOpenBrace;
                    case ']': return vkCloseBracket;
                    case '}': return vkCloseBrace;
                    case ';': return vkSemiColon;
                    case ':': return vkColon;
                    case '\'': return vkSingleQuote;
                    case '"': return vkDoubleQuote;
                    case ',': return vkComma;
                    case '<': return vkLessThan;
                    case '.': return vkPeriod;
                    case '>': return vkGreaterThan;
                    case '/': return vkForwardSlash;
                    case '?': return vkQuestionMark;
                    default: return vkUndefined;
                }
            }

            // Keys with no character of their own, by keysym (sym is the effective one: NumLock decides what a keypad
            // key is).
            std::uint32_t namedKey(xkb_keysym_t sym) {
                if (sym >= XKB_KEY_F1 && sym <= XKB_KEY_F12) {
                    return vkF1 + (sym - XKB_KEY_F1);
                }
                if (sym >= XKB_KEY_KP_0 && sym <= XKB_KEY_KP_9) {
                    return vkNumber0 + (sym - XKB_KEY_KP_0);
                }
                switch (sym) {
                    case XKB_KEY_Return: case XKB_KEY_KP_Enter: case XKB_KEY_ISO_Enter: return vkReturn;
                    case XKB_KEY_Tab: case XKB_KEY_ISO_Left_Tab: case XKB_KEY_KP_Tab: return vkTab;
                    case XKB_KEY_space: case XKB_KEY_KP_Space: return vkSpaceBar;
                    case XKB_KEY_BackSpace: return vkBackSpace;
                    case XKB_KEY_Escape: return vkEscape;
                    case XKB_KEY_Insert: case XKB_KEY_KP_Insert: return vkInsert;
                    case XKB_KEY_Delete: case XKB_KEY_KP_Delete: return vkDelete;
                    case XKB_KEY_Home: case XKB_KEY_KP_Home: return vkHome;
                    case XKB_KEY_End: case XKB_KEY_KP_End: return vkEnd;
                    case XKB_KEY_Prior: case XKB_KEY_KP_Prior: return vkPgUp;
                    case XKB_KEY_Next: case XKB_KEY_KP_Next: return vkPgDown;
                    case XKB_KEY_Left: case XKB_KEY_KP_Left: return vkLeftArrow;
                    case XKB_KEY_Right: case XKB_KEY_KP_Right: return vkRightArrow;
                    case XKB_KEY_Up: case XKB_KEY_KP_Up: return vkUpArrow;
                    case XKB_KEY_Down: case XKB_KEY_KP_Down: return vkDownArrow;
                    case XKB_KEY_Shift_L: case XKB_KEY_Shift_R: return vkShift;
                    case XKB_KEY_Control_L: case XKB_KEY_Control_R: return vkCtrl;
                    case XKB_KEY_Alt_L: case XKB_KEY_Alt_R: case XKB_KEY_Meta_L: case XKB_KEY_Meta_R: return vkAlt;
                    case XKB_KEY_Caps_Lock: return vkCapsLock;
                    case XKB_KEY_Scroll_Lock: return vkScrollLock;
                    case XKB_KEY_Pause: return vkPause;
                    case XKB_KEY_Print: return vkPrintScreen;
                    case XKB_KEY_KP_Add: return vkPlusSign;
                    case XKB_KEY_KP_Subtract: return vkMinusSign;
                    case XKB_KEY_KP_Multiply: return vkMultiplySign;
                    case XKB_KEY_KP_Divide: return vkDivideSign;
                    case XKB_KEY_KP_Decimal: return vkPeriod;
                    default: return vkUndefined;
                }
            }

            // The Latin character a key has in layout, or 0: unshifted (level 0) or with Shift (level 1).
            std::uint32_t baseCharacter(xkb_keymap* keymap, xkb_keycode_t keycode, xkb_layout_index_t layout,
                                        xkb_level_index_t level = 0) {
                const xkb_keysym_t* syms = nullptr;
                if (xkb_keymap_key_get_syms_by_level(keymap, keycode, layout, level, &syms) < 1) {
                    return 0;
                }
                const std::uint32_t ch = xkb_keysym_to_utf32(syms[0]);
                return ch >= 0x20 && ch < 0x7F ? ch : 0;
            }

            // The letter or digit at a key's place on a US QWERTY keyboard (xkb keycode = evdev code + 8), or 0.
            std::uint32_t qwertyCharacter(xkb_keycode_t keycode) {
                static const char rows[][11] = { "1234567890", "qwertyuiop", "asdfghjkl", "zxcvbnm" };
                static const xkb_keycode_t starts[] = { 2 + 8, 16 + 8, 30 + 8, 44 + 8 };   // KEY_1, KEY_Q, KEY_A, KEY_Z
                for (int row = 0; row < 4; ++row) {
                    const std::size_t length = std::strlen(rows[row]);
                    if (keycode >= starts[row] && keycode < starts[row] + length) {
                        return std::uint32_t(rows[row][keycode - starts[row]]);
                    }
                }
                return 0;
            }

            // Letters, digits and punctuation by what the layout puts on the key, unshifted, so shortcuts follow the layout
            // as they do on Windows ("Ctrl+Z" is the key that types z). A non-Latin layout has no Latin letter there:
            // then the first layout in the keymap that does decides, and with none the key's US QWERTY letter (Ctrl+C
            // on a Russian layout is still copy, as on Windows). A key whose digit needs Shift (the top row on French
            // and Czech layouts) is that digit, as on Windows: Ctrl+1 is Ctrl and that key.
            std::uint32_t virtualKey(xkb_keymap* keymap, xkb_state* state, xkb_keycode_t keycode, xkb_keysym_t sym) {
                const std::uint32_t named = namedKey(sym);
                if (named != vkUndefined) {
                    return named;
                }
                const xkb_layout_index_t active = xkb_state_key_get_layout(state, keycode);
                if (active != XKB_LAYOUT_INVALID) {
                    const std::uint32_t shifted = baseCharacter(keymap, keycode, active, 1);
                    if (shifted >= '0' && shifted <= '9') {
                        return characterKey(shifted);
                    }
                    if (const std::uint32_t ch = baseCharacter(keymap, keycode, active)) {
                        return characterKey(ch);
                    }
                }
                const xkb_layout_index_t layouts = xkb_keymap_num_layouts_for_key(keymap, keycode);
                for (xkb_layout_index_t layout = 0; layout < layouts; ++layout) {
                    if (const std::uint32_t ch = baseCharacter(keymap, keycode, layout)) {
                        const std::uint32_t vk = characterKey(ch);
                        if (vk >= vkLetterA && vk <= vkLetterZ) {
                            return vk;
                        }
                    }
                }
                if (const std::uint32_t ch = qwertyCharacter(keycode)) {
                    return characterKey(ch);
                }
                return vkUndefined;
            }

            // The compose table for locale, or for the user's ($LC_ALL, $LC_CTYPE, $LANG: what libc would pick); else
            // en_US.UTF-8 (the "C" locale has none, so dead keys would do nothing).
            xkb_compose_table* composeTable(xkb_context* context, const std::string& wanted) {
                const char* locale = wanted.empty() ? nullptr : wanted.c_str();
                for (const char* name : { "LC_ALL", "LC_CTYPE", "LANG" }) {
                    if (locale != nullptr) {
                        break;
                    }
                    const char* value = std::getenv(name);
                    if (value != nullptr && *value != '\0') {
                        locale = value;
                    }
                }
                xkb_compose_table* table = nullptr;
                if (locale != nullptr) {
                    table = xkb_compose_table_new_from_locale(context, locale, XKB_COMPOSE_COMPILE_NO_FLAGS);
                }
                if (table == nullptr) {
                    table = xkb_compose_table_new_from_locale(context, "en_US.UTF-8", XKB_COMPOSE_COMPILE_NO_FLAGS);
                }
                return table;
            }

        }

        std::uint32_t characterVirtualKey(std::uint32_t ch) { return characterKey(ch); }

        // XkbKeyboard

        XkbKeyboard::XkbKeyboard(const std::string& composeLocale) : composeLocale_(composeLocale) {}

        XkbKeyboard::~XkbKeyboard() {
            if (compose_ != nullptr) xkb_compose_state_unref(compose_);
            if (composeTable_ != nullptr) xkb_compose_table_unref(composeTable_);
            if (state_ != nullptr) xkb_state_unref(state_);
            if (keymap_ != nullptr) xkb_keymap_unref(keymap_);
            if (context_ != nullptr) xkb_context_unref(context_);
        }

        bool XkbKeyboard::setKeymap(const char* text) {
            if (context_ == nullptr) {
                context_ = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
            }
            return context_ != nullptr &&
                   adopt(xkb_keymap_new_from_string(context_, text, XKB_KEYMAP_FORMAT_TEXT_V1, XKB_KEYMAP_COMPILE_NO_FLAGS));
        }

        bool XkbKeyboard::setKeymapNames(const std::string& layout, const std::string& variant, const std::string& options) {
            if (context_ == nullptr) {
                context_ = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
            }
            if (context_ == nullptr) {
                return false;
            }
            xkb_rule_names names{};
            names.layout = layout.empty() ? nullptr : layout.c_str();
            names.variant = variant.empty() ? nullptr : variant.c_str();
            names.options = options.empty() ? nullptr : options.c_str();
            return adopt(xkb_keymap_new_from_names(context_, &names, XKB_KEYMAP_COMPILE_NO_FLAGS));
        }

        bool XkbKeyboard::adopt(xkb_keymap* keymap) {
            if (keymap == nullptr) {
                return false;
            }
            xkb_state* state = xkb_state_new(keymap);
            if (state == nullptr) {
                xkb_keymap_unref(keymap);
                return false;
            }
            if (state_ != nullptr) xkb_state_unref(state_);
            if (keymap_ != nullptr) xkb_keymap_unref(keymap_);
            keymap_ = keymap;
            state_ = state;
            keyMask_ = 0;
            if (!composeTried_) {
                composeTried_ = true;
                composeTable_ = composeTable(context_, composeLocale_);
                if (composeTable_ != nullptr) {
                    compose_ = xkb_compose_state_new(composeTable_, XKB_COMPOSE_STATE_NO_FLAGS);
                }
            }
            resetCompose();
            return true;
        }

        void XkbKeyboard::updateModifiers(std::uint32_t depressed, std::uint32_t latched, std::uint32_t locked,
                                          std::uint32_t group) {
            if (state_ != nullptr) {
                xkb_state_update_mask(state_, depressed, latched, locked, 0, 0, group);
                refreshMask();
            }
        }

        void XkbKeyboard::updateKeyState(std::uint32_t keycode, bool pressed) {
            if (state_ != nullptr) {
                xkb_state_update_key(state_, keycode, pressed ? XKB_KEY_DOWN : XKB_KEY_UP);
                refreshMask();
            }
        }

        void XkbKeyboard::refreshMask() {
            const auto active = [&](const char* name) {
                return xkb_state_mod_name_is_active(state_, name, XKB_STATE_MODS_EFFECTIVE) > 0;
            };
            std::uint32_t mask = kmUndefined;
            if (active(XKB_MOD_NAME_SHIFT)) mask |= kmShift;
            if (active(XKB_MOD_NAME_CTRL)) mask |= kmCtrl;
            if (active(XKB_MOD_NAME_ALT)) mask |= kmAlt;
            keyMask_ = mask;
        }

        void XkbKeyboard::resetCompose() {
            if (compose_ != nullptr) {
                xkb_compose_state_reset(compose_);
            }
        }

        bool XkbKeyboard::repeats(std::uint32_t keycode) const {
            return keymap_ != nullptr && xkb_keymap_key_repeats(keymap_, keycode) != 0;
        }

        std::uint32_t XkbKeyboard::virtualKey(std::uint32_t keycode) const {
            return detail::virtualKey(keymap_, state_, keycode, xkb_state_key_get_one_sym(state_, keycode));
        }

        std::uint32_t XkbKeyboard::release(std::uint32_t keycode) const {
            return state_ != nullptr ? virtualKey(keycode) : std::uint32_t(vkUndefined);
        }

        XkbKeyboard::Key XkbKeyboard::press(std::uint32_t keycode, bool repeat) {
            Key key;
            if (state_ == nullptr) {
                return key;
            }
            const xkb_keysym_t sym = xkb_state_key_get_one_sym(state_, keycode);
            key.vk = detail::virtualKey(keymap_, state_, keycode, sym);

            // Dead keys and compose sequences type nothing until they complete.
            if (compose_ != nullptr && !repeat && xkb_compose_state_feed(compose_, sym) == XKB_COMPOSE_FEED_ACCEPTED) {
                switch (xkb_compose_state_get_status(compose_)) {
                    case XKB_COMPOSE_COMPOSING:
                        return key;
                    case XKB_COMPOSE_COMPOSED: {
                        char buffer[64];
                        const int length = xkb_compose_state_get_utf8(compose_, buffer, sizeof(buffer));
                        if (length > 0 && std::size_t(length) < sizeof(buffer)) {
                            key.text.assign(buffer, std::size_t(length));
                        }
                        xkb_compose_state_reset(compose_);
                        return key;
                    }
                    case XKB_COMPOSE_CANCELLED:
                        xkb_compose_state_reset(compose_);
                        return key;
                    default:
                        break;
                }
            }
            char buffer[64];
            const int length = xkb_state_key_get_utf8(state_, keycode, buffer, sizeof(buffer));
            if (length > 0 && std::size_t(length) < sizeof(buffer)) {
                key.text.assign(buffer, std::size_t(length));
            }
            return key;
        }

        // The Wayland keyboard

        struct WaylandConnection::KeyboardEvents {
            static void keymap(void* data, wl_keyboard*, std::uint32_t format, std::int32_t fd, std::uint32_t size) {
                auto* c = static_cast<WaylandConnection*>(data);
                if (format != WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1) {
                    ::close(fd);
                    return;
                }
                void* text = mmap(nullptr, size, PROT_READ, MAP_PRIVATE, fd, 0);
                ::close(fd);
                if (text == MAP_FAILED) {
                    return;
                }
                c->stopRepeat();
                c->xkb_.setKeymap(static_cast<const char*>(text));
                munmap(text, size);
            }

            static void enter(void* data, wl_keyboard*, std::uint32_t, wl_surface* surface, wl_array*) {
                auto* c = static_cast<WaylandConnection*>(data);
                c->keyboardEntered(surface != nullptr ? WaylandWindow::fromSurface(surface) : nullptr);
            }

            static void leave(void* data, wl_keyboard*, std::uint32_t, wl_surface*) {
                static_cast<WaylandConnection*>(data)->keyboardLeft();
            }

            static void key(void* data, wl_keyboard*, std::uint32_t serial, std::uint32_t, std::uint32_t key, std::uint32_t state) {
                auto* c = static_cast<WaylandConnection*>(data);
                const bool pressed = state == WL_KEYBOARD_KEY_STATE_PRESSED;
                if (pressed) {
                    c->lastInputSerial = serial;
                    c->lastInputInjected = false;
                }
                // Evdev codes are 8 below xkb's.
                c->handleKey(key + 8, pressed, false);
            }

            static void modifiers(void* data, wl_keyboard*, std::uint32_t, std::uint32_t depressed, std::uint32_t latched,
                                  std::uint32_t locked, std::uint32_t group) {
                static_cast<WaylandConnection*>(data)->xkb_.updateModifiers(depressed, latched, locked, group);
            }

            static void repeatInfo(void* data, wl_keyboard*, std::int32_t rate, std::int32_t delay) {
                auto* c = static_cast<WaylandConnection*>(data);
                c->repeatRate_ = rate;
                c->repeatDelay_ = delay;
            }

            static const wl_keyboard_listener* listener() {
                static const wl_keyboard_listener l = [] {
                    wl_keyboard_listener result{};
                    result.keymap = &keymap;
                    result.enter = &enter;
                    result.leave = &leave;
                    result.key = &key;
                    result.modifiers = &modifiers;
                    result.repeat_info = &repeatInfo;
                    return result;
                }();
                return &l;
            }
        };

        void WaylandConnection::seatKeyboard(bool present) {
            if (present && keyboard_ == nullptr) {
                keyboard_ = wl_seat_get_keyboard(seat);
                wl_keyboard_add_listener(keyboard_, KeyboardEvents::listener(), this);
            } else if (!present && keyboard_ != nullptr) {
                releaseKeyboard();
            }
        }

        // The keyboard moving to or from one of the focused toplevel's popups is no change of focus.
        void WaylandConnection::keyboardEntered(WaylandWindow* window) {
            WaylandWindow* target = window != nullptr ? window->keyboardTarget() : nullptr;
            injectedKeyFocus_ = nullptr;
            if (keyboardLeavePending_) {
                keyboardLeavePending_ = false;
                if (target == keyboardFocus_) {
                    return;
                }
                if (WaylandWindow* old = keyboardFocus_) {
                    keyboardFocus_ = nullptr;
                    old->keyboardLeave();
                }
            }
            keyboardFocus_ = target;
            if (target != nullptr) {
                target->keyboardEnter();
            }
        }

        void WaylandConnection::keyboardLeft() {
            stopRepeat();
            xkb_.resetCompose();
            if (keyboardFocus_ == nullptr || keyboardLeavePending_) {
                return;
            }
            // Passed on after this batch of events, unless an enter for the same toplevel comes first.
            keyboardLeavePending_ = true;
            RunLoop::current().post(this, [this]() { flushKeyboardLeave(); });
        }

        void WaylandConnection::flushKeyboardLeave() {
            if (!keyboardLeavePending_) {
                return;
            }
            keyboardLeavePending_ = false;
            if (WaylandWindow* old = keyboardFocus_) {
                keyboardFocus_ = nullptr;
                old->keyboardLeave();
            }
        }

        void WaylandConnection::releaseKeyboard() {
            stopRepeat();
            if (seatVersion >= WL_KEYBOARD_RELEASE_SINCE_VERSION) {
                wl_keyboard_release(keyboard_);
            } else {
                wl_keyboard_destroy(keyboard_);
            }
            keyboard_ = nullptr;
            xkb_.updateModifiers(0, 0, 0, 0);
            keyboardLeavePending_ = false;
            if (WaylandWindow* window = keyboardFocus_) {
                keyboardFocus_ = nullptr;
                window->keyboardLeave();
            }
        }

        void WaylandConnection::stopRepeat() {
            if (repeatTimer_ != RunLoop::kInvalidTimerHandle) {
                RunLoop::current().cancelDelayed(repeatTimer_);
                repeatTimer_ = RunLoop::kInvalidTimerHandle;
            }
            repeatKey_ = 0;
        }

        void WaylandConnection::handleKey(std::uint32_t keycode, bool pressed, bool repeat) {
            WaylandWindow* window = keyboardFocus_;
            if (!xkb_.ready() || window == nullptr) {
                return;
            }
            if (!pressed) {
                if (repeatKey_ == keycode) {
                    stopRepeat();
                }
                window->keyUp(xkb_.release(keycode), xkb_.keyMask());
                return;
            }

            // Key repeat is the client's on Wayland: the compositor only says how fast.
            if (!repeat) {
                stopRepeat();
                if (repeatRate_ > 0 && xkb_.repeats(keycode)) {
                    repeatKey_ = keycode;
                    const auto interval = std::chrono::milliseconds(std::max(1, 1000 / repeatRate_));
                    repeatTimer_ = RunLoop::current().postDelayed(this, std::chrono::milliseconds(std::max(1, repeatDelay_)),
                        [this, keycode, interval]() {
                            repeatTimer_ = RunLoop::current().postDelayed(this, interval, [this, keycode]() {
                                handleKey(keycode, true, true);
                                return repeatKey_ != keycode;   // false: keep repeating
                            });
                            handleKey(keycode, true, true);
                            return true;
                        });
                }
            }

            const XkbKeyboard::Key key = xkb_.press(keycode, repeat);
            window->keyDown(key.vk, xkb_.keyMask(), key.text, repeat);
        }


        namespace {

            // What a key types without the layout's help (injected keys have no keycode): what xkb gives on a US layout.
            std::string injectedKeyText(std::uint32_t vk, std::uint32_t keys) {
                if ((keys & (kmCtrl | kmAlt)) != 0) {
                    return std::string();
                }
                const bool shift = (keys & kmShift) != 0;
                if (vk >= vkLetterA && vk <= vkLetterZ) {
                    return std::string(1, char((shift ? 'A' : 'a') + (vk - vkLetterA)));
                }
                if (vk >= vkNumber0 && vk <= vkNumber0 + 9 && !shift) {
                    return std::string(1, char('0' + (vk - vkNumber0)));
                }
                switch (vk) {
                    case vkSpaceBar: return " ";
                    case vkReturn: return "\r";
                    case vkTab: return "\t";
                    case vkBackSpace: return "\b";
                    case vkEscape: return "\x1b";
                    default: return std::string();
                }
            }

            std::uint32_t modifierBit(std::uint32_t vk) {
                switch (vk) {
                    case vkShift: return kmShift;
                    case vkCtrl: return kmCtrl;
                    case vkAlt: return kmAlt;
                    default: return 0;
                }
            }

        }

        // The window an injected press went to (a ToolFrame that activates), else the window with the keyboard, else the
        // newest toplevel; there, a popup that takes the keyboard (a PopupTool), which the compositor would have given
        // it, had the popup been opened by real input. Never a window a modal dialog has disabled: the dialog instead,
        // as it has the keyboard on Windows.
        WaylandWindow* WaylandConnection::injectedKeyWindow() const {
            WaylandWindow* window = injectedKeyFocus_ != nullptr ? injectedKeyFocus_
                                  : keyboardFocus_ != nullptr    ? keyboardFocus_
                                                                 : WaylandWindow::injectionTarget();
            if (window != nullptr && !window->toplevel()->isEnabled() && modalWindow() != nullptr) {
                window = modalWindow();
            }
            return window != nullptr ? window->toplevel()->injectedKeyTarget() : nullptr;
        }

        void WaylandConnection::injectKey(std::uint32_t vk, bool pressed) {
            if (dragInApp()) {
                if (vk == vkEscape && pressed) {
                    dragInAppCancelled();   // Escape ends a drag, as the compositor's do
                    pointerAfterDrag();
                }
                return;
            }
            WaylandWindow* window = injectedKeyWindow();
            if (const std::uint32_t bit = modifierBit(vk)) {
                injectedKeys_ = pressed ? (injectedKeys_ | bit) : (injectedKeys_ & ~bit);
            }
            if (window == nullptr) {
                return;
            }
            if (pressed) {
                lastInputInjected = true;
                window->keyDown(vk, keyMask(), injectedKeyText(vk, keyMask()), false);
            } else {
                window->keyUp(vk, keyMask());
            }
        }

        // Each character as a key of its own that types it, as Windows' VK_PACKET input does.
        void WaylandConnection::injectText(const std::string& text) {
            std::size_t i = 0;
            while (i < text.size()) {
                const unsigned char lead = static_cast<unsigned char>(text[i]);
                const std::size_t length = lead < 0x80 ? 1 : (lead & 0xE0) == 0xC0 ? 2 : (lead & 0xF0) == 0xE0 ? 3 : 4;
                const std::string character = text.substr(i, length);
                i += length;
                WaylandWindow* window = injectedKeyWindow();
                if (window == nullptr) {
                    return;
                }
                lastInputInjected = true;
                const std::uint32_t vk = lead < 0x80 ? characterVirtualKey(lead) : std::uint32_t(vkUndefined);
                window->keyDown(vk, keyMask(), character, false);
                window->keyUp(vk, keyMask());
            }
        }
    }

}
