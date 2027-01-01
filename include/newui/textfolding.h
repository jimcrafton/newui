#pragma once

#include <newui/controls.h>

#include <optional>

namespace newui {

    // A TextController with outlining: regions of the text (text::TextFold) that collapse to an
    // inline placeholder, the way Visual Studio's editor folds a block to "{ ... }".
    //
    // Folds are kept in step with edits: a fold moves with text inserted before it, and grows or
    // shrinks with an edit inside it (which also expands it); an edit across its edge, or over
    // all of it, drops it. The caret never rests inside a collapsed fold - Left/Right step over
    // one, Backspace/Delete against one expand it instead of deleting hidden text, and clicking
    // its placeholder expands it.
    // A glyph drawn in the gutter's mark column beside a text line (a debugger's breakpoint dot,
    // the current-line arrow, a light bulb). Generic: the host decides what the marks mean.
    enum class GutterMarkKind { Breakpoint, BreakpointDisabled, CurrentLine, Suggestion };

    struct GutterMark {
        std::size_t line = 0;   // 0-based text line (what the line-number column shows)
        GutterMarkKind kind = GutterMarkKind::Breakpoint;
    };

    // How lines differ from another version of the text, drawn as a bar in the gutter's change lane.
    enum class ChangeMarkKind { Added, Changed, Deleted };

    struct ChangeMark {
        std::size_t line = 0;    // 0-based text line; Deleted: lines were taken out above it (the line count: at the end)
        std::size_t count = 1;   // lines from there on; not used for Deleted
        ChangeMarkKind kind = ChangeMarkKind::Changed;
        bool operator==(const ChangeMark& other) const { return line == other.line && count == other.count && kind == other.kind; }
    };

    // How much a line, or some lines together, count for (a profiler's share of the time, say), drawn in the gutter's heat lane.
    struct HeatMark {
        std::size_t line = 0;    // 0-based text line
        std::size_t count = 1;   // more: these lines together. A bracket beside them, the label on the first
        float heat = 0.0f;       // 0 to 1: how strong the color is
        std::string label;       // "12%": a color alone says too little
        bool operator==(const HeatMark& other) const { return line == other.line && count == other.count && heat == other.heat && label == other.label; }
    };

    // What the gutter shows beside a text line in place of its number: numbers in columns of their own (say, a line's in two
    // versions of a text), then a sign.
    struct GutterLabel {
        std::vector<std::string> numbers;      // "" leaves a column empty
        std::string sign;                      // U+2713 is drawn as a shape: few fonts have it
        Color signColor = Color::null();       // null: the numbers'
        Color background = Color::null();      // null: the gutter's
        bool clickable = false;                // a click is onGutterLabelClicked's, and doesn't select the line
        bool operator==(const GutterLabel& other) const {
            return clickable == other.clickable && numbers == other.numbers && sign == other.sign && signColor == other.signColor && background == other.background;
        }
    };

    // Words to click at the right edge of the line holding `offset`, over the text ("Keep Mine", "Keep Theirs"). Generic: the host
    // decides what they do.
    struct LineLinks {
        std::size_t offset = 0;
        std::size_t id = 0;                 // the host's
        std::vector<std::string> labels;    // UTF-8
        Color color = Color::null();        // null: the theme's link color
        Color background = Color::null();   // behind them; null: the text shows through
    };

    class TextFoldingController : public TextController {
    public:
        explicit TextFoldingController(Control& owner);
        ~TextFoldingController() override;

        // The mark column: a strip left of the line numbers that shows the marks below and reports
        // clicks on it. Off by default (the gutter is then as it was).
        bool markColumnVisible() const { return markColumnVisible_; }
        void setMarkColumnVisible(bool visible);
        //@reflect ignore=true
        const std::vector<GutterMark>& gutterMarks() const { return marks_; }
        // Replaces the marks. Not moved by edits - the host re-sets them when its lines change.
        //@reflect ignore=true
        void setGutterMarks(std::vector<GutterMark> marks);
        // Fires with the 0-based text line when the mark column is clicked.
        typedef Delegate<TextFoldingController, std::size_t> MarginClickedDelegate;
        MarginClickedDelegate onMarginClicked;

        // The change lane: a strip between the fold markers and the text for the marks below, which reports clicks on
        // them. Off by default (the gutter is then as it was).
        bool changeLaneVisible() const { return changeLaneVisible_; }
        void setChangeLaneVisible(bool visible);
        //@reflect ignore=true
        const std::vector<ChangeMark>& changeMarks() const { return changes_; }
        // Replaces the marks, in line order. An edit that adds or takes out lines moves the ones below it; the host sets
        // them anew once it has compared the text again.
        //@reflect ignore=true
        void setChangeMarks(std::vector<ChangeMark> marks);
        // The mark drawn beside a text line, or null. A Deleted one is between lines: the one above it answers too.
        const ChangeMark* changeMarkAt(std::size_t textLine) const;
        // Fires with changeMarks()' index when a mark is clicked.
        Delegate<TextFoldingController, std::size_t> onChangeMarkClicked;
        // Where the lane is, in the owner's local space.
        Rect changeLane() const;

        // The heat lane: a strip left of the line numbers for the marks below, as wide as their longest label. Off by default (the gutter is
        // then as it was).
        bool heatLaneVisible() const { return heatLaneVisible_; }
        void setHeatLaneVisible(bool visible);
        //@reflect ignore=true
        const std::vector<HeatMark>& heatMarks() const { return heat_; }
        // Replaces the marks, in line order; where a line has several, the label of the one with most lines is drawn. Moved by edits as the
        // change marks are.
        //@reflect ignore=true
        void setHeatMarks(std::vector<HeatMark> marks);
        // Where the lane is, in the owner's local space.
        Rect heatLane() const;
        // The text line beside a point (in the owner's local space) in the lane; nullopt: the point is elsewhere.
        std::optional<std::size_t> heatLineAt(const Point& pt) const;
        // Its color, for a host that says the same elsewhere.
        static Color heatColor();

        // One for each text line, in place of the line numbers (and the fold markers); none: the line numbers. Not moved by
        // edits: for a text that is only read.
        //@reflect ignore=true
        const std::vector<GutterLabel>& gutterLabels() const { return labels_; }
        //@reflect ignore=true
        void setGutterLabels(std::vector<GutterLabel> labels);
        // Fires with the 0-based text line of a clickable one.
        Delegate<TextFoldingController, std::size_t> onGutterLabelClicked;

        //@reflect ignore=true
        const std::vector<LineLinks>& lineLinks() const { return links_; }
        // Replaces them, in order of their offsets. They move with edits; one whose line start is taken out goes.
        //@reflect ignore=true
        void setLineLinks(std::vector<LineLinks> links);
        // Room kept free to the right of them, for something the host draws over the text there.
        //@reflect ignore=true
        void setLineLinkMargin(float margin);
        // A link's id and which of its labels was clicked.
        Delegate<TextFoldingController, std::size_t, std::size_t> onLineLinkClicked;
        // Those on screen: which, and where in the owner's local space.
        struct LinkPlace {
            std::size_t link = 0;    // in lineLinks()
            std::size_t label = 0;
            Rect bounds;
        };
        std::vector<LinkPlace> linkPlaces() const;
        void drawLineLinks(BLContext& ctx) const;   // in the owner's local space

        // Sorted by start (outermost first where folds start together).
        //@reflect ignore=true
        const std::vector<text::TextFold>& folds() const { return folds_; }
        //@reflect ignore=true
        void setFolds(std::vector<text::TextFold> folds);
        void setFoldCollapsed(std::size_t index, bool collapsed);
        // Expands every collapsed fold hiding offset (strictly inside it). Whether any did.
        bool expandFoldsAt(std::size_t offset);

        // A box around each collapsed fold's placeholder within the visible height; ctx as for
        // drawSelection().
        void drawFoldPlaceholders(BLContext& ctx, float visibleHeight) const;

        // A margin left of the text: line numbers, and a [+]/[-] on each line a fold starts on -
        // clicking one collapses or expands it; clicking a line number selects that line.
        bool gutterVisible() const { return gutterVisible_; }
        void setGutterVisible(bool visible);
        float gutterWidth() const;
        // The client bounds less the gutter.
        Rect textArea() const override;
        // Draws the gutter, in the owner's local space.
        void drawGutter(BLContext& ctx) const;
        // The fold whose marker is on visual line (layoutEngine()'s), or kNoFold.
        static constexpr std::size_t kNoFold = static_cast<std::size_t>(-1);
        std::size_t markerFold(std::size_t line) const;

        SyncReturn handleMouseDown(const Point& pt, std::uint32_t btnMask, std::uint32_t keyMask) override;
        SyncReturn handleMouseMove(const Point& pt, std::uint32_t btnMask, std::uint32_t keyMask) override;
        SyncReturn handleMouseLeft(const Point& pt, std::uint32_t btnMask, std::uint32_t keyMask) override;
        SyncReturn handleKeyDown(std::uint32_t keyMask, int keyCharVal, int repeatCount, std::uint32_t VKeyCode) override;

    protected:
        const std::vector<text::TextFold>& layoutFolds() const override { return folds_; }
        void modelAttached(text::TextModel& model) override;

    private:
        SyncReturn handleModelAfterChar(text::TextModel& sender, size_t offset, char16_t ch, text::CharChangeKind kind);
        SyncReturn handleModelAfterRangeChanged(text::TextModel& sender, const text::TextRange& range, const std::u16string& replacement);
        // Moves folds_ through an edit replacing removed characters at start with inserted ones.
        void adjustFolds(std::size_t start, std::size_t removed, std::size_t inserted);
        // The far edge of a collapsed fold starting (forward) or ending (back) at offset, or
        // offset itself if there's none.
        std::size_t stepOver(std::size_t offset, bool forward) const;
        void foldsChanged();
        void countTextLines();
        // The lines are counted again after an edit at `offset`: the change and heat marks below it move along.
        void moveChanges(std::size_t offset);

        // x of the line numbers' right edge and the markers' column, in the owner's local space.
        struct GutterColumns {
            float markLeft = 0.0f;
            float heatLeft = 0.0f;
            float numbersRight = 0.0f;
            float markerLeft = 0.0f;
            float changeLeft = 0.0f;
            float edge = 0.0f;
        };
        GutterColumns gutterColumns() const;
        void drawLabel(BLContext& ctx, const GutterLabel& label, const BLRgba32& color, float right, float top, float bottom, float baseline) const;
        void drawMarks(BLContext& ctx, std::size_t textLine, float columnLeft, float top, float baseline, float descent) const;

        // To the attached model, which may be shared; moved on each modelAttached().
        Connection afterCharConnection_;
        Connection afterRangeConnection_;
        std::vector<text::TextFold> folds_;
        void drawChanges(BLContext& ctx, std::size_t line, float laneLeft, float top, float bottom) const;
        std::vector<GutterMark> marks_;
        std::vector<GutterLabel> labels_;
        std::vector<std::size_t> labelDigits_;   // the longest number in each column
        bool labelSigns_ = false;
        std::vector<ChangeMark> changes_;
        void moveLinks(std::size_t start, std::size_t removed, std::size_t inserted);
        void hoverLink(bool over);
        bool overLabel(const Point& pt) const;   // a clickable one
        std::vector<LineLinks> links_;
        float linkMargin_ = 0.0f;
        bool overLink_ = false;
        CursorKind cursorBeforeLink_ = CursorKind::IBeam;
        void drawHeat(BLContext& ctx, std::size_t textLine, const GutterColumns& columns, const BLRgba32& ink, float top, float bottom, float baseline) const;
        std::vector<HeatMark> heat_;
        std::size_t heatDigits_ = 0;   // the longest label
        bool heatLaneVisible_ = false;
        bool changeLaneVisible_ = false;
        bool markColumnVisible_ = false;
        bool gutterVisible_ = true;
        std::size_t textLineCount_ = 1;   // sizes the line-number column
    };

    // A TextControl with outlining - see TextFoldingController. A control for source code: starts
    // in FontManager::monospaceFont().
    // @reflect category=textinput
    class TextFoldingControl : public TextControl {
    public:
        TextFoldingControl();

        // Null only if setController() swapped in a controller without folding.
        TextFoldingController* foldingController() { return dynamic_cast<TextFoldingController*>(&controller()); }
        const TextFoldingController* foldingController() const { return dynamic_cast<const TextFoldingController*>(&controller()); }

        //@reflect ignore=true
        const std::vector<text::TextFold>& folds() const;
        //@reflect ignore=true
        void setFolds(std::vector<text::TextFold> folds);
        void setFoldCollapsed(std::size_t index, bool collapsed);

        // See TextFoldingController::setGutterVisible().
        bool gutterVisible() const;
        void setGutterVisible(bool visible);

        // See TextFoldingController::setMarkColumnVisible() / setGutterMarks().
        bool markColumnVisible() const;
        void setMarkColumnVisible(bool visible);
        //@reflect ignore=true
        const std::vector<GutterMark>& gutterMarks() const;
        //@reflect ignore=true
        void setGutterMarks(std::vector<GutterMark> marks);
        // (The click event is foldingController()->onMarginClicked.)

        // TextControl's, then the placeholders' boxes and the gutter.
        void paint(BLContext& ctx) override;

        // The heat marks on screen: kind "heat", text the label, detail its 1-based lines ("3" or "3-9").
        // The change marks on screen: kind "added", "changed" or "deleted", text its 1-based line. The line links: kind "link",
        // text the label, detail its 1-based line. The clickable gutter labels: kind "sign", text the sign, detail its 1-based line.
        void automationItems(std::vector<AutomationItem>& out) const override;
    };

}
