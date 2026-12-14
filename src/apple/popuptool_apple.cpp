// The Apple half of PopupTool. The model/dismiss logic mirrors win32/popuptool_win32.cpp; the window itself is behind
// popuptool_platform.h (macos/popuptool_macos.mm, or popuptool_ios_stub.cpp).
#include "newui/popuptool.h"
#include "popuptool_platform.h"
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

    void PopupTool::preCreateHints(size_t&, size_t& windowStyleFlags, size_t&) {
        windowStyleFlags = detail::kTopLevelPopupStyle;
    }

    void PopupTool::postCreate() {
        RootView::postCreate();

        if (windowHandle() == nullptr) {
            return;
        }

        onSizeChanged.add(this, &PopupTool::onRootSizeChanged);
        onKeyDown.add(this, &PopupTool::onRootKeyDown);
        onLostFocus.add(this, &PopupTool::onRootLostFocus);
        onRedrawNeeded.add(this, &PopupTool::onRootRedrawNeeded);

        // Transparent wherever neither the Underlay nor a child paints.
        style().setBackgroundColor(Color(0.0f, 0.0f, 0.0f, 0.0f));

        underlay_ = std::make_unique<Underlay>();
        underlay_->viewSized(bounds().size());
        present();

        // As on Windows: paint again once the caller has had a turn to add children.
        if (RunLoop::current()) {
            std::shared_ptr<bool> alive = aliveFlag_;
            RunLoop::current().post([this, alive]() {
                if (*alive) {
                    repaintNow();
                }
            });
        }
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
        detail::placePopupToolWindow(windowHandle(), bounds);
        present();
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
        // Never pulls the keyboard from another window the user has gone to.
        if (!dismissedByFocusLoss_) {
            dismissOnFocusLost_ = false;  // handing the keyboard back is not a second dismissal
            detail::returnFocusToPopupToolOwner(windowHandle());
        }
        free();  // destroy(), then delete - also leaving the owner, if a component owns this popup
    }

    void PopupTool::present() {
        if (windowHandle() == nullptr || !underlay_) {
            return;
        }

        underlay_->render();

        gfx::Image& img = underlay_->image();
        if (!img.isValid()) {
            return;
        }

        {
            BLContext ctx(img.blImage());
            ctx.blit_image(BLPoint(0, 0), getImageBuffer());
            ctx.end();
        }

        detail::presentPopupToolImage(windowHandle(), img.blImage());
    }

}
