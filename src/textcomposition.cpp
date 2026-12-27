// Composing text in the focused text (textcomposition.h).
#include "textcomposition.h"

#include "newui/controls.h"
#include "newui/rootview.h"
#include "newui/subview.h"

#include <algorithm>

namespace newui::detail {

    namespace {

        constexpr float kMarkThickness = 1.25f;  // also tells this underline apart from an application's own
        constexpr float kClauseThickness = 2.5f; // the clause being converted, as Windows' input methods draw it

        // A TextField's or TextControl's text.
        class ControllerText : public TextInputClient {
        public:
            ControllerText(SubView& view, TextController& controller) : view_(view), controller_(controller) {}

            std::size_t inputLength() const override { return controller_.model().length(); }

            std::u16string inputText(const text::TextRange& range) const override { return controller_.model().storage().substring(range); }

            text::TextRange inputSelection() const override {
                return controller_.selection().isEmpty() ? text::TextRange(caret(), 0) : controller_.selection().ranges()[0];
            }

            bool caretAtSelectionStart() const override {
                return !controller_.selection().isEmpty() && caret() == controller_.selection().ranges()[0].start();
            }

            void selectInput(const text::TextRange& range) override {
                if (range.length() > 0) {
                    controller_.selection().setRange(range);
                    return;
                }
                controller_.selection().clear();
                controller_.caret().setPosition(text::TextPosition(range.start()));
            }

            void replaceInput(const text::TextRange& range, const std::u16string& text) override {
                if (text.empty()) {
                    controller_.model().remove(range);
                } else {
                    controller_.model().replace(range, text);
                }
            }

            void beginComposition() override { controller_.model().beginGroup(); }
            void endComposition() override { controller_.model().endGroup(); }

            void markComposition(const text::TextRange& composed, const text::TextRange& clause) override {
                std::vector<text::TextDecoration> decorations = controller_.decorations();
                decorations.erase(std::remove_if(decorations.begin(), decorations.end(), [](const text::TextDecoration& d) {
                    return d.kind == text::TextDecorationKind::Underline && (d.thickness == kMarkThickness || d.thickness == kClauseThickness);
                }), decorations.end());
                const auto add = [&](std::size_t from, std::size_t to, float thickness) {
                    if (to > from) {
                        text::TextDecoration mark;
                        mark.start = from;
                        mark.length = to - from;
                        mark.kind = text::TextDecorationKind::Underline;
                        mark.color = controller_.textColor();
                        mark.thickness = thickness;
                        decorations.push_back(mark);
                    }
                };
                // Thin before and after the clause, thick under it.
                add(composed.start(), clause.start(), kMarkThickness);
                add(clause.start(), clause.end(), kClauseThickness);
                add(clause.end(), composed.end(), kMarkThickness);
                controller_.setDecorations(std::move(decorations));
            }

            Rect caretScreenBounds(std::size_t offset) const override {
                controller_.ensureLayoutUpToDate();
                Point at;
                float height = 0.0f;
                controller_.layoutEngine().hitTestPosition(text::TextPosition(std::min(offset, inputLength())), at, height);
                const Rect view = view_.screenBounds();
                const Rect area = controller_.textArea();
                return Rect(view.left() + area.left() + at.x - controller_.scrollOffsetX(),
                            view.top() + area.top() + at.y - controller_.scrollOffsetY(), 1.0f, height);
            }

            bool isInputReadOnly() const override { return controller_.inputTraits().isReadOnly(); }
            bool isInputSecure() const override { return controller_.inputTraits().isSecureTextEntry(); }
            bool isInputMultiline() const override { return controller_.isMultiline(); }

        private:
            std::size_t caret() const {
                const text::TextPosition& at = controller_.caret().position();
                return at.isValid() ? std::min(at.offset(), inputLength()) : inputLength();
            }

            SubView& view_;
            TextController& controller_;
        };

        std::shared_ptr<TextInputClient> textOf(SubView* view) {
            if (view == nullptr) {
                return nullptr;
            }
            if (view->textInputClient() != nullptr) {
                return std::shared_ptr<TextInputClient>(std::shared_ptr<void>(), view->textInputClient());   // not owned
            }
            if (auto* field = dynamic_cast<TextField*>(view)) {
                return std::make_shared<ControllerText>(*view, field->controller());
            }
            if (auto* control = dynamic_cast<TextControl*>(view)) {
                return std::make_shared<ControllerText>(*view, control->controller());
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

    }

    std::shared_ptr<TextInputClient> focusedText(RootView& root) {
        return textOf(root.focusedSubView());
    }

    std::shared_ptr<TextInputClient> TextComposition::client(RootView& root) const {
        return view_ != nullptr && contains(root, view_) && view_->textInputClient() == set_ ? textOf(view_) : nullptr;
    }

    bool TextComposition::lost(RootView& root) const {
        return active() && (view_ != root.focusedSubView() || client(root) == nullptr);
    }

    std::u16string TextComposition::text(RootView& root) const {
        const std::shared_ptr<TextInputClient> current = client(root);
        return current != nullptr ? current->inputText(text::TextRange(start_, length_)) : std::u16string();
    }

    void TextComposition::set(RootView& root, const std::u16string& text, std::size_t caretAt, std::size_t clauseStart,
                              std::size_t clauseLength) {
        std::shared_ptr<TextInputClient> current = client(root);
        if (current == nullptr) {
            view_ = nullptr;
            current = focusedText(root);
            if (current == nullptr || text.empty()) {
                return;
            }
            view_ = root.focusedSubView();
            set_ = view_->textInputClient();
            length_ = 0;
            // One undo step for the whole composition, whatever it goes through on the way.
            current->beginComposition();
            const text::TextRange selected = current->inputSelection();
            start_ = selected.start();
            if (selected.length() > 0) {
                current->selectInput(text::TextRange(start_, 0));
                current->replaceInput(selected, std::u16string());
            }
        }

        const std::size_t before = current->inputLength();
        current->replaceInput(text::TextRange(start_, length_), text);
        // By what the text took: a read-only or full one refuses.
        length_ = current->inputLength() + length_ - before;
        current->selectInput(text::TextRange(start_ + std::min(caretAt, length_), 0));
        const std::size_t clause = clauseLength > 0 ? std::min(clauseStart, length_) : length_;
        current->markComposition(text::TextRange(start_, length_), text::TextRange(start_ + clause, std::min(clauseLength, length_ - clause)));
        if (text.empty()) {
            end(root);
        }
    }

    void TextComposition::finish(RootView& root) {
        if (const std::shared_ptr<TextInputClient> current = client(root)) {
            current->selectInput(text::TextRange(start_ + length_, 0));
        }
        end(root);
    }

    void TextComposition::remove(RootView& root) {
        if (const std::shared_ptr<TextInputClient> current = client(root)) {
            current->replaceInput(text::TextRange(start_, length_), std::u16string());
            current->selectInput(text::TextRange(start_, 0));
            length_ = 0;
        }
    }

    void TextComposition::end(RootView& root) {
        if (const std::shared_ptr<TextInputClient> current = client(root)) {
            current->markComposition(text::TextRange(start_, 0), text::TextRange(start_, 0));
            current->endComposition();
        }
        view_ = nullptr;
        length_ = 0;
    }

    Rect caretScreenRect(RootView& root, std::size_t offset) {
        const std::shared_ptr<TextInputClient> text = focusedText(root);
        return text != nullptr ? text->caretScreenBounds(std::min(offset, text->inputLength())) : Rect();
    }

}
