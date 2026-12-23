#include "newui/textinputdialog.h"

#include "newui/bundle.h"
#include "newui/controls.h"
#include "newui/rootview.h"
#include "newui/utils.h"

#include <algorithm>

namespace newui {

    TextInputDialog::TextInputDialog() {
        setName("textinputdialog");
        Bundle::instance().loadDialog(*this);
        message_ = rootView().findView<Label>("messageLabel");
        line_ = rootView().findView<TextField>("lineInput");
        scroll_ = rootView().findView<ScrollView>("textScroll");
        box_ = rootView().findView<TextControl>("textInput");
        ok_ = rootView().findView<Button>("okButton");
        cancel_ = rootView().findView<Button>("cancelButton");
        if (line_ != nullptr) {
            line_->onReturnPressed.add([this](TextField&) {
                accept();
                return SyncReturn::Handled;
            });
        }
        if (box_ != nullptr) {
            box_->onReturnPressed.add([this](TextControl&, std::uint32_t keyMask) {
                if ((keyMask & kmCtrl) == 0) {
                    return SyncReturn(SyncReturn::Ignored);   // a newline
                }
                accept();
                return SyncReturn(SyncReturn::Handled);
            });
        }
        if (ok_ != nullptr) {
            ok_->onClick.add([this](Control&) {
                accept();
                return SyncReturn::Handled;
            });
        }
        if (cancel_ != nullptr) {
            cancel_->onClick.add([this](Control&) {
                close(DialogResult::Cancel);
                return SyncReturn::Handled;
            });
        }
    }

    void TextInputDialog::setMessage(const std::string& message) {
        if (message_ != nullptr) {
            message_->setText(message);
        }
    }

    void TextInputDialog::setMultiLine(bool multiLine) {
        const std::u16string current = text();
        multiLine_ = multiLine;
        if (line_ != nullptr) {
            line_->setVisible(!multiLine);
        }
        if (scroll_ != nullptr) {
            scroll_->setVisible(multiLine);
        }
        if (multiLine) {
            Rect b = getBounds();
            b.setSize(Size(b.width(), (std::max)(b.height(), kMultiLineHeight)));
            setBounds(b);
        }
        setText(current);
        rootView().setFocusedSubView(multiLine ? static_cast<SubView*>(box_) : static_cast<SubView*>(line_));
    }

    void TextInputDialog::setText(const std::u16string& text) {
        if (multiLine_ && box_ != nullptr) {
            box_->setText(text);
        } else if (line_ != nullptr) {
            line_->setText(text);
        }
    }

    std::u16string TextInputDialog::text() const {
        if (multiLine_ && box_ != nullptr) {
            return box_->text();
        }
        return line_ != nullptr ? line_->text() : std::u16string();
    }

    void TextInputDialog::setOkText(const std::string& text) {
        if (ok_ != nullptr) {
            ok_->setText(text);
        }
    }

    void TextInputDialog::accept() {
        close(DialogResult::Ok);
    }

    bool TextInputDialog::ask(Frame* owner, const std::string& title, const std::string& message, std::u16string& text,
                              bool multiLine) {
        TextInputDialog dialog;
        dialog.setTitle(title);
        dialog.setMessage(message);
        dialog.setMultiLine(multiLine);
        dialog.setText(text);
        const bool ok = dialog.showModal(owner) == DialogResult::Ok;
        text = dialog.text();   // on Cancel too: a caller can keep what was typed
        return ok;
    }

}
