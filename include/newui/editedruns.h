#pragma once

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <limits>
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
    // them: an edit is only written down, touching() moves just the ones it gives back, and a copy shares them. For one
    // thread, reading too.
    template <typename Item>
    class EditedRuns {
    public:
        bool empty() const { return items_ == nullptr || items_->empty(); }

        void set(std::vector<Item> items) {
            items_ = std::make_shared<std::vector<Item>>(std::move(items));
            index();
            edits_.clear();
            version_ = nextVersion();
        }

        // Moves each through an edit: after it they shift, one it lands inside grows or shrinks, one it swallows goes.
        void edit(const TextEdit& edit) {
            ++editCount_;
            grown_ += edit.inserted - edit.removed;
            if (!edits_.empty() && edits_.back().edit.join(edit)) {
                edits_.back().last = editCount_;
                return;
            }
            edits_.push_back({ edit, editCount_ });
            if (edits_.size() > kMaxEdits) {
                catchUp();
            }
        }

        // All of them, in the order given. Costs a walk over them after an edit.
        const std::vector<Item>& all() const {
            static const std::vector<Item> kNone;
            catchUp();
            return items_ != nullptr ? *items_ : kNone;
        }

        // The ones that share a character with [from, to), in the order given.
        std::vector<Item> touching(std::size_t from, std::size_t to) const {
            std::vector<Item> found;
            if (items_ == nullptr) {
                return found;
            }
            // Where [from, to) was before the edits: a stretch that holds it, as its ends may be in text put in since.
            std::size_t low = from;
            std::size_t high = to;
            for (std::size_t i = edits_.size(); i-- > 0;) {
                const TextEdit& edit = edits_[i].edit;
                const std::size_t end = edit.start + edit.inserted;
                low = low < edit.start ? low : low >= end ? low - edit.inserted + edit.removed : edit.start;
                if (to != std::numeric_limits<std::size_t>::max()) {
                    high = high < edit.start ? high : high >= end ? high - edit.inserted + edit.removed : edit.start + edit.removed;
                }
            }
            for (std::size_t block = 0; block < blocks_->size(); ++block) {
                if ((*blocks_)[block].first > high || (*blocks_)[block].second < low) {
                    continue;
                }
                const std::size_t end = (block + 1) * kBlockItems < items_->size() ? (block + 1) * kBlockItems : items_->size();
                for (std::size_t i = block * kBlockItems; i < end; ++i) {
                    const Item& item = (*items_)[i];
                    if (item.start > high || item.start + item.length < low) {
                        continue;
                    }
                    std::size_t start = item.start;
                    std::size_t stop = item.start + item.length;
                    for (const Logged& logged : edits_) {
                        start = logged.edit.moved(start);
                        stop = logged.edit.movedEnd(stop);
                        if (stop <= start) {
                            break;   // swallowed
                        }
                    }
                    if (stop > start && start < to && stop > from) {
                        found.push_back(item);
                        found.back().start = start;
                        found.back().length = stop - start;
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
            growth = 0;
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
        static constexpr std::size_t kMaxEdits = 64;        // past this the items catch up
        static constexpr std::size_t kBlockItems = 1024;

        struct Logged {
            TextEdit edit;
            std::size_t last = 0;   // editCount_ after it, or after the last edit joined to it
        };

        static std::size_t nextVersion() {
            static std::atomic<std::size_t> last{ 0 };
            return ++last;
        }

        void catchUp() const {
            if (edits_.empty()) {
                return;
            }
            if (items_ != nullptr && !items_->empty()) {
                if (items_.use_count() > 1) {
                    items_ = std::make_shared<std::vector<Item>>(*items_);   // a copy still needs the old ones
                }
                for (const Logged& logged : edits_) {
                    adjustForEdit(*items_, logged.edit);
                }
                index();
            }
            forgotten_ = editCount_;
            edits_.clear();
        }

        void index() const {
            auto blocks = std::make_shared<std::vector<std::pair<std::size_t, std::size_t>>>();
            blocks->reserve(items_->size() / kBlockItems + 1);
            for (std::size_t i = 0; i < items_->size(); ++i) {
                const std::size_t start = (*items_)[i].start;
                const std::size_t end = start + (*items_)[i].length;
                if (i % kBlockItems == 0) {
                    blocks->emplace_back(start, end);
                } else {
                    blocks->back().first = start < blocks->back().first ? start : blocks->back().first;
                    blocks->back().second = end > blocks->back().second ? end : blocks->back().second;
                }
            }
            blocks_ = std::move(blocks);
        }

        mutable std::shared_ptr<std::vector<Item>> items_;   // as they were before edits_
        mutable std::shared_ptr<const std::vector<std::pair<std::size_t, std::size_t>>> blocks_;   // each kBlockItems items' first start and last end
        mutable std::vector<Logged> edits_;
        mutable std::size_t forgotten_ = 0;   // edits up to this one are not in edits_ any more
        std::size_t version_ = 0;
        std::size_t editCount_ = 0;
        std::size_t grown_ = 0;               // by all edits, wrapping around
    };

}
