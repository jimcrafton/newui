#pragma once

#include "newui/editedruns.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <iterator>
#include <limits>
#include <utility>
#include <vector>

namespace newui::text {

    // One word of a text and a number for what it is (its look, say).
    struct TextToken {
        std::size_t start = 0;
        std::size_t length = 0;
        std::uint16_t kind = 0;
    };

    // A large text's tokens - millions of them, 8 bytes each - in the order of the text and apart from each other. They
    // stay on it through its edits, and a stretch of them can be replaced; both cost the blocks they touch and a walk over
    // the block list. For one thread at a time.
    //@reflect ignore=true
    class TokenRuns {
    public:
        static constexpr std::size_t kBlockTokens = 1024;   // a block has up to twice as many

        bool empty() const { return blocks_.empty(); }
        // As stored: one longer than kLongest counts more than once.
        std::size_t size() const {
            std::size_t total = 0;
            for (const Block& block : blocks_) {
                total += block.tokens.size();
            }
            return total;
        }
        void clear() { blocks_.clear(); }

        // After all others. One of no length is left out.
        void append(const TextToken& token) { append(token, kBlockTokens); }

        // The same for others' tokens.
        void append(TokenRuns with) {
            blocks_.insert(blocks_.end(), std::make_move_iterator(with.blocks_.begin()), std::make_move_iterator(with.blocks_.end()));
        }

    private:
        void append(const TextToken& token, std::size_t blockTokens) {
            std::size_t start = token.start;
            std::size_t length = token.length;
            while (length > 0) {
                if (blocks_.empty() || blocks_.back().tokens.size() >= blockTokens || start - blocks_.back().start > kFarthest) {
                    blocks_.push_back({ start, {} });
                }
                const std::size_t piece = length < kLongest ? length : kLongest;
                blocks_.back().tokens.push_back({ static_cast<std::uint32_t>(start - blocks_.back().start),
                    static_cast<std::uint16_t>(piece), token.kind });
                start += piece;
                length -= piece;
            }
        }

    public:
        // Moves each through an edit, as EditedRuns::edit() does; with `dropTouched`, one it changes or ends at goes
        // instead: for what is known of a whole word, which another letter makes another word.
        void edit(const TextEdit& edit, bool dropTouched = false) {
            if (blocks_.empty()) {
                return;
            }
            // The blocks with a token that starts before the edit's end and one that ends after its start, or the next.
            std::size_t first = blockOf(edit.start);
            if (dropTouched && first > 0 && blocks_[first].start >= edit.start) {
                --first;   // its last one may end there
            }
            std::size_t last = first;
            while (last + 1 < blocks_.size() && (blocks_[last + 1].start < edit.start + edit.removed ||
                   (dropTouched && blocks_[last + 1].start == edit.start + edit.removed))) {
                ++last;
            }
            std::vector<TextToken> touched = tokensOf(first, last + 1);
            if (dropTouched) {
                std::size_t kept = 0;
                for (const TextToken& token : touched) {
                    if (token.start + token.length < edit.start || token.start > edit.start + edit.removed) {
                        touched[kept++] = token;
                    }
                }
                touched.resize(kept);
            }
            adjustForEdit(touched, edit);
            for (std::size_t i = last + 1; i < blocks_.size(); ++i) {
                blocks_[i].start = edit.moved(blocks_[i].start);
            }
            splice(first, last + 1, blocksOf(touched));
        }

        // Puts with in the place of what is in [from, to). A token reaching into it from outside is cut.
        void replace(std::size_t from, std::size_t to, TokenRuns with) {
            if (from >= to) {
                return;
            }
            const std::size_t first = blocks_.empty() ? 0 : blockOf(from);
            std::size_t end = first;
            while (end < blocks_.size() && blocks_[end].start < to) {
                ++end;
            }
            std::vector<TextToken> before;
            std::vector<TextToken> after;
            for (std::size_t i = first; i < end; ++i) {
                for (const Stored& token : blocks_[i].tokens) {
                    const std::size_t start = blocks_[i].start + token.start;
                    const std::size_t stop = start + token.length;
                    if (start < from) {
                        before.push_back({ start, (stop < from ? stop : from) - start, token.kind });
                    }
                    if (stop > to) {
                        const std::size_t rest = start > to ? start : to;
                        after.push_back({ rest, stop - rest, token.kind });
                    }
                }
            }
            std::vector<Block> rest;
            // A few go in with their neighbors; more bring their own blocks.
            std::vector<Block> middle;
            if (with.size() < kBlockTokens) {
                const std::vector<TextToken> few = with.tokensOf(0, with.blocks_.size());
                before.insert(before.end(), few.begin(), few.end());
                before.insert(before.end(), after.begin(), after.end());
            } else {
                middle = std::move(with.blocks_);
                rest = blocksOf(after);
            }
            std::vector<Block> joined = blocksOf(before);
            for (std::vector<Block>& more : { std::ref(middle), std::ref(rest) }) {
                joined.insert(joined.end(), std::make_move_iterator(more.begin()), std::make_move_iterator(more.end()));
            }
            splice(first, end, std::move(joined));
        }

        // Calls visit(token) for each that shares a character with [from, to), whole, in order.
        template <typename Visit>
        void visit(std::size_t from, std::size_t to, Visit visit) const {
            if (blocks_.empty()) {
                return;
            }
            for (std::size_t i = blockOf(from); i < blocks_.size() && blocks_[i].start < to; ++i) {
                const std::vector<Stored>& tokens = blocks_[i].tokens;
                const std::size_t base = blocks_[i].start;
                // The first that ends after from.
                std::size_t low = 0;
                std::size_t high = tokens.size();
                while (low < high) {
                    const std::size_t middle = low + (high - low) / 2;
                    if (base + tokens[middle].start + tokens[middle].length <= from) {
                        low = middle + 1;
                    } else {
                        high = middle;
                    }
                }
                for (; low < tokens.size() && base + tokens[low].start < to; ++low) {
                    visit(TextToken{ base + tokens[low].start, tokens[low].length, tokens[low].kind });
                }
            }
        }
        std::vector<TextToken> touching(std::size_t from, std::size_t to) const {
            std::vector<TextToken> found;
            visit(from, to, [&found](const TextToken& token) { found.push_back(token); });
            return found;
        }
        std::vector<TextToken> all() const { return touching(0, std::numeric_limits<std::size_t>::max()); }

    private:
        static constexpr std::size_t kLongest = std::numeric_limits<std::uint16_t>::max();
        static constexpr std::size_t kFarthest = std::numeric_limits<std::uint32_t>::max() / 2;

        struct Stored {
            std::uint32_t start = 0;    // from its block's
            std::uint16_t length = 0;
            std::uint16_t kind = 0;
        };
        struct Block {
            std::size_t start = 0;      // no token of an earlier block reaches it, none of its own is before it
            std::vector<Stored> tokens;   // not empty
        };

        // The last block starting at or before offset, or the first.
        std::size_t blockOf(std::size_t offset) const {
            std::size_t low = 0;
            std::size_t high = blocks_.size();
            while (low < high) {
                const std::size_t middle = low + (high - low) / 2;
                if (blocks_[middle].start <= offset) {
                    low = middle + 1;
                } else {
                    high = middle;
                }
            }
            return low == 0 ? 0 : low - 1;
        }

        std::vector<TextToken> tokensOf(std::size_t first, std::size_t end) const {
            std::vector<TextToken> all;
            for (std::size_t i = first; i < end; ++i) {
                for (const Stored& token : blocks_[i].tokens) {
                    all.push_back({ blocks_[i].start + token.start, token.length, token.kind });
                }
            }
            return all;
        }

        // One block if they fit: one that got a token too many is not cut each time.
        static std::vector<Block> blocksOf(const std::vector<TextToken>& tokens) {
            TokenRuns made;
            for (const TextToken& token : tokens) {
                made.append(token, tokens.size() <= kBlockTokens * 2 ? kBlockTokens * 2 : kBlockTokens);
            }
            return std::move(made.blocks_);
        }

        // with in the place of the blocks [first, end).
        void splice(std::size_t first, std::size_t end, std::vector<Block> with) {
            const std::size_t same = with.size() < end - first ? with.size() : end - first;
            for (std::size_t i = 0; i < same; ++i) {
                blocks_[first + i] = std::move(with[i]);
            }
            const auto at = blocks_.begin() + static_cast<std::ptrdiff_t>(first + same);
            if (same < end - first) {
                blocks_.erase(at, blocks_.begin() + static_cast<std::ptrdiff_t>(end));
            } else {
                blocks_.insert(at, std::make_move_iterator(with.begin() + static_cast<std::ptrdiff_t>(same)),
                    std::make_move_iterator(with.end()));
            }
        }

        std::vector<Block> blocks_;
    };

}
