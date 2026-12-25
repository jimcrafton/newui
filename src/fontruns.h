#pragma once

// What the platforms' TextLayoutEngines share about font runs: which of them a line shows, and which lines a changed
// list of them touches (win32/text_win32.cpp, apple/text_apple.cpp, linux/text_linux.cpp).

#include "newui/text.h"

#include <algorithm>
#include <cstddef>
#include <vector>

namespace newui::text::detail {

    using FontRunList = std::vector<const TextFontRun*>;

    // [start, end)
    struct IndexSpan {
        std::size_t start = 0;
        std::size_t end = 0;
    };

    // runs by start, without the empty ones. Runs that start together keep their order.
    inline FontRunList sortedFontRuns(const std::vector<TextFontRun>& runs) {
        FontRunList sorted;
        sorted.reserve(runs.size());
        for (const TextFontRun& run : runs) {
            if (run.length > 0) {
                sorted.push_back(&run);
            }
        }
        const auto byStart = [](const TextFontRun* a, const TextFontRun* b) { return a->start < b->start; };
        if (!std::is_sorted(sorted.begin(), sorted.end(), byStart)) {
            std::stable_sort(sorted.begin(), sorted.end(), byStart);
        }
        return sorted;
    }

    // Lines' font runs, asked for from the top of the text down: one pass over the runs for all of them. runs must
    // outlive it.
    class FontRunSweep {
    public:
        explicit FontRunSweep(const FontRunList& runs) : runs_(runs) {}

        // The runs on a line's segments, in layout positions. Placeholders get none.
        void lineRuns(const std::vector<LayoutSegment>& segments, std::vector<TextFontRun>& out) {
            out.clear();
            for (const LayoutSegment& segment : segments) {
                const std::size_t segmentEnd = segment.textStart + segment.length;
                active_.erase(std::remove_if(active_.begin(), active_.end(), [&](const TextFontRun* run) {
                    return run->start + run->length <= segment.textStart;
                }), active_.end());
                for (; next_ < runs_.size() && runs_[next_]->start < segmentEnd; ++next_) {
                    if (runs_[next_]->start + runs_[next_]->length > segment.textStart) {
                        active_.push_back(runs_[next_]);
                    }
                }
                for (const TextFontRun* run : active_) {
                    const std::size_t runEnd = run->start + run->length;
                    const std::size_t from = run->start > segment.textStart ? run->start : segment.textStart;
                    const std::size_t to = runEnd < segmentEnd ? runEnd : segmentEnd;
                    if (to > from) {
                        TextFontRun local = *run;
                        local.start = segment.layoutStart + (from - segment.textStart);
                        local.length = to - from;
                        out.push_back(std::move(local));
                    }
                }
            }
        }

    private:
        const FontRunList& runs_;
        std::size_t next_ = 0;
        FontRunList active_;   // began already, and reach into the segment being looked at
    };

    // Where the text's font runs differ between before and after, in after's offsets: sorted, apart from each other.
    // Between the two, an edit replaced [editStart, oldEditEnd) by [editStart, newEditEnd): before's runs are moved
    // past it first. Exact outside the edit only.
    inline std::vector<IndexSpan> changedFontRuns(const FontRunList& before, const FontRunList& after,
            std::size_t editStart, std::size_t oldEditEnd, std::size_t newEditEnd) {
        const auto inEdit = [&](std::size_t offset) { return offset < newEditEnd ? offset : newEditEnd; };
        const auto movedStart = [&](const TextFontRun& run) {
            return run.start >= oldEditEnd ? run.start - oldEditEnd + newEditEnd : inEdit(run.start);
        };
        const auto movedEnd = [&](const TextFontRun& run) {
            const std::size_t end = run.start + run.length;
            return end <= editStart ? end : end >= oldEditEnd ? end - oldEditEnd + newEditEnd : inEdit(end);
        };
        const auto sameStyle = [](const TextFontRun& a, const TextFontRun& b) {
            return a.bold == b.bold && a.italic == b.italic && a.underline == b.underline
                && a.strikethrough == b.strikethrough && a.fontSize == b.fontSize && a.fontName == b.fontName;
        };
        std::size_t b = 0;
        std::size_t a = 0;
        const auto skipDeleted = [&]() {
            while (b < before.size() && movedEnd(*before[b]) <= movedStart(*before[b])) {
                ++b;
            }
        };

        std::vector<IndexSpan> changed;
        skipDeleted();
        while (b < before.size() || a < after.size()) {
            // The runs starting at the next start, compared in order: where runs overlap, their order matters.
            std::size_t start = b < before.size() ? movedStart(*before[b]) : after[a]->start;
            if (a < after.size() && after[a]->start < start) {
                start = after[a]->start;
            }
            std::size_t end = start;
            bool same = true;
            while (true) {
                const bool inBefore = b < before.size() && movedStart(*before[b]) == start;
                const bool inAfter = a < after.size() && after[a]->start == start;
                if (!inBefore && !inAfter) {
                    break;
                }
                const std::size_t beforeEnd = inBefore ? movedEnd(*before[b]) : 0;
                const std::size_t afterEnd = inAfter ? start + after[a]->length : 0;
                same = same && beforeEnd == afterEnd && sameStyle(*before[b], *after[a]);
                end = beforeEnd > end ? beforeEnd : end;
                end = afterEnd > end ? afterEnd : end;
                if (inBefore) {
                    ++b;
                    skipDeleted();
                }
                if (inAfter) {
                    ++a;
                }
            }
            if (same) {
                continue;
            }
            if (!changed.empty() && start <= changed.back().end) {
                changed.back().end = end > changed.back().end ? end : changed.back().end;
            } else {
                changed.push_back({ start, end });
            }
        }
        return changed;
    }

    // Gives the lines changed touches their font runs again, and calls relayout(line) on each whose runs are different
    // now. If that is more than half the lines, returns false and leaves them alone: laying out the whole text is no
    // slower. Line: start, segments and fontRuns, sorted by start.
    template <typename Line, typename Relayout>
    bool refreshFontRuns(std::vector<Line>& lines, const FontRunList& runs, const std::vector<IndexSpan>& changed,
            Relayout relayout) {
        const auto lineAt = [&](std::size_t offset) {
            const auto after = std::upper_bound(lines.begin(), lines.end(), offset,
                [](std::size_t value, const Line& line) { return value < line.start; });
            return after == lines.begin() ? 0 : static_cast<std::size_t>(after - lines.begin()) - 1;
        };
        std::vector<IndexSpan> touched;
        std::size_t next = 0;
        std::size_t count = 0;
        for (const IndexSpan& span : changed) {
            const std::size_t first = lineAt(span.start);
            const std::size_t from = first > next ? first : next;
            const std::size_t to = lineAt(span.end - 1) + 1;
            if (to > from) {
                touched.push_back({ from, to });
                count += to - from;
                next = to;
            }
        }
        if (count > lines.size() / 2) {
            return false;
        }
        FontRunSweep sweep(runs);
        std::vector<TextFontRun> lineRuns;
        for (const IndexSpan& span : touched) {
            for (std::size_t i = span.start; i < span.end; ++i) {
                sweep.lineRuns(lines[i].segments, lineRuns);
                if (lineRuns != lines[i].fontRuns) {
                    lines[i].fontRuns.swap(lineRuns);
                    relayout(lines[i]);
                }
            }
        }
        return true;
    }

}
