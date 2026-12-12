// Apple placeholder for the native half of PopupTool (a layered top-level popup presented via
// UpdateLayeredWindow on Windows). The model/dismiss logic mirrors win32/popuptool_win32.cpp;
// there is no native window yet, so present() draws nowhere.
// TODO: borderless transparent NSPanel + CGImage/CALayer present, focus-loss and Escape handling.
#include "newui/popuptool.h"
#include "newui/color.h"
#include "newui/keyboard_constants.h"
#include "newui/runloop.h"
#include "newui/viewstyle.h"

namespace newui {

    PopupTool::PopupTool(NativeWindowHandle ownerHwnd, NativeInstanceHandle instanceHandle, const newui::Rect& bounds, const std::string& name)
        : RootView(ownerHwnd, instanceHandle, bounds, name), ownerHwnd_(ownerHwnd) {
        setPresentBackend(PresentBackend::Memory);
        setRepaintMode(RepaintMode::Full);
    }

    PopupTool::~PopupTool() {
        *aliveFlag_ = false;
    }

    void PopupTool::preCreateHints(size_t&, size_t&, size_t&) {
    }

    void PopupTool::postCreate() {
        RootView::postCreate();
        // No native window on Apple yet: no underlay, no event hookup.
    }

    BLFormat PopupTool::imageBufferFormat() const {
        return BL_FORMAT_PRGB32;
    }

    SyncReturn PopupTool::onRootRedrawNeeded(RootView&) {
        BLContext ctx(getImageBuffer());
        ctx.clear_all();
        ctx.end();
        return SyncReturn::Handled;
    }

    void PopupTool::presentRepaintedBuffer() {
        present();
    }

    void PopupTool::setBounds(const Rect& bounds) {
        RootView::setBounds(bounds);
    }

    SyncReturn PopupTool::onRootSizeChanged(View&, const Size& newSize) {
        if (underlay_) {
            underlay_->viewSized(newSize);
        }
        return SyncReturn::Handled;
    }

    SyncReturn PopupTool::onRootKeyDown(View&, std::uint32_t, int, int, std::uint32_t VKeyCode) {
        if (VKeyCode != vkEscape) {
            return SyncReturn::Ignored;
        }
        dismiss();
        return SyncReturn::Handled;
    }

    SyncReturn PopupTool::onRootLostFocus(View&) {
        if (dismissOnFocusLost_) {
            dismissedByFocusLoss_ = true;
            dismiss();
        }
        return SyncReturn::Handled;
    }

    void PopupTool::dismiss() {
        if (!RunLoop::current()) {
            dismissNow();
            return;
        }
        std::shared_ptr<bool> alive = aliveFlag_;
        RunLoop::current().post([this, alive]() {
            if (*alive) {
                dismissNow();
            }
        });
    }

    void PopupTool::dismissNow() {
        onDismissed(*this);
        destroy();
        delete this;
    }

    void PopupTool::present() {
    }

}
