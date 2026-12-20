#pragma once
// The door the AppKit classes use into Frame and RootView (a friend of both): they stand in for the Win32 WndProcs, so they
// need the same private members and protected event entry points. Internal: not installed with the public headers.
#include "newui/frame.h"
#include "newui/rootview.h"

@class NSView;
typedef struct CGImage* CGImageRef;

namespace newui {

    namespace detail {

        // Destroys a PopupFrame's panel, and with it the popup's views, at once; null: nothing (popupframe_macos.mm).
        void closePopupPanel(NativeWindowHandle handle);

        // A PopupTool's panel (popuptool_macos.mm), for RootView::initialize()/releaseWindow(). view is its content view.
        void attachPopupToolPanel(NSView* view, NativeWindowHandle owner, const Rect& bounds);
        void showPopupToolPanel(NSView* view);
        void closePopupToolPanel(NSView* view);  // nothing for a view without one

        // A copy of image's pixels (PRGB32 or XRGB32), for the caller to release; null if it has none.
        CGImageRef createCGImage(const BLImage& image);

        // Makes image the contents of the view's layer (presentsurface_macos.mm).
        void setLayerImage(NSView* view, const BLImage& image);

        struct MacAccess {
            // RootView
            static void setViewHandle(RootView& v, NativeWindowHandle handle) {
                v.viewHandle_ = handle;
                v.surface_->setWindow(handle);
            }
            static NativeWindowHandle externalParent(const RootView& v) { return v.externalParentHandle_; }
            static const Rect& bounds(const RootView& v) { return v.bounds_; }
            static void resizeImageBuffer(RootView& v, int width, int height) { v.resizeImageBuffer(width, height); }
            static void viewCreated(RootView& v) { v.viewCreated(); }
            static void clearCapture(RootView& v) { v.capturedSubView_ = nullptr; }

            static void mouseDown(RootView& v, const Point& pt, std::uint32_t buttons, std::uint32_t keys) { v.mouseDown(pt, buttons, keys); }
            static void mouseUp(RootView& v, const Point& pt, std::uint32_t buttons, std::uint32_t keys) { v.mouseUp(pt, buttons, keys); }
            static void mouseMove(RootView& v, const Point& pt, std::uint32_t buttons, std::uint32_t keys) { v.mouseMove(pt, buttons, keys); }
            static void mouseDblClick(RootView& v, const Point& pt, std::uint32_t buttons, std::uint32_t keys) { v.mouseDblClick(pt, buttons, keys); }
            static void mouseEntered(RootView& v, const Point& pt) { v.mouseEntered(pt); }
            static void mouseLeft(RootView& v, const Point& pt, std::uint32_t keys) { v.mouseLeft(pt, 0, keys); }
            static void navigateButton(RootView& v, const Point& pt, std::uint32_t button, std::uint32_t keys) {
                v.navigateButton(pt, button, keys);
            }
            static void mouseScroll(RootView& v, const Point& pt, const Point& amount, bool precise, float pixelsPerNotch) {
                v.mouseScroll(pt, amount, precise, pixelsPerNotch);
            }
            static void keyEvent(RootView& v, int type, std::uint32_t keys, int character, int repeat, std::uint32_t vk) {
                v.keyEvent(type, keys, character, repeat, vk);
            }
            static void gotFocus(RootView& v) { v.gotFocus(); }
            static void lostFocus(RootView& v) { v.lostFocus(); }
            static View* cursorTargetAt(RootView& v, const Point& pt) { return v.cursorTargetAt(pt); }

            // Frame
            static void setFrameHandle(Frame& f, NativeWindowHandle handle) { f.frameHandle_ = handle; }
            static bool frameCreated(Frame& f) { return f.frameCreated(); }
            static void destroy(Frame& f) { f.destroy(); }
            static void sizeChange(Frame& f, const Size& size) { f.sizeChange(size); }
            static void updateViewBounds(Frame& f) { f.updateViewBounds(); }
        };

    }

}
