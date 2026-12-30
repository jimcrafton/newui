#pragma once

#include "newui/color.h"
#include "newui/delegate.h"
#include "newui/editedruns.h"
#include "newui/font.h"
#include "newui/geometry.h"
#include "newui/models.h"
#include "newui/piecetree.h"
#include "newui/runloop.h"

#include <blend2d/blend2d.h>

#include <any>
#include <chrono>
#include <cstddef>
#include <functional>
#include <memory>
#include <string>
#include <vector>

// Forward declarations only - the full <d2d1.h>/<dwrite.h>/<comdef.h>/
// <comip.h> definitions (and every actual D2D/DWrite/COM call) live
// entirely inside text.cpp, so this header - pulled in by controls.h,
// and therefore practically everywhere - doesn't drag those in. This
// isn't just a header-weight nicety: <comdef.h> (needed for
// _COM_SMARTPTR_TYPEDEF/_com_ptr_t, see DirectWriteResources/
// TextRenderer's Impl in text.cpp) declares a *global* `Font` type (the
// classic OLE "StdFont" automation object) that collides with
// newui::Font the moment both are visible in the same translation unit -
// confirmed live: reflectgen's generated code (which does `using
// namespace newui;` and references `Font` unqualified) failed to compile
// with an ambiguous-symbol error the one time this header pulled
// <comdef.h> in directly. DirectWriteResources/TextRenderer both use the
// Pimpl idiom below specifically to keep that boundary intact - their
// own private _com_ptr_t members live in a text.cpp-only Impl struct,
// never named here. A COM interface like ID2D1Factory is declared as
// `interface ID2D1Factory : public IUnknown` in the real headers, and
// `interface` is just `#define`d to `struct` - so a bare `struct`
// forward declaration here is exactly what the real definition also is,
// safe to use as a reference/pointer return type below.
struct ID2D1Factory;
struct IDWriteFactory;
struct IDWriteFontCollection;
struct IWICImagingFactory;
struct IDWriteTextLayout;

namespace newui::text {

    // A single position within a TextStorage's content, expressed as a
    // plain character offset - TextStorage's own backing is a std::u16string
    // today, addressed by UTF-16 code-unit offset (see its own class
    // comment on how a future, more sophisticated backing stays valid
    // without this type changing). Deliberately not an opaque handle the
    // way UIKit's UITextPosition is - there's exactly one TextStorage
    // implementation right now, so there's nothing an opaque type would
    // usefully hide yet; this can grow into one later if a second, index-
    // incompatible backing ever needs it.
    class TextPosition {
    public:
        static const size_t Invalid = (size_t)-1;

        TextPosition() = default;
        explicit TextPosition(size_t offset) : offset_(offset) {}

        size_t offset() const { return offset_; }
        void setOffset(size_t offset) { offset_ = offset; }

        bool isValid() const { return offset_ != Invalid; }

        bool operator==(const TextPosition& other) const { return offset_ == other.offset_; }
        bool operator!=(const TextPosition& other) const { return !(*this == other); }
        bool operator<(const TextPosition& other) const { return offset_ < other.offset_; }
        bool operator<=(const TextPosition& other) const { return offset_ <= other.offset_; }
        bool operator>(const TextPosition& other) const { return other < *this; }
        bool operator>=(const TextPosition& other) const { return other <= *this; }

    private:
        size_t offset_ = Invalid;
    };

    // A contiguous run of text within a TextStorage - [start, start +
    // length). Deliberately start/length rather than UITextRange's own
    // start/end TextPosition pair: a zero-length range at a given offset
    // (an empty selection - i.e. just a caret) is a completely ordinary
    // value here (length() == 0), not a special case a caller has to
    // detect via start == end.
    class TextRange {
    public:
        static const size_t Invalid = (size_t)-1;

        TextRange() = default;
        TextRange(size_t start, size_t length) : start_(start), length_(length) {}

        size_t start() const { return start_; }
        void setStart(size_t start) { start_ = start; }

        size_t length() const { return length_; }
        void setLength(size_t length) { length_ = length; }

        // One past the last character this range covers - start() + length().
        size_t end() const { return start_ + length_; }

        bool isValid() const { return start_ != Invalid; }
        bool isEmpty() const { return length_ == 0; }

        bool contains(size_t offset) const { return offset >= start_ && offset < end(); }

        bool operator==(const TextRange& other) const {
            return start_ == other.start_ && length_ == other.length_;
        }
        bool operator!=(const TextRange& other) const { return !(*this == other); }

    private:
        size_t start_ = Invalid;
        size_t length_ = 0;
    };

    // Configuration knobs for how a TextField/TextControl accepts input -
    // loosely modeled on UIKit's UITextInputTraits, trimmed to what's
    // actually meaningful on a desktop keyboard: there's no software
    // keyboard here, so UITextInputTraits' autocapitalizationType/
    // keyboardType/returnKeyType and similar have no counterpart and are
    // deliberately left out.
    class TextInputTraits {
    public:
        bool isSecureTextEntry() const { return secureTextEntry_; }
        void setSecureTextEntry(bool value) { secureTextEntry_ = value; }

        bool isReadOnly() const { return readOnly_; }
        void setReadOnly(bool value) { readOnly_ = value; }

        // 0 (the default) means unlimited.
        size_t maxLength() const { return maxLength_; }
        void setMaxLength(size_t value) { maxLength_ = value; }

    private:
        bool secureTextEntry_ = false;
        bool readOnly_ = false;
        size_t maxLength_ = 0;
    };

    // A blinking text-insertion caret - a thin bar drawn at whatever
    // screen-space rect the owning control's layout engine (not yet built -
    // see TextLayoutEngine, Phase 3) computes for its current position().
    // Caret only owns *when* to be visible (blinking) and *what* position
    // it tracks, not where that position maps to on screen - draw() takes
    // that rect as a parameter rather than computing it, since this class
    // has no line-wrapping/hit-testing knowledge of its own to do so.
    //
    // Non-copyable: an active Caret owns a live RunLoop::postDelayed()
    // timer whose callback captures its own `this` - a copy would either
    // share that timer (double-cancel on the second destructor) or
    // silently not blink at all, neither of which is a sensible meaning
    // for "copy a caret".
    class Caret {
    public:
        // Fired whenever the blink timer flips isVisible() - NOT fired
        // from setPosition()/start()/stop() themselves, since those are
        // synchronous calls the caller already knows the outcome of at
        // the call site. Toggling a private bool has no effect on screen
        // by itself (this toolkit only repaints on an explicit
        // style().markDirty()/invalidate(), never just because time
        // passed) - the owning control's own job is to subscribe to this
        // and repaint (e.g. style().markDirty()) whenever it fires.
        // Confirmed live as a real, easy-to-miss gap: without this, a
        // caret blinks internally but visibly "waits for the mouse to
        // move" before the new state ever reaches the screen, since
        // mouse movement is what was incidentally triggering the only
        // repaints happening at all.
        typedef Delegate<Caret> VisibilityChangedDelegate;
        VisibilityChangedDelegate onVisibilityChanged;

        // Fired by setPosition() when the position actually changes.
        typedef Delegate<Caret> PositionChangedDelegate;
        PositionChangedDelegate onPositionChanged;

        Caret() = default;
        ~Caret();

        Caret(const Caret&) = delete;
        Caret& operator=(const Caret&) = delete;

        const TextPosition& position() const { return position_; }

        // Also resets the blink phase to solid/visible - matches every
        // real text editor's own behavior (typing, or clicking to
        // reposition, always shows a solid caret first rather than
        // picking up wherever the previous blink cycle left off).
        void setPosition(const TextPosition& position);

        const Color& color() const { return color_; }
        void setColor(const Color& color) { color_ = color; }

        // Whether this caret should currently be drawn, factoring in both
        // isActive() and the current blink phase - draw() itself checks
        // this, but exposed separately too in case a caller wants it
        // without actually painting (e.g. to decide whether a repaint is
        // even needed at all).
        bool isVisible() const { return active_ && visible_; }

        bool isActive() const { return active_; }

        // Starts blinking on runLoop - "active" meaning "this control
        // currently has keyboard focus and should show a caret at all".
        // A no-op if already active. Blink rate comes from
        // ::GetCaretBlinkTime() (the same source a real Win32 EDIT
        // control's caret uses) - if the user has disabled caret blinking
        // entirely via that accessibility setting, this stays solidly
        // visible instead, no timer needed.
        void start(RunLoop& runLoop);

        // Same as start(RunLoop&) but with an explicit blink interval
        // instead of ::GetCaretBlinkTime() - mainly so tests don't have
        // to wait on the real system blink rate, though a caller wanting
        // a non-default rate can use this directly too. interval <= 0
        // means "never blink, stay solidly visible" (same behavior
        // start(RunLoop&) falls back to for ::GetCaretBlinkTime()'s own
        // INFINITE/0).
        void start(RunLoop& runLoop, std::chrono::milliseconds interval);

        // Stops blinking and cancels the underlying timer - a no-op if
        // not currently active. Leaves isVisible() false (via
        // active_ == false) regardless of the blink phase at the moment
        // this is called - a caret with no focus draws nothing, not a
        // frozen solid/hidden bar depending on blink timing luck.
        void stop();

        // Paints a solid bar systemCaretWidth() pixels wide and height
        // pixels tall, top-left corner at topLeft, if isVisible() - a
        // no-op otherwise. Drawn in whatever local space ctx is already
        // translated/clipped to, matching every other paint()-style
        // method in this toolkit (see View::paint()). topLeft/height
        // describe where the layout engine (not yet built - Phase 3) has
        // positioned this caret's current position() on screen; the
        // bar's width is this class's own concern, not the caller's -
        // see systemCaretWidth().
        // width > 0: a half-transparent block that wide instead (overwrite mode's caret).
        void draw(BLContext& ctx, const Point& topLeft, float height, float width = 0.0f) const;

        // The system's current caret width in pixels (SPI_GETCARETWIDTH) -
        // the same accessibility-configurable value a real Win32 EDIT
        // control's own caret uses (default 1, but a user may have
        // widened it for visibility). Queried fresh on every call rather
        // than cached, matching UIColorManager::isDarkMode()'s own "ask
        // Windows live" convention - cheap, and can change at runtime via
        // WM_SETTINGCHANGE.
        static std::uint32_t systemCaretWidth();

    private:
        // The postDelayed() task - toggles visible_ and always returns
        // false (keep blinking) since only stop()/the destructor ever
        // end this early, never the task completing on its own.
        bool onBlinkTick();

        TextPosition position_;
        Color color_{0.0f, 0.0f, 0.0f, 1.0f};
        bool active_ = false;
        bool visible_ = true;

        // Both only meaningful while active_ - null/kInvalidTimerHandle
        // otherwise. runLoop_ is a bare, non-owning pointer: the RunLoop
        // itself is expected to outlive every Caret it's given to (same
        // "the loop outlives what's posted to it" assumption post()/
        // postIdle() callers already make throughout this toolkit).
        RunLoop* runLoop_ = nullptr;
        RunLoop::TimerHandle timerHandle_ = RunLoop::kInvalidTimerHandle;
    };

    // One or more selected ranges within a TextStorage - a vector rather
    // than a single TextRange to leave room for multiple, discontiguous
    // selections (e.g. a future column/block selection, or multi-cursor
    // editing) without a later, wider API change. setRange() below is
    // what every current caller actually uses (the ordinary "click and
    // drag" single-selection case) - addRange() is what a future multi-
    // selection caller would reach for instead.
    class TextSelection {
    public:
        // Fired around every mutation below (setRange()/addRange()/
        // clear()) - Before is vetoable (canChange starts true; a
        // subscriber sets it false to reject the change, the same
        // "starts true, a subscriber flips it to veto" convention
        // RunLoop::onEnding/onModalEnding already use), After is purely
        // informational, matching RunLoop's own onEnding/onEnd split.
        // range describes whatever this specific call is doing - the
        // range being set/added, or an invalid (default-constructed)
        // TextRange for clear() - not this selection's entire ranges()
        // state, which a listener can already read directly.
        //
        // Selection lives here, not on TextModel, deliberately - the
        // same split UIKit keeps: NSTextStorage (content) has no
        // selection concept at all; selectedTextRange and its change
        // notifications belong to UITextView/UITextField (the
        // interactive control), matching where TextSelection itself is
        // meant to be owned (a future TextField, not TextModel).
        typedef Delegate<TextSelection, const TextRange&, bool&> BeforeSelectionChangedDelegate;
        typedef Delegate<TextSelection, const TextRange&> AfterSelectionChangedDelegate;

        BeforeSelectionChangedDelegate onBeforeSelectionChanged;
        AfterSelectionChangedDelegate onAfterSelectionChanged;

        const std::vector<TextRange>& ranges() const { return ranges_; }

        // Replaces every existing range with just this one. A no-op if
        // onBeforeSelectionChanged vetoes.
        void setRange(const TextRange& range);

        // Adds another, independent selected range alongside whatever's
        // already selected, rather than replacing it - see this class's
        // own doc comment. A no-op if onBeforeSelectionChanged vetoes.
        void addRange(const TextRange& range);

        // A no-op if onBeforeSelectionChanged vetoes.
        void clear();

        bool isEmpty() const { return ranges_.empty(); }

        // Whether offset falls inside any one of this selection's ranges.
        bool contains(size_t offset) const;

        // The highlight color this selection paints with - if never
        // overridden via setColor(), this is UIColorManager::colorFor(
        // UIColorRole::HighlightBackground), resolved fresh (not cached)
        // on every call, the same "ask Windows live" convention
        // UIColorManager::colorFor() itself already documents - so this
        // always reflects the user's live Windows accent color and
        // Light/Dark mode setting rather than a fixed guess. Returned by
        // value (not const&) for exactly that reason: there's no single
        // long-lived Color object to hand back a reference to once the
        // live-lookup path can be taken.
        Color color() const;

        // Overrides the default system highlight color above with a
        // fixed one.
        void setColor(const Color& color) {
            colorOverride_ = color;
            hasColorOverride_ = true;
        }

        // Reverts to the live system default after a prior setColor().
        void resetColor() { hasColorOverride_ = false; }

        // Paints one highlight rect per entry in rects, in the same order
        // as ranges() - normally sourced from the layout engine's own
        // HitTestTextRange() (Phase 3), since this class has no layout
        // knowledge of its own to turn a TextRange into screen geometry,
        // the same split Caret::draw() draws along with its own
        // topLeft/height parameters. Only min(ranges().size(),
        // rects.size()) rects are actually drawn - a caller passing a
        // mismatched count gets a partial paint rather than an out-of-
        // bounds access.
        void draw(BLContext& ctx, const std::vector<Rect>& rects) const;
        // The same in `fill` (not color()).
        void draw(BLContext& ctx, const std::vector<Rect>& rects, const Color& fill) const;

    private:
        std::vector<TextRange> ranges_;
        Color colorOverride_;
        bool hasColorOverride_ = false;
    };

    // Owns a text buffer's actual content - insertion, deletion, and
    // character extraction, addressed throughout by plain offset/length
    // (TextPosition/TextRange above), never an iterator. The content is
    // a PieceTree (piecetree.h): edits and line queries are O(log n) at
    // any size, and snapshot() is an O(1) copy that later edits never
    // touch - what undo history and background readers hold on to.
    //
    // Pure text storage - no change notification of its own (no
    // onChanged-style delegate). A caller that needs to know when this
    // storage's content changes wraps it in a Model instead (see
    // TextModel), the same "storage vs. observable" split Document draws
    // between raw file content and Model::onChanged().
    class TextStorage {
    public:
        TextStorage() = default;
        explicit TextStorage(const std::u16string& text) : tree_(text) {}

        size_t length() const { return tree_.length(); }
        bool empty() const { return tree_.empty(); }

        // The whole content as one string - a convenience: it's built on demand and kept until
        // the next edit (O(n)), and the reference is good only until then. Prefer the range reads
        // below, or snapshot(), for anything that runs per keystroke or per frame.
        const std::u16string& text() const;
        void setText(const std::u16string& text);

        // The content as it is now, unaffected by later edits and safe to read on another thread
        // (O(1)).
        PieceTree snapshot() const { return tree_; }

        // The character at offset, or u'\0' if offset is out of range -
        // never throws (a caret one past the last character, or a stale
        // offset after a concurrent edit elsewhere, are both ordinary
        // situations for a caller to hit, not exceptional ones).
        char16_t at(size_t offset) const;

        // Where the caret goes from offset one character to the right / left: the next / previous
        // grapheme cluster boundary (Unicode UAX 29), so an emoji sequence, a letter with its
        // combining marks, a flag or a "\r\n" is one step. length() / 0 at the ends. Worked out
        // from the 1024 code units on either side of offset.
        size_t nextCaretStop(size_t offset) const;
        size_t previousCaretStop(size_t offset) const;

        // The characters range covers, clamped to this storage's current
        // length() - a range that runs past the end returns however much
        // of it actually exists rather than throwing.
        std::u16string substring(const TextRange& range) const;

        // Range-based reads: everything a reader needs without assuming the
        // content is one contiguous string (text() above is the exception,
        // and only a convenience). Anything that runs per keystroke or per
        // frame should use these. All clamp like substring() does.

        // Appends the characters range covers to out.
        void appendTo(const TextRange& range, std::u16string& out) const;

        // The offset of the first ch at or after from, or npos.
        static constexpr size_t npos = static_cast<size_t>(-1);
        size_t find(char16_t ch, size_t from = 0) const;

        // How many ch fall inside range.
        size_t count(char16_t ch, const TextRange& range) const;

        // Calls visit with each contiguous stretch of range, in order.
        void forEachChunk(const TextRange& range, const std::function<void(const char16_t*, size_t)>& visit) const;

        // Whole-content comparisons against a plain string, without copying
        // this one: equality, the length of the shared start, and of the
        // shared end (at most limit characters - callers pass what's left
        // after the shared start so the two can't overlap).
        bool equals(const std::u16string& other) const;
        size_t commonPrefixLength(const std::u16string& other) const;
        size_t commonSuffixLength(const std::u16string& other, size_t limit) const;

        // Line breaks are "\n", "\r\n" and a lone '\r' - the one rule the
        // layout engine, the folding gutter and the lexer all share.
        // findLineBreak() is the offset of the first break starting at or
        // after from (from must not be the '\n' of a "\r\n"), or npos, and
        // sets *terminatorLength (if given) to 1 or 2. countLineBreaks() is
        // how many breaks start inside range (a "\r\n" counts once, at its
        // '\r').
        size_t findLineBreak(size_t from, size_t* terminatorLength = nullptr) const;
        size_t countLineBreaks(const TextRange& range) const;

        // Lines: a line ends at a break. Always at least one line; an empty
        // one after a final break.
        size_t lineCount() const;
        // The offset line starts at (length() for a line past the last).
        size_t lineStart(size_t line) const;
        // The line offset is on (offset clamped to length()).
        size_t lineOfOffset(size_t offset) const;

        // Inserts text at offset (clamped to [0, length()]) - equivalent
        // to replace(TextRange(offset, 0), text).
        void insert(size_t offset, const std::u16string& text);

        // Removes range's own characters (clamped to this storage's
        // current length()) - equivalent to replace(range, u"").
        void remove(const TextRange& range);

        // Replaces range's own characters (clamped to this storage's
        // current length()) with replacement in one step - insert()/
        // remove() above are both expressed in terms of this.
        void replace(const TextRange& range, const std::u16string& replacement);

    private:
        PieceTree tree_;
        mutable std::u16string flat_;   // text()'s copy
        mutable bool flatValid_ = false;
    };

    // Wraps TextStorage as a Model (models.h) - the "storage vs.
    // observable" split TextStorage's own class comment already promises:
    // TextStorage itself fires no change notification, TextModel is what
    // a caller actually wires up to (via Model::onChanged and
    // Model::addView()) when it wants to know when this text has changed
    // and have every registered View marked dirty for its next repaint.
    // Composition, not inheritance - the same "a Model wraps real domain
    // data, doesn't reimplement its own storage" shape Document draws
    // between raw file content and Model::onChanged(), except TextModel
    // has no file-path/dirty-flag concept of its own: a text field's
    // content isn't inherently tied to a file - a caller wanting that
    // pairs a TextModel with its own Document instead, the same way a
    // caller wanting a captioned Slider already pairs it with its own
    // Label (see Slider's own class comment).
    //
    // storage() is read-only - every mutation goes through this class's
    // own setText()/insert()/remove()/replace() instead of a mutable
    // accessor, so onChanged()/updateAllViews() can never be silently
    // skipped by a caller reaching straight into the underlying
    // TextStorage.
    // Whether a BeforeChar/AfterChar event describes a single character
    // being inserted or removed - see TextModel::onBeforeChar.
    enum class CharChangeKind {
        Inserted,
        Removed
    };

    class TextModel : public Model {
    public:
        // Fired around every content-mutating call below
        // (setText()/insert()/remove()/replace()/clear()) - Before is
        // vetoable (canChange starts true; a subscriber sets it false to
        // reject the edit, the same convention RunLoop::onEnding/
        // onModalEnding already use for a vetoable event, and the same
        // real shape UIKit's own textView(_:shouldChangeTextIn:
        // replacementText:) has - reject or allow, not rewrite in place),
        // After is purely informational, matching RunLoop's own
        // onEnding/onEnd split. This is content's own change history -
        // see TextSelection::onBeforeSelectionChanged/
        // onAfterSelectionChanged for the separate, selection-only
        // events (this class has no relationship to TextSelection at
        // all - see this class's own doc comment on why).
        //
        // Char vs. RangeChanged is mutually exclusive per call, not
        // Char-as-a-specialization-of-RangeChanged: inserting or
        // removing exactly one character fires only the Char pair (the
        // common case for ordinary typing); everything else - a multi-
        // character insert/remove, replace() at any length, setText(),
        // clear() - fires only the RangeChanged pair. A listener that
        // wants to know about every content change regardless of size
        // has to subscribe to both.
        typedef Delegate<TextModel, size_t /*offset*/, char16_t, CharChangeKind, bool& /*canChange*/> BeforeCharDelegate;
        typedef Delegate<TextModel, size_t /*offset*/, char16_t, CharChangeKind> AfterCharDelegate;

        // range/replacement describe this specific edit (the span being
        // replaced and what it's being replaced with) in both Before and
        // After - not a before/after-shaped pair of different ranges;
        // After simply confirms the same edit Before already described
        // has now been applied. A caller wanting the range the
        // replacement now actually occupies can compute
        // TextRange(range.start(), replacement.size()) from either.
        typedef Delegate<TextModel, const TextRange&, const std::u16string& /*replacement*/, bool& /*canChange*/> BeforeRangeChangedDelegate;
        typedef Delegate<TextModel, const TextRange&, const std::u16string& /*replacement*/> AfterRangeChangedDelegate;

        BeforeCharDelegate onBeforeChar;
        AfterCharDelegate onAfterChar;
        BeforeRangeChangedDelegate onBeforeRangeChanged;
        AfterRangeChangedDelegate onAfterRangeChanged;

        TextModel() = default;
        explicit TextModel(const std::u16string& text) : storage_(text) {}

        const TextStorage& storage() const { return storage_; }

        size_t length() const { return storage_.length(); }
        bool empty() const override { return storage_.empty(); }

        const std::u16string& text() const { return storage_.text(); }

        // The content as it is now, unaffected by later edits and safe to read on another thread
        // (O(1)) - see TextStorage::snapshot().
        PieceTree snapshot() const { return storage_.snapshot(); }

        // The mutators are virtual so a subclass can watch every edit (HistoryTextModel, in
        // texthistory.h, records them for undo).

        // A no-op (storage() left exactly as it was) if onBeforeRangeChanged
        // vetoes.
        virtual void setText(const std::u16string& text);

        // A no-op if onBeforeChar (text.size() == 1) or
        // onBeforeRangeChanged (every other size, including 0) vetoes.
        virtual void insert(size_t offset, const std::u16string& text);

        // A no-op if onBeforeChar (range clamps to length 1) or
        // onBeforeRangeChanged (every other length) vetoes.
        virtual void remove(const TextRange& range);

        // Always goes through onBeforeRangeChanged/onAfterRangeChanged,
        // regardless of range's or replacement's length - see this
        // class's own doc comment on why a 1-for-1 replace() isn't
        // treated as a Char event. A no-op if vetoed.
        virtual void replace(const TextRange& range, const std::u16string& replacement);

        // Undo/redo: none here (always false); HistoryTextModel has them. On success
        // *affected (if given) is where the text that was put back now sits.
        virtual bool canUndo() const { return false; }
        virtual bool canRedo() const { return false; }
        virtual bool undo(TextRange* affected = nullptr) { (void)affected; return false; }
        virtual bool redo(TextRange* affected = nullptr) { (void)affected; return false; }
        // The next edit starts a new undo step (a caret move, a click, losing focus) - nothing
        // here.
        virtual void breakCoalescing() {}
        // Everything until the matching endGroup() is one undo step - nothing here (no history).
        virtual void beginGroup() {}
        virtual void endGroup() {}

        // Fired when what canUndo()/canRedo() answer may have changed: after an edit has been
        // recorded, after undo()/redo(), and when the history is reset. onChanged comes first and
        // sees the old answers; this one sees the new ones (a toolbar button follows it). Never
        // fires from a plain TextModel.
        typedef Delegate<TextModel> HistoryChangedDelegate;
        HistoryChangedDelegate onHistoryChanged;

        // Model: value()/setValue() bridge the generic std::any API to
        // this class's own typed text() above - value() returns text()
        // boxed as std::any(std::u16string); setValue() calls setText() if
        // newValue actually holds a std::u16string (a no-op otherwise,
        // rather than throwing std::bad_any_cast - matching TextStorage's
        // own "clamp/ignore, don't throw" convention for out-of-range
        // input). Neither calls the Model base version of itself - unlike
        // Document's own setValue() override, setText() below already
        // fires onChanged()/updateAllViews() on its own, so chaining to
        // Model::setValue() too would just fire onChanged() twice.
        std::any value(const std::any& key = std::any()) override;
        void setValue(const std::any& newValue, const std::any& key = std::any()) override;

        // Goes through onBeforeRangeChanged/onAfterRangeChanged the same
        // as any other whole-content replace - a no-op (storage() left
        // untouched, onCleared() never fires) if vetoed.
        void clear() override;

    protected:
        // For a subclass that keeps history: fires onHistoryChanged.
        void notifyHistoryChanged() { onHistoryChanged(*this); }

    private:
        // Fires onBeforeChar and returns whether the caller should
        // proceed (canChange's final value).
        bool fireBeforeChar(size_t offset, char16_t ch, CharChangeKind kind);

        // Fires onBeforeRangeChanged and returns whether the caller
        // should proceed (canChange's final value).
        bool fireBeforeRangeChanged(const TextRange& range, const std::u16string& replacement);

        // Every mutator above ends with this once its own After event
        // has already fired - fires onChanged() (so an owning Controller/
        // TextField can react generically) and updateAllViews() (so every
        // View registered via Model::addView() repaints), the same
        // pairing Model::updateAllViews()'s own doc comment describes a
        // subclass typically wanting alongside onChanged().
        void notifyChanged() {
            onChanged(*this);
            updateAllViews();
        }

        TextStorage storage_;
    };

    // Process-wide Direct2D/DirectWrite factories - Microsoft's own
    // guidance is to create these exactly once and keep them alive for
    // the whole process ("create a single Direct2D factory at the
    // beginning of the application and maintain a reference to it for
    // the life of the application" - ID2D1Factory's own docs), not per-
    // control - same "resolve once, cache for the process" shape
    // FontManager already uses for BLFont, just for a different
    // rendering stack that TextRenderer (below) bridges into this
    // toolkit's own Blend2D-based one.
    //
    // Meyer's singleton, like FontManager/UIColorManager - lazily
    // created on first use, no per-instance state, so callers reach it
    // via the static accessors below rather than constructing one
    // themselves.
    class DirectWriteResources {
    public:
        // All three below throw std::runtime_error if the resource they
        // return never got created successfully - not a mundane,
        // recoverable failure the way a single CreateTextFormat()/
        // CreateBitmap() call failing is (those are checked and degrade
        // to a no-op render() instead - see TextRenderer), but a sign
        // this process's whole D2D/DWrite/WIC stack is unavailable,
        // which shouldn't happen on any supported Windows version.
        // Throwing matches Button::paint()'s own precedent for a
        // comparably "should never happen" condition (its own BLFont-
        // resolution check, controls.cpp) rather than every caller
        // null-dereferencing instead.
        static ID2D1Factory& d2dFactory();
        static IDWriteFactory& dwriteFactory();

        // The fonts a text format resolves family names against: the system's plus every file
        // FontManager::addFontFile() registered, or null (the system's own) while none is. Built on first use
        // after the registered set changes (FontManager::registeredFontVersion()), so register fonts before the
        // first text is drawn; a format already created keeps the collection it had. Null too if this Windows
        // has no IDWriteFactory5 (before Windows 10 1703). Owned here; do not release.
        static IDWriteFontCollection* fontCollection();

        // WIC (Windows Imaging Component) - what TextRenderer uses to
        // create an IWICBitmap a D2D render target can draw directly
        // into, then read pixels back out of via IWICBitmapLock (no
        // GDI/DIB/HDC involved anywhere - see TextRenderer's own class
        // comment). Unlike d2dFactory()/dwriteFactory() above, creating
        // this needs COM initialized on the calling thread
        // (IWICImagingFactory only comes from CoCreateInstance) -
        // handled inside this class's own constructor, tolerating
        // "already initialized" (S_FALSE) as success, since the real app
        // already has COM initialized by the time this runs
        // (RunLoop::run() calls OleInitialize()).
        static IWICImagingFactory& wicFactory();

        DirectWriteResources(const DirectWriteResources&) = delete;
        DirectWriteResources& operator=(const DirectWriteResources&) = delete;

    private:
        DirectWriteResources();
        // Declared (not = default) and defined in text.cpp, where Impl
        // is a complete type - see this file's own top-of-file comment
        // on why Impl (holding the real _com_ptr_t members) can't be
        // named here.
        ~DirectWriteResources();

        static DirectWriteResources& instance();

        struct Impl;
        std::unique_ptr<Impl> impl_;
    };

    // Bridges DirectWrite/Direct2D text painting into this toolkit's own
    // Blend2D-based rendering - packages the spike proven out in
    // examples/directwrite1.cpp into reusable machinery instead of every
    // control hand-rolling its own copy. Owns a private pixel buffer
    // (entirely separate from whatever BLContext a caller's own paint()
    // eventually blits into - same "hand it its own buffer rather than
    // reach into anything shared" shape gfx::Image already uses),
    // wrapped as an IWICBitmap (DirectWriteResources::wicFactory()) that
    // a D2D render target draws directly into - no GDI, no DIB, no HDC
    // anywhere in this path (an earlier version used an
    // ID2D1DCRenderTarget bound to a DIB-backed HDC per render() call;
    // WIC lets D2D write straight into a plain buffer instead). render()
    // draws text via a fresh IDWriteTextLayout, then wraps that same
    // buffer directly into a BLImage (zero copy, zero conversion -
    // DXGI_FORMAT_B8G8R8A8_UNORM/D2D1_ALPHA_MODE_PREMULTIPLIED is byte-
    // for-byte the same premultiplied top-down BGRA layout as
    // BL_FORMAT_PRGB32) and blits that into ctx.
    //
    // One instance per control that needs to draw DirectWrite text (e.g.
    // owned by TextField) - the buffer/render target are sized to that
    // control's own bounds and recreated together whenever that size
    // changes (unlike a DC render target, a WIC bitmap render target is
    // permanently bound to the bitmap it was created with, so a size
    // change means building both fresh, not just re-binding). Instances
    // aren't interchangeable/shareable the way DirectWriteResources' own
    // factories are. Also caches the last IDWriteTextFormat it resolved
    // (keyed by font name/size/bold/italic), the same "resolve lazily,
    // re-resolve only when it actually changes" shape Font::blFont()
    // itself already uses for BLFont.
    // A color for one range of a text control's text - how syntax highlighting (or any
    // per-range coloring) reaches the renderer. start/length are in UTF-16 code units of the
    // text, like every other text position here. Only color: it never changes the layout, so
    // caret and hit-testing stay exact.
    struct TextColorRun {
        std::size_t start = 0;
        std::size_t length = 0;
        Color color;
    };

    // Font styling for one range of a text control's text - unlike TextColorRun it can change the
    // layout (bold is wider), so it's applied to the one layout used for both drawing and
    // hit-testing (TextLayoutEngine), keeping the caret and clicks on the drawn glyphs.
    // start/length are UTF-16 code units.
    struct TextFontRun {
        std::size_t start = 0;
        std::size_t length = 0;
        bool bold = false;
        bool italic = false;
        bool underline = false;
        bool strikethrough = false;
        std::string fontName;   // empty: the control's font family
        float fontSize = 0.0f;  // 0: the control's font size

        bool operator==(const TextFontRun& other) const {
            return start == other.start && length == other.length && bold == other.bold
                && italic == other.italic && underline == other.underline && strikethrough == other.strikethrough
                && fontName == other.fontName && fontSize == other.fontSize;
        }
        bool operator!=(const TextFontRun& other) const { return !(*this == other); }
    };

    class TextLayoutEngine;

    // Something drawn on or around a range of text - over the laid-out glyphs, not through
    // DirectWrite, so it never changes the layout: a squiggle under it (a spelling or syntax
    // problem), a straight underline, a box or rounded box around it, or a fill behind it. A range
    // that wraps gets one per line it covers. start/length are UTF-16 code units, like
    // TextColorRun.
    // None (last, so the others keep their values): nothing - e.g. a TextStyle without one.
    enum class TextDecorationKind { Squiggle, Underline, Box, RoundBox, Background, None };

    struct TextDecoration {
        std::size_t start = 0;
        std::size_t length = 0;
        TextDecorationKind kind = TextDecorationKind::Squiggle;
        Color color;
        float thickness = 1.0f;   // line width (Squiggle, Underline, Box, RoundBox)
        float radius = 3.0f;      // corner radius (RoundBox)
    };

    // Paints decoration onto the rects its range covers (one per line, from a layout's
    // hit-testing), in the same space as those rects.
    void drawTextDecoration(BLContext& ctx, const TextDecoration& decoration, const std::vector<Rect>& rects);

    // Something shown for the whole line that contains offset - an "error lens": a diagnostic's
    // message after the code it is about, and/or a tint behind the line. Painted over (the text) or
    // under (the tint) the laid-out text and never part of the layout, so it moves nothing (a long
    // message is clipped at the control's right edge). offset is a UTF-16 code unit offset, like
    // TextDecoration::start.
    struct LineAnnotation {
        std::size_t offset = 0;
        std::string text;      // UTF-8; only its first line is shown. Empty: no message
        Color color = Color::null();           // the message's color; null: the control's own text color
        Color lineBackground = Color::null();  // null: no tint; else the whole line (every row it wraps to) is filled with it
        Color hatch = Color::null();           // null: none; else slanted lines over it: no text belongs here
        Color badge = Color::null();           // null: the message follows the text; else it is a badge of this color at the view's right edge
    };

    // A foldable region of the text (outlining). Collapsed, [start, start + length) is hidden and
    // placeholder is shown in its place, inline: the text before and after it stays put, so a
    // block's "{ ... }" joins its first and last lines.
    struct TextFold {
        std::size_t start = 0;
        std::size_t length = 0;
        std::u16string placeholder = u"...";
        bool collapsed = false;

        std::size_t end() const { return start + length; }
        bool operator==(const TextFold& other) const {
            return start == other.start && length == other.length && placeholder == other.placeholder && collapsed == other.collapsed;
        }
        bool operator!=(const TextFold& other) const { return !(*this == other); }
    };

    // Text shown inline at offset that is not part of the document (a replace preview, a hint). It is
    // laid out with its line, so what follows moves over, but it is never text: the caret steps over it,
    // a selection doesn't cover it, a click on it lands at offset. color: its text (null: the control's
    // text color); background: filled behind it (null: nothing).
    struct TextInlay {
        std::size_t offset = 0;
        std::u16string text;
        Color color;
        Color background;

        bool operator==(const TextInlay& other) const {
            return offset == other.offset && text == other.text && color == other.color && background == other.background;
        }
        bool operator!=(const TextInlay& other) const { return !(*this == other); }
    };

    // One cursor of a multi-cursor edit: a caret and the anchor its selection runs from (equal: no
    // selection). Offsets are UTF-16 code units.
    struct TextCursor {
        std::size_t anchor = 0;
        std::size_t caret = 0;

        std::size_t start() const { return anchor < caret ? anchor : caret; }
        std::size_t end() const { return anchor < caret ? caret : anchor; }
        bool hasSelection() const { return anchor != caret; }
        bool operator==(const TextCursor& other) const { return anchor == other.anchor && caret == other.caret; }
        bool operator!=(const TextCursor& other) const { return !(*this == other); }
    };

    // Where an inlay was laid out, and the background it asked for.
    struct InlayRect {
        Rect rect;
        Color color;
        Color background;
    };

    // length characters of the text at textStart, laid out at layoutStart in a line's layout.
    // A whitespace character, or a line's ending, and where it's laid out - what a "show
    // whitespace" view marks. A line ending's rect has no width: it sits just past the line's text.
    enum class WhitespaceKind { Space, Tab, CarriageReturn, LineFeed, CarriageReturnLineFeed };
    struct WhitespaceMark {
        WhitespaceKind kind = WhitespaceKind::Space;
        Rect rect;
    };

    struct LayoutSegment {
        std::size_t textStart = 0;
        std::size_t layoutStart = 0;
        std::size_t length = 0;
    };

    class TextRenderer {
    public:
        // Declared (not = default) and defined in text.cpp, where Impl
        // is a complete type - see this file's own top-of-file comment.
        TextRenderer();
        ~TextRenderer();

        TextRenderer(const TextRenderer&) = delete;
        TextRenderer& operator=(const TextRenderer&) = delete;

        // Draws text into ctx at (0,0), sized/clipped to width x height
        // and colored with textColor - a no-op if width/height aren't
        // positive, or if the underlying D2D/DWrite/WIC resources fail
        // to (re)create. width/height normally come straight from the
        // owning control's own bounds() (e.g. View::bounds()).
        //
        // scrollOffsetY (default 0, TextField's own single-line case)
        // shifts the underlying IDWriteTextLayout's own draw origin up
        // by that many pixels before rasterizing - what TextControl
        // (controls.h/.cpp) uses for its own scrolled content, so only
        // the currently-visible slice of a much taller document ever
        // gets drawn into a render target that's still just
        // width x height pixels (never the full content height) - see
        // TextControl::paint()'s own doc comment for why that matters.
        // Safe regardless of how large scrollOffsetY is: DirectWrite
        // doesn't truncate line generation based on the layout's own
        // maxHeight (same "maxHeight is soft" behavior
        // TextLayoutEngine::lineRange()'s own doc comment documents), and
        // D2D simply never rasterizes glyphs that land outside the
        // render target's own pixel bounds after the origin shift - no
        // separate "how tall is the real content" parameter needed here.
        //
        // wordWrap (default true) matches TextLayoutEngine::update()'s
        // own parameter of the same name - see its doc comment. This
        // class builds and discards its own independent IDWriteTextLayout
        // every call (see this class's own doc comment above), so it has
        // to be told the same thing separately; the two are always
        // called with matching values for one owning control (see
        // TextField::paint()/TextControl::paint(), controls.cpp).
        // colorRuns (optional) recolor ranges of text over textColor.
        void render(BLContext& ctx, int width, int height, const std::u16string& text,
            const Font& font, const Color& textColor, float scrollOffsetY = 0.0f, bool wordWrap = true,
            const std::vector<TextColorRun>& colorRuns = {});

        // Draws layout's own current layout (its text, font runs and wrapping) rather than
        // building one - so what's drawn is exactly what layout hit-tests against. layout must be
        // up to date (TextLayoutEngine::update()).
        // Collapsed folds' placeholders are drawn in foldColor.
        void render(BLContext& ctx, int width, int height, const TextLayoutEngine& layout,
            const Color& textColor, float scrollOffsetY = 0.0f, const std::vector<TextColorRun>& colorRuns = {},
            const Color& foldColor = Color(0.5f, 0.5f, 0.5f, 1.0f));

    private:
        // (Re)builds the WIC bitmap + render target together for the
        // given size if either doesn't already exist at that size - see
        // this class's own doc comment on why the two can't be resized
        // independently the way the old DC-render-target version could.
        bool ensureRenderTarget(int width, int height);
        // The opaque counterpart drawLayouts() draws ClearType text on, over a copy of the pixels
        // already under the text.
        bool ensureOpaqueRenderTarget(int width, int height);
        // A layout drawn at y = top: segments map it to the text, placeholders (textStart: the
        // fold's start) are folds' stand-ins.
        struct LayoutPiece {
            IDWriteTextLayout* layout;
            float top;
            std::size_t layoutLength;
            std::vector<LayoutSegment> segments;
            std::vector<LayoutSegment> placeholders;
            std::vector<std::pair<LayoutSegment, Color>> inlays;   // drawn in their own color (null: textColor)
        };
        // Both render()s end here: colors each piece's ranges, draws them, and composites the result.
        void drawLayouts(BLContext& ctx, int width, int height, const std::vector<LayoutPiece>& pieces,
            const Color& textColor, float scrollOffsetY, const std::vector<TextColorRun>& colorRuns, const Color& foldColor);

        // Holds the real ID2D1RenderTarget/IWICBitmap (_com_ptr_t)
        // members, plus a cached IDWriteTextFormat (via the same
        // text.cpp-local TextFormatCache helper TextLayoutEngine also
        // uses, rather than each hand-rolling its own copy of the same
        // "resolve lazily, re-resolve only when the Font actually
        // changes" logic) - see this file's own top-of-file comment on
        // why none of this can be named directly here.
        struct Impl;
        std::unique_ptr<Impl> impl_;

        // The size impl_'s IWICBitmap/renderTarget were last (re)built
        // at - ensureRenderTarget() compares against this to decide
        // whether a resize actually happened. No pixel buffer of our own
        // to track: the IWICBitmap owns its own storage, read back via
        // IWICBitmapLock in render() rather than written into anything
        // this class allocates itself.
        int bufferWidth_ = 0;
        int bufferHeight_ = 0;
        int opaqueWidth_ = 0;
        int opaqueHeight_ = 0;
    };

    // The code point starting at offset (half a surrogate pair on its own is returned as it is).
    char32_t codePointAt(const TextStorage& storage, std::size_t offset);
    // The offsets one code point after and before offset, within the text.
    std::size_t nextCodePoint(const TextStorage& storage, std::size_t offset);
    std::size_t previousCodePoint(const TextStorage& storage, std::size_t offset);

    // Owns a persistent IDWriteTextLayout for one TextStorage's current
    // content, kept around across paint() calls - unlike TextRenderer,
    // which builds and discards a fresh IDWriteTextLayout every render()
    // (fine for painting alone, but wasteful and pointless to redo on
    // every mouse click or caret/selection repaint) - so hit-testing can
    // reuse the same already-computed layout instead. update() rebuilds
    // lazily: only when the text/font/maxWidth/maxHeight passed to it
    // actually differ from last time, the same "resolve lazily, cache
    // last" shape Font::blFont()/TextRenderer's own cached
    // IDWriteTextFormat already use.
    //
    // Every public method here is expressed in newui's own vocabulary
    // (Rect/TextRange/TextPosition, never a raw DirectWrite type) - same
    // Pimpl-driven reason TextRenderer's own public API stays D2D/DWrite-
    // free (see this file's own top-of-file comment).
    class TextLayoutEngine {
    public:
        TextLayoutEngine();
        ~TextLayoutEngine();

        TextLayoutEngine(const TextLayoutEngine&) = delete;
        TextLayoutEngine& operator=(const TextLayoutEngine&) = delete;

        // Rebuilds the underlying layout if storage's text(), font,
        // maxWidth/maxHeight, or wordWrap actually changed since the
        // last call - a no-op otherwise. Returns whether a usable layout
        // exists afterward (false if this is the first call and the
        // underlying DirectWrite calls failed) - every hit-testing
        // method below returns its own "nothing" value regardless, so
        // checking this is optional, not required before calling them.
        //
        // wordWrap defaults true (multi-line use, TextControl's own
        // case) - false gives a real single-line layout (DirectWrite's
        // DWRITE_WORD_WRAPPING_NO_WRAP) instead of wrapping onto
        // multiple visual lines when text exceeds maxWidth, TextField's
        // own case (a genuinely single-line control - wrapping would be
        // wrong there regardless of how the result then gets displayed/
        // scrolled).
        // fontRuns (optional) bold / italicize / underline / strike ranges of the text. folds
        // (optional): the collapsed ones are laid out as their placeholders. tabWidth: tab stops
        // every that many characters (a digit's width - exact in a monospaced font); 0 leaves
        // DirectWrite's default (4x the font size). inlays (optional): extra text laid out inline (TextInlay);
        // one inside text a collapsed fold hides is not shown.
        bool update(const TextStorage& storage, const Font& font, float maxWidth, float maxHeight, bool wordWrap = true,
            const std::vector<TextFontRun>& fontRuns = {}, const std::vector<TextFold>& folds = {}, std::size_t tabWidth = 4,
            const std::vector<TextInlay>& inlays = {});
        // The same, for runs that were moved along with the text's edits since the last update(): then an edit's cost
        // does not grow with their number.
        bool update(const TextStorage& storage, const EditedRuns<TextFontRun>& fontRuns, const Font& font, float maxWidth,
            float maxHeight, bool wordWrap, const std::vector<TextFold>& folds, std::size_t tabWidth, const std::vector<TextInlay>& inlays);

        // One highlight rect per contiguous visual run range covers (a
        // multi-line selection spans more than one line, hence possibly
        // more than one rect per range - see IDWriteTextLayout::
        // HitTestTextRange()) - directly usable as TextSelection::draw()'s
        // own rects parameter. Empty if no layout has been built yet.
        std::vector<Rect> hitTestRange(const TextRange& range) const;

        // Where a caret at position should be drawn - directly usable as
        // Caret::draw()'s own topLeft/height parameters. Leaves both
        // outputs at their default (Point(), 0.0f) if no layout has been
        // built yet.
        void hitTestPosition(const TextPosition& position, Point& outTopLeft, float& outHeight) const;

        // The TextPosition nearest localPoint (e.g. a mouse click, in
        // the same local space update()'s own maxWidth/maxHeight - and
        // therefore the layout itself - were built against) - for
        // turning a click into a caret placement. TextPosition() (invalid)
        // if no layout has been built yet.
        TextPosition hitTestPoint(const Point& localPoint) const;

        // The [start, start+length) character range of the visual line
        // containing position - excluding any trailing hard line-break
        // character(s), so a caller using this for "select/move to the
        // end of the line" (e.g. TextController's own Home/End handling,
        // controls.h/.cpp) lands before the newline, not after it. Not
        // the same as "the paragraph" for a *wrapped* line - each visual
        // line DirectWrite actually draws gets its own range here, same
        // granularity hitTestRange()'s own per-line rects already use.
        // TextRange() (invalid) if no layout has been built yet or
        // position is invalid.
        TextRange lineRange(const TextPosition& position) const;

        // The next and previous place a caret can stand from offset, by what the reader sees as one character
        // (a letter with its combining marks, an emoji sequence, a surrogate pair). A line break, "\r\n" included, is one
        // step; a ligature of plain letters (fi) is one per letter. DirectWrite's clusters on Windows (a flag, two of them, is one step); TextStorage's
        // nextCaretStop() / previousCaretStop() elsewhere, while no layout of storage's current text exists, and in text
        // hidden by a fold.
        std::size_t nextCluster(const TextStorage& storage, std::size_t offset) const;
        std::size_t previousCluster(const TextStorage& storage, std::size_t offset) const;

        // The full height every line of text actually needs at the
        // current maxWidth (from the last update() call), regardless of
        // maxHeight - DirectWrite doesn't truncate line generation just
        // because it exceeds the layout's own maxHeight (that only
        // affects alignment/hit-testing bounds, not how many lines get
        // laid out - see lineRange()'s own doc comment), so this can -
        // and for genuinely overflowing content, does - exceed maxHeight.
        // What TextController (controls.h/.cpp) uses to decide whether a
        // multi-line TextControl needs its vertical scrollbar. 0.0f if
        // no layout has been built yet.
        float contentHeight() const;

        // The width of the widest line (a wrapped line is at most maxWidth wide; with wordWrap off, a
        // long line is as wide as its text) - what a horizontally scrolling view sizes its content to.
        // 0.0f if no layout has been built yet.
        float contentWidth() const;

        // The text is laid out one visual line (split at "\n", "\r\n" or a lone '\r') per layout,
        // so an edit re-lays out only the lines it touched and drawing covers only visible lines.
        // A collapsed fold joins the lines it spans into one. Always at least one line once
        // update() has succeeded.
        std::size_t lineCount() const;
        // Offset of line's first character, and the length of text it spans (hidden text
        // included), excluding the line break.
        std::size_t lineStart(std::size_t line) const;
        std::size_t lineLength(std::size_t line) const;
        // Its y and height (all its wrapped rows).
        float lineTop(std::size_t line) const;
        float lineHeight(std::size_t line) const;
        // The line holding offset, and the line at y (clamped to the first / last).
        std::size_t lineAt(std::size_t offset) const;
        std::size_t lineAtY(float y) const;
        // The (0-based) line of the text it starts on - what a line-number margin shows.
        std::size_t lineNumber(std::size_t line) const;
        // Its first row's baseline, down from lineTop().
        float lineBaseline(std::size_t line) const;

        // Where collapsed folds' placeholders are, on lines within [top, bottom).
        std::vector<Rect> placeholderRects(float top, float bottom) const;
        // Where inlays are, on lines within [top, bottom).
        std::vector<InlayRect> inlayRects(float top, float bottom) const;
        // Whether localPoint is on a collapsed fold's placeholder, and that fold's start.
        bool foldAtPoint(const Point& localPoint, std::size_t& outFoldStart) const;
        // How many line layouts the last rebuilding update() created (the rest were reused).
        std::size_t layoutsBuiltLastUpdate() const;
        // How many update()s laid out the text from scratch, rather than keeping the lines they had: a first layout, a
        // different font, width, fold or inlay, or font runs that changed on most lines.
        std::size_t fullLayouts() const;
        // What a line is laid out from (for tests). id: another one each time the line is laid out again.
        struct LineContent {
            std::u16string text;                  // with placeholders
            std::vector<LayoutSegment> segments;
            std::vector<TextFontRun> fontRuns;    // in layout positions
            std::size_t layoutId = 0;
        };
        LineContent lineContent(std::size_t line) const;

        // The spaces, tabs, stray carriage returns and line endings on lines within [top, bottom)
        // - not in collapsed folds' hidden text.
        std::vector<WhitespaceMark> whitespaceMarks(float top, float bottom) const;

    private:
        // The per-line IDWriteTextLayouts (_com_ptr_t), plus a cached IDWriteTextFormat (the same
        // shared TextFormatCache helper TextRenderer uses) - see this file's own top-of-file
        // comment on why neither can be named directly here.
        struct Impl;
        std::unique_ptr<Impl> impl_;

        // TextRenderer draws this engine's layout itself (render(..., const TextLayoutEngine&)).
        friend class TextRenderer;

        PieceTree lastText_;   // the text as of the last update() - an O(1) snapshot, not a copy
        float lastMaxWidth_ = 0.0f;
        float lastMaxHeight_ = 0.0f;
        bool lastWordWrap_ = true;
        EditedRuns<TextFontRun> lastFontRuns_;
        std::vector<TextFold> lastFolds_;   // the collapsed ones, sorted
        std::vector<TextInlay> lastInlays_;   // non-empty ones, sorted by offset
        std::size_t lastTabWidth_ = 4;
    };

}
