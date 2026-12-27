// Input methods on Windows (textinput_win32.h).
#include "textinput_win32.h"

#include "newui/controls.h"
#include "newui/keyboard_constants.h"
#include "newui/rootview.h"
#include "newui/subview.h"
#include "newui/utils.h"

#include <imm.h>

#include <algorithm>
#include <cctype>
#include <memory>
#include <tuple>

namespace newui::detail {

    namespace {

        class ImeContext {
        public:
            explicit ImeContext(HWND window) : window_(window), context_(::ImmGetContext(window)) {}
            ~ImeContext() {
                if (context_ != nullptr) {
                    ::ImmReleaseContext(window_, context_);
                }
            }
            ImeContext(const ImeContext&) = delete;
            ImeContext& operator=(const ImeContext&) = delete;
            explicit operator bool() const { return context_ != nullptr; }
            HIMC get() const { return context_; }

        private:
            HWND window_;
            HIMC context_;
        };

        std::u16string compositionString(HIMC context, DWORD which) {
            const LONG bytes = ::ImmGetCompositionStringW(context, which, nullptr, 0);
            if (bytes <= 0) {
                return {};
            }
            std::u16string text(std::size_t(bytes) / sizeof(char16_t), u'\0');
            ::ImmGetCompositionStringW(context, which, text.data(), DWORD(bytes));
            return text;
        }

        ImeChange changeOf(HIMC context, LPARAM what) {
            ImeChange change;
            if ((what & GCS_RESULTSTR) != 0) {
                change.result = compositionString(context, GCS_RESULTSTR);
            }
            if ((what & (GCS_COMPSTR | GCS_COMPATTR | GCS_CURSORPOS)) != 0) {
                change.composition = compositionString(context, GCS_COMPSTR);
                const LONG caret = ::ImmGetCompositionStringW(context, GCS_CURSORPOS, nullptr, 0);
                change.caret = caret >= 0 ? std::min(std::size_t(LOWORD(caret)), change.composition.size()) : change.composition.size();
                const LONG count = ::ImmGetCompositionStringW(context, GCS_COMPATTR, nullptr, 0);
                if (count > 0) {
                    std::vector<std::uint8_t> attributes(std::size_t(count), 0);
                    ::ImmGetCompositionStringW(context, GCS_COMPATTR, attributes.data(), DWORD(count));
                    std::tie(change.clauseStart, change.clauseLength) = convertedClause(attributes);
                }
            }
            return change;
        }

    }

    std::pair<std::size_t, std::size_t> convertedClause(const std::vector<std::uint8_t>& attributes) {
        const auto isTarget = [](std::uint8_t a) { return a == ATTR_TARGET_CONVERTED || a == ATTR_TARGET_NOTCONVERTED; };
        const auto first = std::find_if(attributes.begin(), attributes.end(), isTarget);
        const auto last = std::find_if_not(first, attributes.end(), isTarget);
        return {first == attributes.end() ? 0 : std::size_t(first - attributes.begin()), std::size_t(last - first)};
    }

    TextController* Win32TextInput::editableText() const {
        TextController* text = focusedTextController(root_);
        if (text == nullptr || text->inputTraits().isReadOnly() || text->inputTraits().isSecureTextEntry()) {
            return nullptr;
        }
        return text;
    }

    void Win32TextInput::update() {
        if (composition_.active() && composition_.view() != root_.focusedSubView()) {
            finishComposition();
        }
        const bool wanted = editableText() != nullptr;
        if (wanted != enabled_) {
            enabled_ = wanted;
            ::ImmAssociateContextEx(window_, nullptr, wanted ? IACE_DEFAULT : 0);
        }
    }

    void Win32TextInput::finishComposition() {
        if (!composition_.active()) {
            return;
        }
        composition_.finish(root_);
        // Cancelled, not completed: the text is in the control already, and a result would type it again.
        const ImeContext context(window_);
        if (context) {
            ::ImmNotifyIME(context.get(), NI_COMPOSITIONSTR, CPS_CANCEL, 0);
        }
    }

    void Win32TextInput::apply(const ImeChange& change) {
        if (!change.result.empty() || change.composition.empty()) {
            const bool composed = composition_.active();
            if (composed) {
                composition_.remove(root_);
            }
            const std::shared_ptr<bool> alive = root_.aliveFlag_;
            for (const char16_t unit : change.result) {
                const bool plain = unit < 0x80 && std::isgraph(int(unit)) != 0;
                root_.keyEvent(keKeyPress, 0, int(unit), 1, plain ? translateCharToVKCode(int(unit)) : std::uint32_t(vkUndefined));
                if (!*alive) {
                    return;
                }
            }
            if (composed) {
                composition_.end(root_);
            }
        }
        if (!change.composition.empty()) {
            composition_.set(root_, change.composition, change.caret, change.clauseStart, change.clauseLength);
        }
    }

    std::size_t Win32TextInput::compositionStart() const {
        if (composition_.active()) {
            return composition_.start();
        }
        const TextController* text = editableText();
        if (text == nullptr) {
            return 0;
        }
        return text->caret().position().isValid() ? text->caret().position().offset() : text->model().length();
    }

    void Win32TextInput::placeWindows() {
        if (editableText() == nullptr) {
            return;
        }
        const ImeContext context(window_);
        if (!context) {
            return;
        }
        const Rect caret = caretScreenRect(root_, compositionStart());
        POINT at = {LONG(caret.left()), LONG(caret.top())};
        ::ScreenToClient(window_, &at);
        COMPOSITIONFORM composition = {};
        composition.dwStyle = CFS_POINT;
        composition.ptCurrentPos = at;
        ::ImmSetCompositionWindow(context.get(), &composition);
        // Beside the line, never over it.
        CANDIDATEFORM candidates = {};
        candidates.dwStyle = CFS_EXCLUDE;
        candidates.ptCurrentPos = at;
        candidates.rcArea = {at.x, at.y, at.x + LONG(caret.width()), at.y + LONG(caret.height())};
        ::ImmSetCandidateWindow(context.get(), &candidates);
    }

    bool Win32TextInput::handleMessage(UINT message, WPARAM wParam, LPARAM lParam, LRESULT& outLRESULT) {
        switch (message) {
            case WM_IME_SETCONTEXT: {
                // The control draws what is composed; the candidate list stays the input method's.
                outLRESULT = ::DefWindowProcW(window_, message, wParam, lParam & ~LPARAM(ISC_SHOWUICOMPOSITIONWINDOW));
                return true;
            }

            case WM_IME_STARTCOMPOSITION: {
                if (editableText() == nullptr) {
                    return false;
                }
                placeWindows();
                return true;
            }

            case WM_IME_COMPOSITION: {
                if (editableText() == nullptr) {
                    return false;
                }
                ImeChange change;
                if (lParam != 0) {
                    const ImeContext context(window_);
                    if (!context) {
                        return false;
                    }
                    change = changeOf(context.get(), lParam);
                    if (change.result.empty() && (lParam & (GCS_RESULTSTR | GCS_COMPSTR | GCS_COMPATTR | GCS_CURSORPOS)) == 0) {
                        return true;   // readings and the like: nothing to show
                    }
                }
                const std::shared_ptr<bool> alive = root_.aliveFlag_;
                apply(change);
                if (*alive) {
                    placeWindows();
                }
                return true;
            }

            case WM_IME_ENDCOMPOSITION: {
                if (composition_.active()) {
                    apply(ImeChange());
                }
                return true;
            }

            case WM_IME_NOTIFY: {
                if (wParam == IMN_OPENCANDIDATE) {
                    placeWindows();
                }
                return false;
            }

            case WM_IME_REQUEST: {
                auto* query = reinterpret_cast<IMECHARPOSITION*>(lParam);
                if (wParam != IMR_QUERYCHARPOSITION || query == nullptr || query->dwSize < sizeof(IMECHARPOSITION) || editableText() == nullptr) {
                    return false;
                }
                const Rect at = caretScreenRect(root_, compositionStart() + std::min(std::size_t(query->dwCharPos), composition_.length()));
                const Rect control = root_.focusedSubView()->screenBounds();
                query->pt = {LONG(at.left()), LONG(at.top())};
                query->cLineHeight = UINT(at.height());
                query->rcDocument = {LONG(control.left()), LONG(control.top()), LONG(control.left() + control.width()), LONG(control.top() + control.height())};
                outLRESULT = TRUE;
                return true;
            }

            // A key the input method took: only its result counts.
            case WM_KEYDOWN: {
                return wParam == VK_PROCESSKEY;
            }

            case WM_LBUTTONDOWN: case WM_MBUTTONDOWN: case WM_RBUTTONDOWN: case WM_XBUTTONDOWN: case WM_POINTERDOWN:
            case WM_LBUTTONDBLCLK: case WM_MBUTTONDBLCLK: case WM_RBUTTONDBLCLK: case WM_XBUTTONDBLCLK: case WM_KILLFOCUS: {
                finishComposition();
                return false;
            }

            default: {
                return false;
            }
        }
    }

}
