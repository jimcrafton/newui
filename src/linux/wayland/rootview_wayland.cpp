// The Wayland halves of RootView, View's screen conversions, DisplayMetrics and PresentSurface. A frame's RootView
// draws the window's client area: its view handle is a WaylandView, and its PresentSurface hands what changed to the
// window (window_wayland.cpp), which copies it into the next buffer it commits.
#include "wayland.h"
#include "newui/displayunit.h"
#include "newui/popuptool.h"
#include "newui/subview.h"
#include "newui/view.h"
#include "../../rootview_platform.h"
#include "../../common/popuptool_platform.h"

#include <cstring>

namespace newui {

    namespace detail {

        void applyNativeBounds(NativeWindowHandle, const Rect&) {}
        void flushNativePaint(NativeWindowHandle) {}

        void applyCursor(const Cursor& cursor) {
            if (WaylandConnection* connection = WaylandConnection::get()) {
                connection->setPointerCursor(cursor);
            }
        }

        // startNativeDrag(): dragndrop_wayland.cpp.

        void debugOutput(const char*) {}

    }

    RootView* RootView::fromWindow(NativeWindowHandle handle) {
        auto* h = static_cast<detail::WaylandHandle*>(handle);
        return h != nullptr && h->kind == detail::WaylandHandle::Kind::View ? static_cast<detail::WaylandView*>(h)->owner
                                                                            : nullptr;
    }

    // On Wayland a pen comes through tablet-v2 (tablet_wayland.cpp), which calls this with the pen's state just before
    // the mouse events it makes from it, and with an empty one once it leaves; message is unused. Those mouse events
    // already go straight to the view (Windows' press-and-hold wait, which takesPenDirectly() avoids, isn't there):
    // nothing is taken here.
    bool RootView::penMessage(NativeMessage, const PenState& state) {
        penState_ = state;
        return false;
    }

    bool RootView::initialize() {
        if (name_.empty()) {
            return false;
        }
        // A frame's view draws its window's client area. Without a frame, a PopupTool asks (preCreateHints()) for a
        // window of its own: a bare popup of its owner's window. TODO(linuxport): a hosted RootView (a subsurface).
        bool popup = false;
        detail::WaylandWindow* window = nullptr;
        if (parentFrame_ != nullptr) {
            window = detail::windowOf(parentFrame_->frameHandle());
        } else {
            size_t classFlags = 0, styleFlags = 0, exStyleFlags = 0;
            preCreateHints(classFlags, styleFlags, exStyleFlags);
            detail::WaylandWindow* owner = detail::windowOf(externalParentHandle_);
            if ((styleFlags & detail::kTopLevelPopupStyle) == 0 || owner == nullptr) {
                return false;
            }
            popup = true;
            window = new detail::WaylandWindow(owner);
            window->placePopup(bounds_, Rect());
            // The compositor ended it (a click outside, or its owner went): as losing the keyboard does on Windows.
            window->onPopupDone = [this]() {
                if (auto* tool = dynamic_cast<PopupTool*>(this)) {
                    tool->dismiss();
                }
            };
        }
        if (window == nullptr) {
            return false;
        }

        auto* view = new detail::WaylandView();
        view->owner = this;
        window->attachView(view);
        viewHandle_ = view;
        surface_->setWindow(view);

        viewCreated();

        // The frame sizes this view from the window's first configure (WaylandWindow::start()).
        resizeImageBuffer((int)bounds_.size().width, (int)bounds_.size().height);

        postCreate();

        if (popup && !window->showPopup()) {
            // Refused: dismissed, as one the compositor ends at once would be.
            window->onPopupDone();
        }

        return View::initialize();
    }

    void RootView::viewCreated() {
        refreshDisplayMetrics();
        onCreated(*this);
    }

    void RootView::releaseWindow() {
        if (viewHandle_ == nullptr) {
            return;
        }
        auto* view = static_cast<detail::WaylandView*>(viewHandle_);
        if (detail::WaylandWindow* window = view->window) {
            window->detachView(view);
            if (window->isBare()) {
                window->destroyOwned();   // a PopupTool's window is its view's
            }
        }
        delete view;
        viewHandle_ = nullptr;
        surface_->setWindow(nullptr);
    }

    // "Screen" is the toplevel's own geometry, in device pixels (plan 7.11); a popup is somewhere in its toplevel's.
    Point View::localToScreen(const Point& localPt) const {
        Point pt = localToRoot(localPt);
        const RootView* root = rootView();
        if (detail::WaylandWindow* window = root != nullptr ? detail::windowOf(root->windowHandle()) : nullptr) {
            pt = pt + window->screenOrigin() + window->clientOrigin();
        }
        return pt;
    }

    Point View::screenToLocal(const Point& screenPt) const {
        Point pt = screenPt;
        const RootView* root = rootView();
        if (detail::WaylandWindow* window = root != nullptr ? detail::windowOf(root->windowHandle()) : nullptr) {
            pt = pt - window->screenOrigin() - window->clientOrigin();
        }
        return rootToLocal(pt);
    }

    std::uint32_t currentKeyModifiers() {
        detail::WaylandConnection* connection = detail::WaylandConnection::get();
        return connection != nullptr ? connection->keyMask() : 0;
    }

    DisplayMetrics DisplayMetrics::forWindow(NativeWindowHandle handle) {
        detail::WaylandWindow* window = detail::windowOf(handle);
        return forDpi(window != nullptr ? unsigned(float(kBaselineDpi) * window->scale() + 0.5f) : kBaselineDpi);
    }

    namespace {

        // Blend2D renders into a plain buffer; present() tells the window which part of it changed.
        // TODO(linuxport): render straight into the shared-memory buffers (buffer age) instead of copying.
        class WaylandPresentSurface : public PresentSurface {
        public:
            PresentBackend backend() const override { return PresentBackend::Memory; }

            bool resize(int width, int height, BLFormat format) override {
                image_.reset();
                if (width <= 0 || height <= 0 || image_.create(width, height, format) != BL_SUCCESS) {
                    return false;
                }
                // create() leaves the pixels undefined; resize() promises transparent black.
                BLImageData data;
                image_.make_mutable(&data);
                std::memset(data.pixel_data, 0, size_t(data.stride) * size_t(height));
                return true;
            }

            void release() override { image_.reset(); }
            bool isValid() const override { return !image_.is_empty(); }
            BLImage& image() override { return image_; }

            void present(const newui::Rect& dirty) override {
                if (detail::WaylandWindow* window = detail::windowOf(this->window())) {
                    // A PopupTool presents its composed image itself (presentPopupToolImage), not the view's.
                    if (isValid() && !window->isBare()) {
                        window->present(image_, dirty);
                    }
                }
            }

            void paint(NativeDeviceContextHandle, const newui::Rect&) override {}

        private:
            BLImage image_;
        };

    }

    std::unique_ptr<PresentSurface> createPresentSurface(PresentBackend) {
        return std::make_unique<WaylandPresentSurface>();
    }

}
