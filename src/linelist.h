#pragma once

// What the platforms' TextLayoutEngines share about their lines: the list that holds them, and how an edit replaces
// the ones it touched (win32/text_win32.cpp, apple/text_apple.cpp, linux/text_linux.cpp).

#include "newui/text.h"

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <utility>
#include <vector>

namespace newui::text::detail {

    // A laid-out text's lines, in blocks of a few hundred. A line's place (start, top, textLine, and the text offsets of
    // its segments and placeholders) is worked out from its block's when it is asked for, so an edit costs its own block
    // and a walk over the block list, however long the text. For one thread: reading a line may place its block.
    //
    // Line: start, length, terminator, textLine, textLines, top, height, width, segments, placeholders.
    template <typename Line>
    class LineList {
    public:
        static constexpr std::size_t kBlockLines = 512;   // a block has up to twice as many

        bool empty() const { return blocks_.empty(); }
        std::size_t size() const { return blocks_.empty() ? 0 : blocks_.back().first + blocks_.back().lines.size(); }

        const Line& operator[](std::size_t index) const {
            const Block& block = blocks_[blockOf(index)];
            place(block);
            return block.lines[index - block.first];
        }

        // The last line starting at or before offset. Not for an empty list.
        std::size_t forOffset(std::size_t offset) const {
            const Block& block = blocks_[lastBlockWhere([offset](const Block& b) { return b.start <= offset; })];
            return block.first + lastLineWhere(block, [offset](const Line& line) { return line.start <= offset; });
        }

        // The line at y (clamped to the first / last). Not for an empty list.
        std::size_t forY(float y) const {
            const Block& block = blocks_[lastBlockWhere([y](const Block& b) { return static_cast<float>(b.top) <= y; })];
            return block.first + lastLineWhere(block, [y](const Line& line) { return line.top <= y; });
        }

        float height() const {
            return blocks_.empty() ? 0.0f : static_cast<float>(blocks_.back().top + blocks_.back().height);
        }

        // The widest line's.
        float width() const {
            float widest = 0.0f;
            for (const Block& block : blocks_) {
                widest = block.width > widest ? block.width : widest;
            }
            return widest;
        }

        void clear() { blocks_.clear(); }

        void assign(std::vector<Line>&& lines) {
            blocks_.clear();
            if (!lines.empty()) {
                blocks_.emplace_back();
                blocks_[0].lines = std::move(lines);
                split(0);
            }
        }

        // Puts with (not empty) in the place of the lines [first, last) (not empty either).
        void replace(std::size_t first, std::size_t last, std::vector<Line>&& with) {
            const std::size_t at = blockOf(first);
            const std::size_t lastAt = blockOf(last - 1);
            const std::size_t from = first - blocks_[at].first;
            const std::size_t to = last - blocks_[lastAt].first;
            std::vector<Line>& lines = blocks_[at].lines;
            blocks_[at].stale = true;
            if (at == lastAt && with.size() == last - first) {
                std::move(with.begin(), with.end(), lines.begin() + static_cast<std::ptrdiff_t>(from));
                return;
            }
            // Moved by hand: growing a vector would copy lines whose move may throw.
            std::vector<Line> joined;
            joined.reserve(from + with.size() + blocks_[lastAt].lines.size() - to);
            std::move(lines.begin(), lines.begin() + static_cast<std::ptrdiff_t>(from), std::back_inserter(joined));
            std::move(with.begin(), with.end(), std::back_inserter(joined));
            std::move(blocks_[lastAt].lines.begin() + static_cast<std::ptrdiff_t>(to), blocks_[lastAt].lines.end(),
                std::back_inserter(joined));
            lines = std::move(joined);
            blocks_.erase(blocks_.begin() + static_cast<std::ptrdiff_t>(at) + 1,
                blocks_.begin() + static_cast<std::ptrdiff_t>(lastAt) + 1);
            if (blocks_[at].lines.size() < kBlockLines / 4 && blocks_.size() > 1) {
                joinWithNext(at + 1 < blocks_.size() ? at : at - 1);
            } else {
                split(at);
            }
        }

        // The line, to change its look (height, width...) but not its place in the text.
        Line& change(std::size_t index) {
            Block& block = blocks_[blockOf(index)];
            place(block);
            block.stale = true;
            return block.lines[index - block.first];
        }

        // After assign(), replace() and change(), before anything else is asked: the blocks' places.
        void update() {
            Block next;
            for (Block& block : blocks_) {
                if (block.stale) {
                    measure(block);
                }
                if (block.start != next.start || block.top != next.top || block.textLine != next.textLine) {
                    block.placed = false;
                }
                block.first = next.first;
                block.start = next.start;
                block.top = next.top;
                block.textLine = next.textLine;
                next.first += block.lines.size();
                next.start += block.length;
                next.top += block.height;
                next.textLine += block.textLines;
            }
            lastUsed_ = 0;
        }

    private:
        struct Block {
            mutable std::vector<Line> lines;
            mutable bool placed = false;   // lines know their places
            bool stale = true;             // the sums below are out of date
            // Its first line's:
            std::size_t first = 0;         // index
            std::size_t start = 0;
            std::size_t textLine = 0;
            double top = 0.0;              // a sum of floats: exact, whichever way the blocks are cut
            // Its lines' sums, and widest:
            std::size_t length = 0;
            std::size_t textLines = 0;
            double height = 0.0;
            float width = 0.0f;
        };

        static void measure(Block& block) {
            block.length = 0;
            block.textLines = 0;
            block.height = 0.0;
            block.width = 0.0f;
            for (const Line& line : block.lines) {
                block.length += line.length + line.terminator;
                block.textLines += line.textLines;
                block.height += line.height;
                block.width = line.width > block.width ? line.width : block.width;
            }
            block.stale = false;
            block.placed = false;
        }

        static void place(const Block& block) {
            if (block.placed) {
                return;
            }
            std::size_t start = block.start;
            std::size_t textLine = block.textLine;
            double top = block.top;
            for (Line& line : block.lines) {
                const std::size_t moved = start - line.start;   // wraps when it moved up: so do the sums below
                if (moved != 0) {
                    line.start = start;
                    for (LayoutSegment& segment : line.segments) {
                        segment.textStart += moved;
                    }
                    for (auto& placeholder : line.placeholders) {
                        placeholder.foldStart += moved;
                        placeholder.foldEnd += moved;
                    }
                }
                line.top = static_cast<float>(top);
                line.textLine = textLine;
                start += line.length + line.terminator;
                top += line.height;
                textLine += line.textLines;
            }
            block.placed = true;
        }

        std::size_t blockOf(std::size_t index) const {
            const auto has = [&](std::size_t b) {
                return b < blocks_.size() && index >= blocks_[b].first && index - blocks_[b].first < blocks_[b].lines.size();
            };
            if (!has(lastUsed_)) {
                lastUsed_ = has(lastUsed_ + 1) ? lastUsed_ + 1
                    : lastBlockWhere([index](const Block& block) { return block.first <= index; });
            }
            return lastUsed_;
        }

        // The last block / line that is(...), which holds for the ones up to it; the first if none.
        template <typename Is>
        std::size_t lastBlockWhere(Is is) const {
            const auto end = std::partition_point(blocks_.begin(), blocks_.end(), is);
            return end == blocks_.begin() ? 0 : static_cast<std::size_t>(end - blocks_.begin()) - 1;
        }
        template <typename Is>
        static std::size_t lastLineWhere(const Block& block, Is is) {
            place(block);
            const auto end = std::partition_point(block.lines.begin(), block.lines.end(), is);
            return end == block.lines.begin() ? 0 : static_cast<std::size_t>(end - block.lines.begin()) - 1;
        }

        void joinWithNext(std::size_t at) {
            std::vector<Line> joined;
            joined.reserve(blocks_[at].lines.size() + blocks_[at + 1].lines.size());
            std::move(blocks_[at].lines.begin(), blocks_[at].lines.end(), std::back_inserter(joined));
            std::move(blocks_[at + 1].lines.begin(), blocks_[at + 1].lines.end(), std::back_inserter(joined));
            blocks_[at].lines = std::move(joined);
            blocks_[at].stale = true;
            blocks_.erase(blocks_.begin() + static_cast<std::ptrdiff_t>(at) + 1);
            split(at);
        }

        // Cuts a block that got too long into ones of kBlockLines.
        void split(std::size_t at) {
            if (blocks_[at].lines.size() <= kBlockLines * 2) {
                return;
            }
            std::vector<Line> all = std::move(blocks_[at].lines);
            std::vector<Block> pieces;
            pieces.reserve(all.size() / kBlockLines + 1);
            for (std::size_t from = 0; from < all.size(); from += kBlockLines) {
                const std::size_t count = all.size() - from < kBlockLines ? all.size() - from : kBlockLines;
                pieces.emplace_back();
                pieces.back().lines.reserve(count);
                std::move(all.begin() + static_cast<std::ptrdiff_t>(from), all.begin() + static_cast<std::ptrdiff_t>(from + count),
                    std::back_inserter(pieces.back().lines));
            }
            blocks_[at] = std::move(pieces[0]);
            blocks_.insert(blocks_.begin() + static_cast<std::ptrdiff_t>(at) + 1,
                std::make_move_iterator(pieces.begin() + 1), std::make_move_iterator(pieces.end()));
        }

        std::vector<Block> blocks_;   // none is empty
        mutable std::size_t lastUsed_ = 0;
    };

    // What an edit did: [start, oldEnd) of the text became [start, newEnd).
    struct EditSpan {
        std::size_t start = 0;
        std::size_t oldEnd = 0;
        std::size_t newEnd = 0;
    };

    // The collapsed folds and the inlays shown, by where they start.
    struct StandIns {
        const std::vector<TextFold>& folds;
        const std::vector<TextInlay>& inlays;
    };

    // Whether before's folds and inlays from beforeStart up to beforeEnd are after's from afterStart up to afterEnd.
    inline bool sameStandIns(const StandIns& before, std::size_t beforeStart, std::size_t beforeEnd,
            const StandIns& after, std::size_t afterStart, std::size_t afterEnd) {
        const auto same = [&](const auto& a, const auto& b, auto placeOf, auto sameLook) {
            const auto at = [&](const auto& list, std::size_t offset) {
                return std::partition_point(list.begin(), list.end(), [&](const auto& item) { return placeOf(item) < offset; });
            };
            return std::equal(at(a, beforeStart), at(a, beforeEnd), at(b, afterStart), at(b, afterEnd),
                [&](const auto& x, const auto& y) { return placeOf(x) - beforeStart == placeOf(y) - afterStart && sameLook(x, y); });
        };
        return same(before.folds, after.folds, [](const TextFold& fold) { return fold.start; },
                [](TextFold x, const TextFold& y) { x.start = y.start; return x == y; })
            && same(before.inlays, after.inlays, [](const TextInlay& inlay) { return inlay.offset; },
                [](TextInlay x, const TextInlay& y) { x.offset = y.offset; return x == y; });
    }

    // Lines laid out for before, made after's: only the ones the edit between the two touched are built again (their
    // font runs too; the other lines keep theirs). False, with lines left alone, when the folds or inlays around the
    // edit are not the same. build(from, stopAt, out) lays out lines from text offset from until one would start at stopAt
    // or past it, or the text ends; it returns where it stopped (npos: the end).
    template <typename Line, typename Build>
    bool replaceEditedLines(LineList<Line>& lines, const PieceTree& before, const StandIns& standInsBefore,
            const PieceTree& after, const StandIns& standInsAfter, Build build, EditSpan& edit) {
        const std::size_t oldSize = before.length();
        const std::size_t newSize = after.length();
        const std::size_t shorter = oldSize < newSize ? oldSize : newSize;
        const std::size_t prefix = after.commonPrefixLength(before);
        const std::size_t suffix = after.commonSuffixLength(before, shorter - prefix);
        // An edit right after a '\r' can turn it into half of a "\r\n": the line it ends is touched too.
        const std::size_t first = lines.forOffset(prefix > 0 && after.at(prefix - 1) == u'\r' ? prefix - 1 : prefix);
        // The first line after the edit whose preceding break is unchanged too.
        const std::size_t keep = lines.forOffset(oldSize - suffix) + 1;
        const bool toEnd = keep >= lines.size();
        const std::size_t from = lines[first].start;
        const std::size_t oldStop = toEnd ? oldSize : lines[keep].start;
        const std::size_t newStop = oldStop - oldSize + newSize;
        if (!sameStandIns(standInsBefore, 0, from, standInsAfter, 0, from)
                || (!toEnd && !sameStandIns(standInsBefore, oldStop, oldSize + 1, standInsAfter, newStop, newSize + 1))) {
            return false;
        }
        std::vector<Line> rebuilt;
        const std::size_t reached = build(from, toEnd ? static_cast<std::size_t>(-1) : newStop, rebuilt);
        if (!toEnd && reached != newStop) {
            return false;   // a fold hides the break before the next line
        }
        lines.replace(first, keep, std::move(rebuilt));
        lines.update();
        edit = { prefix, oldSize - suffix, newSize - suffix };
        return true;
    }

}
