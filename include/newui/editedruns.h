#pragma once

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <limits>
#include <iterator>
#include <memory>
#include <utility>
#include <vector>

namespace newui::text {

    // One edit of a text: removed characters at start gave way to inserted ones.
    struct TextEdit {
        std::size_t start = 0;
        std::size_t removed = 0;
        std::size_t inserted = 0;

        // Where an offset goes. In the replaced text: to the end of the new one.
        std::size_t moved(std::size_t offset) const {
            return offset < start ? offset : offset >= start + removed ? offset - removed + inserted : start + inserted;
        }
        // Where the end of a range goes: text put in right at it stays outside.
        std::size_t movedEnd(std::size_t offset) const {
            return offset <= start ? offset : offset >= start + removed ? offset - removed + inserted : start;
        }

        // Typing on, or backspacing on, is one longer edit: makes this the two of them if next is that.
        bool join(const TextEdit& next) {
            if (next.removed == 0 && removed == 0 && next.start == start + inserted) {
                inserted += next.inserted;
                return true;
            }
            if (next.inserted == 0 && inserted == 0 && next.start + next.removed == start) {
                start = next.start;
                removed += next.removed;
                return true;
            }
            return false;
        }
    };

    // Moves each item's [start, start + length) through an edit, dropping any left empty.
    template <typename Item>
    void adjustForEdit(std::vector<Item>& items, const TextEdit& edit) {
        std::size_t kept = 0;
        for (Item& item : items) {
            const std::size_t from = edit.moved(item.start);
            const std::size_t to = edit.movedEnd(item.start + item.length);
            if (to > from) {
                item.start = from;
                item.length = to - from;
                if (&items[kept] != &item) {   // a self-move may empty the item's strings (libc++ does)
                    items[kept] = std::move(item);
                }
                ++kept;
            }
        }
        items.resize(kept);
    }

    // Ranges of a text (Item: start, length) that stay on it through its edits. Made for a large text's millions of
    // them: they are in blocks, an edit changes the ones it touches and shifts the others, and a copy shares them. For one
    // thread, reading too.
    template <typename Item>
    class EditedRuns {
    public:
        bool empty() const { return blocks_ == nullptr || blocks_->empty(); }

        void set(std::vector<Item> items) {
            auto blocks = std::make_shared<std::vector<Block>>();
            appendBlocks(*blocks, std::move(items));
            blocks_ = std::move(blocks);
            all_ = nullptr;
            edits_.clear();
            version_ = nextVersion();
        }

        // Moves each through an edit: after it they shift, one it lands inside grows or shrinks, one it swallows goes.
        void edit(const TextEdit& edit) {
            ++editCount_;
            grown_ += edit.inserted - edit.removed;
            if (!edits_.empty() && edits_.back().edit.join(edit)) {
                edits_.back().last = editCount_;
            } else {
                log(edit);
            }
            if (empty()) {
                return;
            }
            std::vector<Block>& blocks = change();
            std::size_t kept = 0;
            for (Block& block : blocks) {
                if (block.last > edit.start) {
                    if (block.first >= edit.start + edit.removed) {
                        block.shift += edit.inserted - edit.removed;
                        block.first = edit.moved(block.first);
                        block.last = edit.moved(block.last);
                    } else {
                        std::vector<Item> items = itemsOf(block);
                        adjustForEdit(items, edit);
                        if (items.empty()) {
                            continue;
                        }
                        block = blockOf(std::move(items));
                    }
                }
                if (&blocks[kept] != &block) {
                    blocks[kept] = std::move(block);
                }
                ++kept;
            }
            blocks.resize(kept);
        }

        // Puts with in the place of what is in [from, to); an item reaching into it from outside is cut. For items in the
        // text's order and apart from each other.
        void replace(std::size_t from, std::size_t to, const std::vector<Item>& with) {
            if (from >= to) {
                return;
            }
            // Known to editedSince() as an edit there that leaves the text as long as it was.
            ++editCount_;
            log({ from, to - from, to - from });
            if (blocks_ == nullptr) {
                blocks_ = std::make_shared<std::vector<Block>>();
            }
            std::vector<Block>& blocks = change();
            std::size_t first = 0;
            while (first < blocks.size() && blocks[first].last <= from) {
                ++first;
            }
            std::size_t end = first;
            while (end < blocks.size() && blocks[end].first < to) {
                ++end;
            }
            if (first == end && first > 0) {
                --first;   // with goes into a block there is, not one of its own
            }
            std::vector<Item> items;
            std::vector<Item> after;
            for (std::size_t i = first; i < end; ++i) {
                for (Item& item : itemsOf(blocks[i])) {
                    const std::size_t stop = item.start + item.length;
                    if (stop > to) {
                        after.push_back(item);
                        after.back().start = item.start > to ? item.start : to;
                        after.back().length = stop - after.back().start;
                    }
                    if (item.start < from) {
                        item.length = (stop < from ? stop : from) - item.start;
                        items.push_back(std::move(item));
                    }
                }
            }
            items.insert(items.end(), with.begin(), with.end());
            items.insert(items.end(), std::make_move_iterator(after.begin()), std::make_move_iterator(after.end()));
            std::vector<Block> made;
            appendBlocks(made, std::move(items));
            const auto at = blocks.erase(blocks.begin() + static_cast<std::ptrdiff_t>(first), blocks.begin() + static_cast<std::ptrdiff_t>(end));
            blocks.insert(at, std::make_move_iterator(made.begin()), std::make_move_iterator(made.end()));
        }

        // All of them, in the order given. Costs a walk over them after an edit.
        const std::vector<Item>& all() const {
            static const std::vector<Item> kNone;
            if (empty()) {
                return kNone;
            }
            if (all_ == nullptr) {
                auto all = std::make_shared<std::vector<Item>>();
                for (const Block& block : *blocks_) {
                    std::vector<Item> items = itemsOf(block);
                    all->insert(all->end(), std::make_move_iterator(items.begin()), std::make_move_iterator(items.end()));
                }
                all_ = std::move(all);
            }
            return *all_;
        }

        // The ones that share a character with [from, to), in the order given.
        std::vector<Item> touching(std::size_t from, std::size_t to) const {
            std::vector<Item> found;
            if (empty()) {
                return found;
            }
            for (const Block& block : *blocks_) {
                if (block.first >= to || block.last <= from) {
                    continue;
                }
                for (const Item& item : *block.items) {
                    const std::size_t start = item.start + block.shift;
                    if (start < to && start + item.length > from && item.length > 0) {
                        found.push_back(item);
                        found.back().start = start;
                    }
                }
            }
            return found;
        }

        // Whether nothing was set or edited since earlier, a copy of this, was made.
        bool sameAs(const EditedRuns& earlier) const { return version_ == earlier.version_ && editCount_ == earlier.editCount_; }

        // What the edits since earlier (a copy of this) replaced: a stretch [first, second) of the text as it is now that
        // holds all of them, and how much longer they made the text (wrapping around when shorter). False if there were
        // none, others were set since, or the edits are not known any more.
        bool editedSince(const EditedRuns& earlier, std::pair<std::size_t, std::size_t>& stretch, std::size_t& growth) const {
            if (version_ != earlier.version_ || editCount_ == earlier.editCount_ || earlier.editCount_ < forgotten_) {
                return false;
            }
            stretch = { std::numeric_limits<std::size_t>::max(), 0 };
            for (const Logged& logged : edits_) {
                if (logged.last <= earlier.editCount_) {
                    continue;
                }
                const TextEdit& edit = logged.edit;
                const std::size_t end = edit.start + edit.inserted;
                const std::size_t before = stretch.second == 0 ? 0 : edit.moved(stretch.second);
                stretch.first = stretch.first < edit.start ? stretch.first : edit.start;
                stretch.second = before > end ? before : end;
            }
            growth = grown_ - earlier.grown_;
            return true;
        }

    private:
        static constexpr std::size_t kMaxEdits = 64;        // more are not known to editedSince()
        static constexpr std::size_t kBlockItems = 1024;    // up to twice as many

        struct Block {
            std::shared_ptr<const std::vector<Item>> items;   // not empty; their starts are without shift
            std::size_t shift = 0;                            // wrapping around
            std::size_t first = 0;                            // the first start and the last end, with it
            std::size_t last = 0;
        };

        struct Logged {
            TextEdit edit;
            std::size_t last = 0;   // editCount_ after it, or after the last edit joined to it
        };

        static std::size_t nextVersion() {
            static std::atomic<std::size_t> last{ 0 };
            return ++last;
        }

        static Block blockOf(std::vector<Item> items) {
            Block block;
            block.first = std::numeric_limits<std::size_t>::max();
            for (const Item& item : items) {
                block.first = item.start < block.first ? item.start : block.first;
                block.last = item.start + item.length > block.last ? item.start + item.length : block.last;
            }
            block.items = std::make_shared<const std::vector<Item>>(std::move(items));
            return block;
        }

        static void appendBlocks(std::vector<Block>& blocks, std::vector<Item> items) {
            if (items.empty()) {
                return;
            }
            if (items.size() <= kBlockItems * 2) {
                blocks.push_back(blockOf(std::move(items)));
                return;
            }
            for (std::size_t i = 0; i < items.size(); i += kBlockItems) {
                const std::size_t end = items.size() - i < kBlockItems ? items.size() : i + kBlockItems;
                blocks.push_back(blockOf(std::vector<Item>(std::make_move_iterator(items.begin() + static_cast<std::ptrdiff_t>(i)),
                    std::make_move_iterator(items.begin() + static_cast<std::ptrdiff_t>(end)))));
            }
        }

        static std::vector<Item> itemsOf(const Block& block) {
            std::vector<Item> items = *block.items;
            for (Item& item : items) {
                item.start += block.shift;
            }
            return items;
        }

        // The blocks, this one's own: a copy may share the list.
        std::vector<Block>& change() {
            all_ = nullptr;
            if (blocks_.use_count() > 1) {
                blocks_ = std::make_shared<std::vector<Block>>(*blocks_);
            }
            return *blocks_;
        }

        void log(const TextEdit& edit) {
            if (edits_.size() == kMaxEdits) {
                edits_.clear();
                forgotten_ = editCount_ - 1;
            }
            edits_.push_back({ edit, editCount_ });
        }

        std::shared_ptr<std::vector<Block>> blocks_;
        mutable std::shared_ptr<const std::vector<Item>> all_;   // made when asked for
        std::vector<Logged> edits_;
        std::size_t forgotten_ = 0;           // edits up to this one are not in edits_ any more
        std::size_t version_ = 0;
        std::size_t editCount_ = 0;
        std::size_t grown_ = 0;               // by all edits, wrapping around
    };

}
