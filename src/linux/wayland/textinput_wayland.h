#pragma once
// Input methods through text-input-unstable-v3 (docs/linux-wayland-port-plan.md 7.7). The compositor runs the input
// method (ibus, fcitx): it takes the keys, and sends back text being composed (kept in the focused control, underlined:
// textcomposition.h) and text to type. newui tells it which text control has the focus, the text around the caret and
// where the caret is, so the candidate window opens there. Without the protocol keys type through xkbcommon's compose.
#include "../../textcomposition.h"

#include <cstdint>
#include <functional>
#include <string>

struct wl_surface;
struct zwp_text_input_v3;

namespace newui {

    namespace detail {

        class WaylandConnection;
        class WaylandWindow;

        // What the input method asks for, all at once (the events before a zwp_text_input_v3.done). Text is UTF-8, counts
        // are bytes of it.
        struct TextInputChange {
            std::string preedit;
            int cursorBegin = 0, cursorEnd = 0;   // the caret in preedit, bytes; -1: hidden; end past begin: the clause
            std::string commit;
            std::uint32_t deleteBefore = 0, deleteAfter = 0;
        };

        // Does it to the focused text control: the old composed text goes, then surrounding text, commit is typed (as key
        // presses, so a control's own rules hold), and preedit becomes the composed text. alive: whether root is still
        // there; asked after each character, as typing runs the application's handlers.
        void applyTextInputChange(RootView& root, TextComposition& composition, const TextInputChange& change,
                                  const std::function<bool()>& alive);

        // What the input method is told about the focused text control.
        struct TextInputState {
            const void* control = nullptr;             // whose text it is; null: nothing to type into (none focused, or read-only)
            // The text around the caret without what is being composed, UTF-8, at most 4000 bytes; a password's isn't told.
            bool hasSurrounding = false;
            std::string surrounding;
            int cursor = 0, anchor = 0;                // bytes into it
            std::uint32_t hint = 0, purpose = 0;       // zwp_text_input_v3's enums
            int x = 0, y = 0, width = 0, height = 0;   // the caret, logical, in the surface's coordinates

            bool operator==(const TextInputState& o) const {
                return control == o.control && hasSurrounding == o.hasSurrounding && surrounding == o.surrounding &&
                       cursor == o.cursor && anchor == o.anchor && hint == o.hint && purpose == o.purpose &&
                       x == o.x && y == o.y && width == o.width && height == o.height;
            }
        };

        // Without the caret's place (which needs the window).
        TextInputState textInputState(RootView& root, const TextComposition& composition);

        class WaylandTextInput {
        public:
            explicit WaylandTextInput(WaylandConnection& connection);

            // Tells the compositor what has changed since the last time: called before the run loop waits.
            void update();
            // Keeps what is being composed as typed text, and has the input method start over.
            void finishComposition();
            void forgetWindow(WaylandWindow* window);

            struct Events;

        private:
            RootView* root() const;   // the view that gets the text; null for none
            void done(std::uint32_t serial);
            void commit();

            WaylandConnection& connection_;
            zwp_text_input_v3* input_ = nullptr;
            WaylandWindow* window_ = nullptr;   // where the compositor has the text input focus
            TextComposition composition_;
            TextInputChange pending_;
            TextInputState sent_;
            bool restart_ = false;              // the input method is to forget what it was composing
            bool fromInputMethod_ = false;      // the text changed because of the input method, not the user or application
            std::uint32_t commits_ = 0;         // sent so far: what done's serial counts
            std::string kept_;                  // what finishComposition() last kept, and the commit that told the input
            std::uint32_t restartSerial_ = 0;   // method to start over (0: not sent): see done()
        };

    }

}
