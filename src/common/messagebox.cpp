#include "messagebox.h"

#include "newui/controls.h"
#include "newui/fontmanager.h"
#include "newui/layout.h"
#include "newui/rootview.h"
#include "newui/subview.h"
#include "newui/uicolormanager.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace newui {

    namespace detail {

        namespace {

            // Device pixels, as Windows sizes its own message box at 100%.
            constexpr float kPadding = 24.0f;        // around the icon and text
            constexpr float kIconSize = 32.0f;
            constexpr float kIconGap = 16.0f;        // icon to text
            constexpr float kTextWidth = 400.0f;     // where lines wrap
            constexpr float kStripPadding = 12.0f;   // around the buttons
            constexpr float kButtonGap = 8.0f;
            constexpr float kButtonMinWidth = 88.0f;
            constexpr float kButtonTextPadding = 16.0f;   // each side of a button's label, at least
            constexpr float kMinClientWidth = 300.0f;

            std::function<void(RootView&)>& shownHook() {
                static std::function<void(RootView&)> hook;
                return hook;
            }

            // What the box's labels and buttons draw with (a control's font when its style sets none).
            Font messageFont() { return FontManager::uiFont(ControlSize::Regular); }

            float lineHeightOf(const Font& font) { return font.lineHeight() + 4.0f; }

            // The length of the UTF-8 sequence that starts with lead.
            std::size_t sequenceLength(unsigned char lead) {
                return lead < 0x80 ? 1 : (lead & 0xE0) == 0xC0 ? 2 : (lead & 0xF0) == 0xE0 ? 3 : (lead & 0xF8) == 0xF0 ? 4 : 1;
            }

            // Adds paragraph (no line breaks in it) to lines, wrapped.
            void wrapParagraph(const std::string& paragraph, const Font& font, float maxWidth, std::vector<std::string>& lines) {
                const auto fits = [&](const std::string& s) { return font.measureText(s).width <= maxWidth; };
                std::string line;
                std::size_t i = 0;
                while (i < paragraph.size()) {
                    // The next word, with the spaces before it.
                    std::size_t start = i;
                    while (i < paragraph.size() && paragraph[i] == ' ') {
                        ++i;
                    }
                    while (i < paragraph.size() && paragraph[i] != ' ') {
                        ++i;
                    }
                    const std::string piece = paragraph.substr(start, i - start);
                    if (fits(line + piece)) {
                        line += piece;
                        continue;
                    }
                    // Doesn't fit: the word starts a line of its own (its leading spaces dropped).
                    std::string word = piece.substr(piece.find_first_not_of(' ') == std::string::npos ? piece.size()
                                                                                                         : piece.find_first_not_of(' '));
                    if (!line.empty()) {
                        lines.push_back(line);
                        line.clear();
                    }
                    if (fits(word)) {
                        line = word;
                        continue;
                    }
                    // Wider than a line by itself: broken between characters.
                    std::size_t j = 0;
                    while (j < word.size()) {
                        const std::size_t n = std::min(sequenceLength(static_cast<unsigned char>(word[j])), word.size() - j);
                        const std::string ch = word.substr(j, n);
                        if (!line.empty() && !fits(line + ch)) {
                            lines.push_back(line);
                            line.clear();
                        }
                        line += ch;
                        j += n;
                    }
                }
                lines.push_back(line);
            }

            BLRgba32 rgb(std::uint32_t value) { return BLRgba32(0xFF000000u | value); }

            // The icon, drawn rather than taken from a theme: Fluent's filled circle (or triangle) with a white mark (dark
            // on the lighter colours of a dark theme).
            class MessageBoxIconView : public SubView {
            public:
                explicit MessageBoxIconView(MessageBoxIcon icon) : icon_(icon) {}
                bool canBecomeFocused() const override { return false; }

                void paint(BLContext& ctx) override {
                    const Rect r = getClientBounds();
                    const double s = std::min(r.width(), r.height());
                    const double cx = r.left() + r.width() / 2.0, cy = r.top() + r.height() / 2.0;
                    const bool dark = UIColorManager::colorFor(UIColorRole::WindowBackground).toBLRgba32().r() < 0x80;
                    const BLRgba32 white = rgb(0xFFFFFF);
                    switch (icon_) {
                        case MessageBoxIcon::Information:
                        case MessageBoxIcon::Question: {
                            ctx.set_fill_style(UIColorManager::colorFor(UIColorRole::HighlightBackground).toBLRgba32());   // the accent
                            ctx.fill_circle(cx, cy, s / 2.0);
                            ctx.set_fill_style(dark ? rgb(0x000000) : white);
                            if (icon_ == MessageBoxIcon::Information) {
                                ctx.fill_circle(cx, cy - s * 0.22, s * 0.065);
                                ctx.fill_round_rect(BLRoundRect(cx - s * 0.055, cy - s * 0.09, s * 0.11, s * 0.36, s * 0.05));
                            } else {
                                BLPath mark;
                                mark.move_to(cx - s * 0.15, cy - s * 0.12);
                                mark.cubic_to(cx - s * 0.15, cy - s * 0.32, cx + s * 0.17, cy - s * 0.32, cx + s * 0.16, cy - s * 0.11);
                                mark.cubic_to(cx + s * 0.15, cy + s * 0.02, cx, cy + s * 0.0, cx, cy + s * 0.12);
                                ctx.set_stroke_style(dark ? rgb(0x000000) : white);
                                ctx.set_stroke_width(s * 0.1);
                                ctx.set_stroke_caps(BL_STROKE_CAP_ROUND);
                                ctx.stroke_path(mark);
                                ctx.fill_circle(cx, cy + s * 0.27, s * 0.065);
                            }
                            break;
                        }
                        case MessageBoxIcon::Warning: {
                            BLPath triangle;
                            triangle.move_to(cx, r.top() + s * 0.06);
                            triangle.line_to(r.left() + s * 0.98, r.top() + s * 0.92);
                            triangle.line_to(r.left() + s * 0.02, r.top() + s * 0.92);
                            triangle.close();
                            ctx.set_fill_style(rgb(0xFCE100));
                            ctx.set_stroke_style(rgb(0xFCE100));
                            ctx.set_stroke_width(s * 0.08);
                            ctx.set_stroke_join(BL_STROKE_JOIN_ROUND);
                            ctx.fill_path(triangle);
                            ctx.stroke_path(triangle);
                            ctx.set_fill_style(rgb(0x1A1A1A));
                            ctx.fill_round_rect(BLRoundRect(cx - s * 0.05, r.top() + s * 0.34, s * 0.1, s * 0.32, s * 0.05));
                            ctx.fill_circle(cx, r.top() + s * 0.78, s * 0.06);
                            break;
                        }
                        case MessageBoxIcon::Error: {
                            ctx.set_fill_style(dark ? rgb(0xE37D80) : rgb(0xC42B1C));
                            ctx.fill_circle(cx, cy, s / 2.0);
                            ctx.set_stroke_style(dark ? rgb(0x000000) : white);
                            ctx.set_stroke_width(s * 0.1);
                            ctx.set_stroke_caps(BL_STROKE_CAP_ROUND);
                            const double d = s * 0.17;
                            ctx.stroke_line(cx - d, cy - d, cx + d, cy + d);
                            ctx.stroke_line(cx + d, cy - d, cx - d, cy + d);
                            break;
                        }
                        case MessageBoxIcon::None:
                            break;
                    }
                }

            private:
                MessageBoxIcon icon_;
            };

            // The whole client area: the content (icon and lines of text) on the control background, the buttons
            // right-aligned in a strip along the bottom. Laid out from its own size, so a larger window than asked for
            // (a compositor's decorations) only gives the content more room.
            class MessageBoxView : public SubView {
            public:
                MessageBoxIconView* icon = nullptr;     // null: no icon
                SubView* text = nullptr;
                std::vector<Label*> lines;
                std::vector<Button*> buttons;
                float textWidth = 0.0f, lineHeight = 20.0f, buttonHeight = 28.0f;
                std::vector<float> buttonWidths;

                bool canBecomeFocused() const override { return false; }

                float stripHeight() const { return buttonHeight + 2.0f * kStripPadding; }

                void updateLayout() override {
                    SubView::updateLayout();
                    // Not while the box is being taken apart (each child removed lays it out again).
                    const std::size_t children = (icon != nullptr ? 1u : 0u) + (text != nullptr ? 1u : 0u) + buttons.size();
                    if (childViews().size() != children) {
                        return;
                    }
                    const Rect r = getClientBounds();
                    const float textHeight = lineHeight * float(lines.size());
                    const float contentHeight = std::max(icon != nullptr ? kIconSize : 0.0f, textHeight);
                    float x = kPadding;
                    if (icon != nullptr) {
                        icon->setBounds(Rect(x, kPadding + (contentHeight - kIconSize) / 2.0f, kIconSize, kIconSize));
                        x += kIconSize + kIconGap;
                    }
                    if (text != nullptr) {
                        text->setBounds(Rect(x, kPadding + (contentHeight - textHeight) / 2.0f, textWidth, textHeight));
                        for (std::size_t i = 0; i < lines.size(); ++i) {
                            lines[i]->setBounds(Rect(0.0f, lineHeight * float(i), textWidth, lineHeight));
                        }
                    }
                    float right = r.width() - kStripPadding;
                    const float top = r.height() - stripHeight() + kStripPadding;
                    for (std::size_t i = buttons.size(); i-- > 0;) {
                        right -= buttonWidths[i];
                        buttons[i]->setBounds(Rect(right, top, buttonWidths[i], buttonHeight));
                        right -= kButtonGap;
                    }
                }

                void paint(BLContext& ctx) override {
                    const Rect r = getClientBounds();
                    const float strip = r.height() - stripHeight();
                    ctx.set_fill_style(UIColorManager::colorFor(UIColorRole::ControlBackground).toBLRgba32());
                    ctx.fill_rect(BLRect(r.left(), r.top(), r.width(), strip));
                    ctx.set_fill_style(UIColorManager::colorFor(UIColorRole::WindowBackground).toBLRgba32());
                    ctx.fill_rect(BLRect(r.left(), r.top() + strip, r.width(), r.height() - strip));
                    ctx.set_fill_style(UIColorManager::colorFor(UIColorRole::ControlBorder).toBLRgba32());
                    ctx.fill_rect(BLRect(r.left(), r.top() + strip, r.width(), 1.0));
                }
            };

        }

        std::vector<MessageBoxChoice> messageBoxChoices(MessageBoxButtons buttons) {
            const MessageBoxChoice ok{ "OK", DialogResult::Ok, "messageBoxOk" };
            const MessageBoxChoice cancel{ "Cancel", DialogResult::Cancel, "messageBoxCancel" };
            const MessageBoxChoice yes{ "Yes", DialogResult::Yes, "messageBoxYes" };
            const MessageBoxChoice no{ "No", DialogResult::No, "messageBoxNo" };
            const MessageBoxChoice retry{ "Retry", DialogResult::Retry, "messageBoxRetry" };
            switch (buttons) {
                case MessageBoxButtons::Ok: return { ok };
                case MessageBoxButtons::OkCancel: return { ok, cancel };
                case MessageBoxButtons::YesNo: return { yes, no };
                case MessageBoxButtons::YesNoCancel: return { yes, no, cancel };
                case MessageBoxButtons::RetryCancel: return { retry, cancel };
                case MessageBoxButtons::AbortRetryIgnore:
                    return { { "Abort", DialogResult::Abort, "messageBoxAbort" }, retry,
                             { "Ignore", DialogResult::Ignore, "messageBoxIgnore" } };
            }
            return { ok };
        }

        DialogResult messageBoxDismissResult(MessageBoxButtons buttons) {
            switch (buttons) {
                case MessageBoxButtons::Ok: return DialogResult::Ok;
                case MessageBoxButtons::OkCancel:
                case MessageBoxButtons::YesNoCancel:
                case MessageBoxButtons::RetryCancel: return DialogResult::Cancel;
                case MessageBoxButtons::YesNo:
                case MessageBoxButtons::AbortRetryIgnore: return DialogResult::None;
            }
            return DialogResult::None;
        }

        std::vector<std::string> wrapText(const std::string& text, const Font& font, float maxWidth) {
            std::vector<std::string> lines;
            std::size_t start = 0;
            for (;;) {
                const std::size_t end = text.find('\n', start);
                std::string paragraph = text.substr(start, end == std::string::npos ? std::string::npos : end - start);
                if (!paragraph.empty() && paragraph.back() == '\r') {
                    paragraph.pop_back();
                }
                wrapParagraph(paragraph, font, maxWidth, lines);
                if (end == std::string::npos) {
                    return lines;
                }
                start = end + 1;
            }
        }

        Size buildMessageBox(Dialog& dialog, const std::string& text, const std::string& title, MessageBoxButtons buttons,
                             MessageBoxIcon icon) {
            dialog.setTitle(title);
            RootView& root = dialog.rootView();
            root.setName("messageBoxRoot");
            const Font font = messageFont();

            auto* view = new MessageBoxView();
            view->setVisible(true);
            view->lineHeight = lineHeightOf(font);

            if (icon != MessageBoxIcon::None) {
                view->icon = new MessageBoxIconView(icon);
                view->icon->setName("messageBoxIcon");
                view->icon->setVisible(true);
                view->addChild(view->icon);
            }

            const std::vector<std::string> wrapped = wrapText(text, font, kTextWidth);
            view->text = new SubView();
            view->text->setName("messageBoxText");
            view->text->setVisible(true);
            for (std::size_t i = 0; i < wrapped.size(); ++i) {
                auto* line = new Label();
                line->setName("messageBoxLine" + std::to_string(i));
                line->setVisible(true);
                line->setTextAlignment(TextAlignment::Left);
                line->setText(wrapped[i]);
                view->text->addChild(line);
                view->lines.push_back(line);
                view->textWidth = std::max(view->textWidth, std::ceil(font.measureText(wrapped[i]).width) + 2.0f);
            }
            view->addChild(view->text);

            // The first button is the default (Enter) and has the focus; the one Escape gives, if any, is the cancel
            // control (UIInputManager::routeDialogKeyDown()).
            const DialogResult dismiss = messageBoxDismissResult(buttons);
            float buttonsWidth = 0.0f;
            for (const MessageBoxChoice& choice : messageBoxChoices(buttons)) {
                auto* button = new Button();
                button->setName(choice.name);
                button->setVisible(true);
                button->setText(choice.label);
                button->setDefaultControl(view->buttons.empty());
                button->setCancelControl(choice.result == dismiss);
                const DialogResult result = choice.result;
                button->onClick.add(std::function<SyncReturn(Control&)>([&dialog, result](Control&) {
                    dialog.close(result);
                    return SyncReturn::Handled;
                }));
                const float width = std::max(kButtonMinWidth, std::ceil(font.measureText(choice.label).width) + 2.0f * kButtonTextPadding);
                view->buttonWidths.push_back(width);
                buttonsWidth += width + (view->buttons.empty() ? 0.0f : kButtonGap);
                view->addChild(button);
                view->buttons.push_back(button);
                view->buttonHeight = button->desiredSize().height;   // the standard button height, as everywhere
            }

            // A box with no way to dismiss it (Yes/No, Abort/Retry/Ignore) closes only by its buttons, as on Windows.
            if (dismiss == DialogResult::None) {
                dialog.onClosing.add(std::function<SyncReturn(Frame&, bool&)>([&dialog](Frame&, bool& canClose) {
                    if (dialog.result() == DialogResult::None) {
                        canClose = false;
                    }
                    return SyncReturn::Handled;
                }));
            }

            auto layout = std::make_unique<FlexLayout>(Orientation::Vertical);
            layout->setCrossAxisAlignment(CrossAxisAlignment::Stretch);
            root.setLayout(std::move(layout));
            view->setLayoutParams(std::make_unique<FlexLayoutParams>(1.0f));
            root.addChild(view);
            if (!view->buttons.empty()) {
                root.setFocusedSubView(view->buttons.front());
            }

            const float contentWidth = (icon != MessageBoxIcon::None ? kIconSize + kIconGap : 0.0f) + view->textWidth;
            const float contentHeight = std::max(icon != MessageBoxIcon::None ? kIconSize : 0.0f,
                                                 view->lineHeight * float(view->lines.size()));
            const float width = std::max({ kMinClientWidth, contentWidth + 2.0f * kPadding, buttonsWidth + 2.0f * kStripPadding });
            const float height = contentHeight + 2.0f * kPadding + view->stripHeight();
            return Size(std::ceil(width), std::ceil(height));
        }

        DialogResult messageBoxResult(MessageBoxButtons buttons, DialogResult result) {
            if (result == DialogResult::Cancel || result == DialogResult::None) {
                const DialogResult dismiss = messageBoxDismissResult(buttons);
                return dismiss != DialogResult::None ? dismiss : result;
            }
            return result;
        }

        void setMessageBoxShownHook(std::function<void(RootView&)> hook) { shownHook() = std::move(hook); }

        void messageBoxShown(RootView& root) {
            if (shownHook()) {
                shownHook()(root);
            }
        }

    }

}
