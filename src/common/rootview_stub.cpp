// RootView's native half on iOS and headless Linux (macOS: src/macos/rootview_macos.mm): no native view, so the window
// lifecycle is inert and the platform hooks do nothing.
#include "newui/rootview.h"
#include "newui/application.h"
#include "../rootview_platform.h"

namespace newui {

    namespace detail {

        void applyNativeBounds(NativeWindowHandle, const Rect&) {}
        void flushNativePaint(NativeWindowHandle) {}
        void applyCursor(const Cursor&) {}

        void startNativeDrag(NativeWindowHandle, std::vector<VirtualFile>&, const std::u16string&, bool, const Point&,
                             std::function<void(DropEffect)> done) {
            done(DropEffect::None);
        }

        void debugOutput(const char*) {}

    }

    RootView* RootView::fromWindow(NativeWindowHandle) { return nullptr; }

    // No native window can be created yet.
    bool RootView::initialize() { return false; }
    bool RootView::penMessage(NativeMessage, const PenState&) { return false; }

    void RootView::viewCreated() {
        onCreated(*this);
    }

    void RootView::releaseWindow() {
        viewHandle_ = nullptr;
        surface_->setWindow(nullptr);
    }

}
