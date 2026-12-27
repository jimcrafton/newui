// Input methods (textinput_wayland.h).
#include "textinput_wayland.h"
#include "wayland.h"
#include "newui/controls.h"
#include "newui/subview.h"
#include "newui/utils.h"

#include "text-input-unstable-v3-client-protocol.h"

#include <algorithm>
#include <cmath>

namespace newui {

    namespace detail {

        namespace {

            bool isHighSurrogate(char16_t c) { return c >= 0xD800 && c <= 0xDBFF; }
            bool isLowSurrogate(char16_t c) { return c >= 0xDC00 && c <= 0xDFFF; }

            std::size_t utf8Length(const std::u16string& text) { return utf16ToUtf8(text).size(); }

            // UTF-16 units in the first bytes bytes of UTF-8 text.
            std::size_t utf16Offset(const std::string& text, int bytes) {
                return utf8ToUtf16(text.substr(0, std::size_t(std::clamp<long>(bytes, 0, long(text.size()))))).size();
            }

            char16_t unitAt(const TextInputClient& text, std::size_t at) {
                const std::u16string unit = text.inputText(text::TextRange(at, 1));
                return unit.empty() ? u'\0' : unit[0];
            }

            // How far bytes bytes of UTF-8 reach from at, back or forward: whole characters, the UTF-16 offset there.
            std::size_t moveByBytes(const TextInputClient& text, std::size_t at, std::uint32_t bytes, bool forward) {
                const std::size_t length = text.inputLength();
                for (std::uint32_t moved = 0; moved < bytes && (forward ? at < length : at > 0);) {
                    const char16_t c = unitAt(text, forward ? at : at - 1);
                    const bool pair = forward ? isHighSurrogate(c) && at + 1 < length && isLowSurrogate(unitAt(text, at + 1))
                                              : isLowSurrogate(c) && at > 1 && isHighSurrogate(unitAt(text, at - 2));
                    moved += pair ? 4 : c < 0x80 ? 1 : c < 0x800 ? 2 : 3;
                    at = forward ? at + (pair ? 2 : 1) : at - (pair ? 2 : 1);
                }
                return at;
            }

            std::size_t caretOf(const TextInputClient& text) {
                const text::TextRange selected = text.inputSelection();
                return text.caretAtSelectionStart() ? selected.start() : selected.end();
            }

        }

        void applyTextInputChange(RootView& root, TextComposition& composition, const TextInputChange& change,
                                  const std::function<bool()>& alive) {
            const bool typing = !change.commit.empty() || change.deleteBefore > 0 || change.deleteAfter > 0;
            if (typing || change.preedit.empty()) {
                const bool composed = composition.active();
                if (composed) {
                    composition.remove(root);
                }
                if (change.deleteBefore > 0 || change.deleteAfter > 0) {
                    if (const std::shared_ptr<TextInputClient> text = focusedText(root)) {
                        const std::size_t caret = caretOf(*text);
                        const std::size_t from = moveByBytes(*text, caret, change.deleteBefore, false);
                        const std::size_t to = moveByBytes(*text, caret, change.deleteAfter, true);
                        if (to > from) {
                            text->selectInput(text::TextRange(from, 0));
                            text->replaceInput(text::TextRange(from, to - from), std::u16string());
                            text->selectInput(text::TextRange(from, 0));
                        }
                    }
                }
                for (char16_t unit : utf8ToUtf16(change.commit)) {
                    WaylandAccess::keyEvent(root, keKeyPress, 0, int(unit), 1,
                                            unit < 0x80 ? characterVirtualKey(unit) : std::uint32_t(vkUndefined));
                    if (!alive()) {
                        composition = TextComposition();
                        return;
                    }
                }
                if (composed) {
                    composition.end(root);
                }
            }
            if (!change.preedit.empty()) {
                const std::u16string text = utf8ToUtf16(change.preedit);
                // The caret is at cursor_begin; a cursor_end past it marks the clause being converted (-1: no caret).
                const bool hidden = change.cursorBegin < 0 || change.cursorEnd < 0;
                const std::size_t begin = hidden ? text.size() : utf16Offset(change.preedit, change.cursorBegin);
                const std::size_t end = hidden ? begin : utf16Offset(change.preedit, change.cursorEnd);
                composition.set(root, text, begin, begin, end > begin ? end - begin : 0);
            }
        }

        TextInputState textInputState(RootView& root, const TextComposition& composition) {
            TextInputState state;
            const std::shared_ptr<TextInputClient> text = focusedText(root);
            if (text == nullptr || text->isInputReadOnly()) {
                return state;
            }
            state.control = root.focusedSubView();
            if (text->isInputMultiline()) {
                state.hint |= ZWP_TEXT_INPUT_V3_CONTENT_HINT_MULTILINE;
            }
            if (text->isInputSecure()) {
                state.hint |= ZWP_TEXT_INPUT_V3_CONTENT_HINT_HIDDEN_TEXT | ZWP_TEXT_INPUT_V3_CONTENT_HINT_SENSITIVE_DATA;
                state.purpose = ZWP_TEXT_INPUT_V3_CONTENT_PURPOSE_PASSWORD;
                return state;
            }

            // The caret (or what is being composed there), and as much on each side as surely fits: 3 bytes a unit.
            constexpr std::size_t kSide = 650;
            const std::size_t length = text->inputLength();
            const bool composing = composition.active() && composition.view() == root.focusedSubView();
            const std::size_t caret = composing ? std::min(composition.start(), length) : caretOf(*text);
            const std::size_t after = composing ? std::min(composition.start() + composition.length(), length) : caret;
            std::size_t from = caret > kSide ? caret - kSide : 0, to = std::min(after + kSide, length);
            if (from > 0 && isLowSurrogate(unitAt(*text, from))) { ++from; }
            if (to < length && to > after && isLowSurrogate(unitAt(*text, to))) { --to; }
            std::size_t anchor = caret;
            const text::TextRange selected = text->inputSelection();
            if (!composing && selected.length() > 0) {
                anchor = std::clamp(caret == selected.start() ? selected.end() : selected.start(), from, to);
            }
            const auto textOf = [&](std::size_t a, std::size_t b) { return text->inputText(text::TextRange(a, b - a)); };
            state.surrounding = utf16ToUtf8(textOf(from, caret) + textOf(after, to));
            std::replace(state.surrounding.begin(), state.surrounding.end(), '\0', ' ');   // it is sent as a C string
            state.cursor = int(utf8Length(textOf(from, caret)));
            state.anchor = anchor <= caret ? int(utf8Length(textOf(from, anchor)))
                                           : state.cursor + int(utf8Length(textOf(caret, anchor)));
            state.hasSurrounding = true;
            return state;
        }

        struct WaylandTextInput::Events {
            static void enter(void* data, zwp_text_input_v3*, wl_surface* surface) {
                auto* t = static_cast<WaylandTextInput*>(data);
                t->window_ = surface != nullptr ? WaylandWindow::fromSurface(surface) : nullptr;
                t->sent_ = TextInputState();   // the compositor has forgotten it all
            }

            static void leave(void* data, zwp_text_input_v3*, wl_surface*) {
                auto* t = static_cast<WaylandTextInput*>(data);
                // What was being composed goes: an input method that keeps it has committed it by now.
                if (t->composition_.active()) {
                    if (RootView* root = t->root()) {
                        t->composition_.remove(*root);
                        t->composition_.end(*root);
                    }
                    t->composition_ = TextComposition();
                }
                t->window_ = nullptr;
                t->sent_ = TextInputState();
                t->pending_ = TextInputChange();
                t->kept_.clear();
                t->restart_ = false;
            }

            static void preedit(void* data, zwp_text_input_v3*, const char* text, std::int32_t begin, std::int32_t end) {
                TextInputChange& pending = static_cast<WaylandTextInput*>(data)->pending_;
                pending.preedit = text != nullptr ? text : "";
                pending.cursorBegin = begin;
                pending.cursorEnd = end;
            }

            static void commit(void* data, zwp_text_input_v3*, const char* text) {
                static_cast<WaylandTextInput*>(data)->pending_.commit = text != nullptr ? text : "";
            }

            static void deleteSurrounding(void* data, zwp_text_input_v3*, std::uint32_t before, std::uint32_t after) {
                TextInputChange& pending = static_cast<WaylandTextInput*>(data)->pending_;
                pending.deleteBefore = before;
                pending.deleteAfter = after;
            }

            // The serial says which of our states the input method had seen. There is nothing to do about an old one: the
            // change applies all the same, and update() then sends the state as it is.
            static void done(void* data, zwp_text_input_v3*, std::uint32_t serial) {
                static_cast<WaylandTextInput*>(data)->done(serial);
            }

            static const zwp_text_input_v3_listener* listener() {
                static const zwp_text_input_v3_listener l = [] {
                    zwp_text_input_v3_listener result{};
                    result.enter = &enter;
                    result.leave = &leave;
                    result.preedit_string = &preedit;
                    result.commit_string = &commit;
                    result.delete_surrounding_text = &deleteSurrounding;
                    result.done = &done;
                    return result;
                }();
                return &l;
            }
        };

        WaylandTextInput::WaylandTextInput(WaylandConnection& connection) : connection_(connection) {
            input_ = zwp_text_input_manager_v3_get_text_input(connection.textInputManager, connection.seat);
            zwp_text_input_v3_add_listener(input_, Events::listener(), this);
        }

        RootView* WaylandTextInput::root() const {
            WaylandWindow* target = window_ != nullptr ? window_->keyboardTarget() : nullptr;
            return target != nullptr && target->view() != nullptr ? target->view()->owner : nullptr;
        }

        void WaylandTextInput::done(std::uint32_t serial) {
            TextInputChange change = std::move(pending_);
            pending_ = TextInputChange();
            RootView* view = root();
            if (view == nullptr || !window_->toplevel()->isEnabled()) {
                return;
            }
            // Told to start over, GNOME may commit what was being composed, in its first answer (it depends on the input
            // method): finishComposition() has kept that already.
            if (!kept_.empty() && restartSerial_ != 0) {
                const bool again = change.commit == kept_;
                if (again) {
                    change.commit.clear();
                }
                if (again || serial >= restartSerial_) {
                    kept_.clear();
                }
            }
            fromInputMethod_ = true;
            applyTextInputChange(*view, composition_, change, [&]() { return root() == view; });
        }

        void WaylandTextInput::finishComposition() {
            if (!composition_.active()) {
                return;
            }
            RootView* view = root();
            if (view == nullptr) {
                composition_ = TextComposition();
                return;
            }
            kept_ = utf16ToUtf8(composition_.text(*view));
            composition_.finish(*view);
            restart_ = true;
            restartSerial_ = 0;   // not told yet
        }

        void WaylandTextInput::forgetWindow(WaylandWindow* window) {
            if (window_ == window) {
                window_ = nullptr;
                composition_ = TextComposition();
                sent_ = TextInputState();
                pending_ = TextInputChange();
            }
        }

        void WaylandTextInput::commit() {
            zwp_text_input_v3_commit(input_);
            ++commits_;
        }

        void WaylandTextInput::update() {
            if (window_ == nullptr) {
                return;   // requests are ignored until the next enter
            }
            RootView* view = root();
            if (composition_.active() && (view == nullptr || composition_.lost(*view))) {
                finishComposition();   // the focus moved to another text
            }
            TextInputState state;
            if (view != nullptr && window_->surface() != nullptr && window_->toplevel()->isEnabled()) {
                state = textInputState(*view, composition_);
            }
            if (state.control != nullptr) {
                const Rect caret = caretScreenRect(*view, composition_.active() ? composition_.start()
                                                                                : caretOf(*focusedText(*view)));
                const Point topLeft = window_->surfacePoint(Point(caret.left(), caret.top()));
                const Point bottomRight = window_->surfacePoint(Point(caret.left() + caret.width(), caret.top() + caret.height()));
                state.x = int(std::floor(topLeft.x));
                state.y = int(std::floor(topLeft.y));
                state.width = std::max(1, int(std::ceil(bottomRight.x)) - state.x);
                state.height = std::max(1, int(std::ceil(bottomRight.y)) - state.y);
            }
            const bool otherCause = !fromInputMethod_;
            fromInputMethod_ = false;
            const bool restart = restart_ || state.control != sent_.control;
            const bool told = restart_;
            restart_ = false;
            if (!restart && state == sent_) {
                return;
            }
            if (restart && sent_.control != nullptr) {
                zwp_text_input_v3_disable(input_);
                commit();
            }
            sent_ = state;
            if (told) {
                restartSerial_ = commits_ + (state.control != nullptr ? 1 : 0);
            }
            if (state.control == nullptr) {
                return;
            }
            if (restart) {
                zwp_text_input_v3_enable(input_);
            }
            if (state.hasSurrounding) {
                zwp_text_input_v3_set_surrounding_text(input_, state.surrounding.c_str(), state.cursor, state.anchor);
            }
            if (otherCause) {
                zwp_text_input_v3_set_text_change_cause(input_, ZWP_TEXT_INPUT_V3_CHANGE_CAUSE_OTHER);
            }
            zwp_text_input_v3_set_content_type(input_, state.hint, state.purpose);
            zwp_text_input_v3_set_cursor_rectangle(input_, state.x, state.y, state.width, state.height);
            commit();
        }

    }

}
