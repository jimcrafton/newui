// Composing text in the focused text control (textcomposition.h).
#include "textcomposition.h"

#include "newui/controls.h"
#include "newui/rootview.h"
#include "newui/subview.h"
#include "newui/texthistory.h"

#include <algorithm>

namespace newui::detail {

    namespace {

        constexpr float kMarkThickness = 1.25f;  // also tells this underline apart from an application's own
        constexpr float kClauseThickness = 2.5f; // the clause being converted, as Windows' input methods draw it

        TextController* controllerOf(SubView* view) {
            if (auto* field = dynamic_cast<TextField*>(view)) {
                return &field->controller();
            }
            if (auto* control = dynamic_cast<TextControl*>(view)) {
                return &control->controller();
            }
            return nullptr;
        }

        bool contains(View& parent, const SubView* view) {
            for (SubView* child : parent.childViews()) {
                if (child == view || contains(*child, view)) {
                    return true;
                }
            }
            return false;
        }

        text::HistoryTextModel* historyOf(TextController& controller) {
            return dynamic_cast<text::HistoryTextModel*>(&controller.model());
        }

    }

    TextController* focusedTextController(RootView& root) {
        return controllerOf(root.focusedSubView());
    }

    TextController* TextComposition::controller(RootView& root) const {
        return view_ != nullptr && contains(root, view_) ? controllerOf(view_) : nullptr;
    }

    std::u16string TextComposition::text(RootView& root) const {
        TextController* current = controller(root);
        return current != nullptr ? current->model().storage().substring(text::TextRange(start_, length_)) : std::u16string();
    }

    void TextComposition::underline(TextController& text, bool on) {
        std::vector<text::TextDecoration> decorations = text.decorations();
        decorations.erase(std::remove_if(decorations.begin(), decorations.end(), [](const text::TextDecoration& d) {
            return d.kind == text::TextDecorationKind::Underline && (d.thickness == kMarkThickness || d.thickness == kClauseThickness);
        }), decorations.end());
        if (on && length_ > 0) {
            // Thin before and after the clause, thick under it.
            const std::size_t clauseStart = clauseLength_ > 0 ? std::min(clauseStart_, length_) : length_;
            const std::size_t clauseEnd = std::min(clauseStart + clauseLength_, length_);
            auto add = [&](std::size_t from, std::size_t to, float thickness) {
                if (to > from) {
                    text::TextDecoration mark;
                    mark.start = start_ + from;
                    mark.length = to - from;
                    mark.kind = text::TextDecorationKind::Underline;
                    mark.color = text.textColor();
                    mark.thickness = thickness;
                    decorations.push_back(mark);
                }
            };
            add(0, clauseStart, kMarkThickness);
            add(clauseStart, clauseEnd, kClauseThickness);
            add(clauseEnd, length_, kMarkThickness);
        }
        text.setDecorations(std::move(decorations));
    }

    void TextComposition::set(RootView& root, const std::u16string& text, std::size_t caretAt, std::size_t clauseStart,
                              std::size_t clauseLength) {
        TextController* current = controller(root);
        if (current == nullptr) {
            view_ = nullptr;
            current = focusedTextController(root);
            if (current == nullptr || text.empty()) {
                return;
            }
            view_ = root.focusedSubView();
            length_ = 0;
            // One undo step for the whole composition, whatever it goes through on the way.
            if (text::HistoryTextModel* history = historyOf(*current)) {
                history->beginGroup();
            }
            if (!current->selection().isEmpty()) {
                const text::TextRange selected = current->selection().ranges()[0];
                current->selection().clear();
                current->model().remove(selected);
                start_ = selected.start();
            } else {
                start_ = current->caret().position().isValid() ? current->caret().position().offset() : current->model().length();
            }
        }

        const std::size_t before = current->model().length();
        current->model().replace(text::TextRange(start_, length_), text);
        // By what the model took: a read-only or full one refuses.
        length_ = current->model().length() + length_ - before;
        current->caret().setPosition(text::TextPosition(start_ + std::min(caretAt, length_)));
        clauseStart_ = clauseStart;
        clauseLength_ = clauseLength;
        underline(*current, true);
        if (text.empty()) {
            end(root);
        }
    }

    void TextComposition::finish(RootView& root) {
        if (TextController* current = controller(root)) {
            current->caret().setPosition(text::TextPosition(start_ + length_));
        }
        end(root);
    }

    void TextComposition::remove(RootView& root) {
        if (TextController* current = controller(root)) {
            current->model().remove(text::TextRange(start_, length_));
            current->caret().setPosition(text::TextPosition(start_));
            length_ = 0;
        }
    }

    void TextComposition::end(RootView& root) {
        if (TextController* current = controller(root)) {
            underline(*current, false);
            if (text::HistoryTextModel* history = historyOf(*current)) {
                history->endGroup();
            }
        }
        view_ = nullptr;
        length_ = 0;
        clauseStart_ = 0;
        clauseLength_ = 0;
    }

    Rect caretScreenRect(RootView& root, std::size_t offset) {
        TextController* text = focusedTextController(root);
        if (text == nullptr) {
            return Rect();
        }
        text->ensureLayoutUpToDate();
        Point at;
        float height = 0.0f;
        text->layoutEngine().hitTestPosition(text::TextPosition(std::min(offset, text->model().length())), at, height);
        const Rect view = root.focusedSubView()->screenBounds();
        const Rect area = text->textArea();
        return Rect(view.left() + area.left() + at.x - text->scrollOffsetX(),
                    view.top() + area.top() + at.y - text->scrollOffsetY(), 1.0f, height);
    }

}
