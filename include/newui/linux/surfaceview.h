#pragma once

// Linux only (docs/linux-wayland-port-plan.md 7.18, G1). Not part of reflection (cmake/ReflectGen.cmake excludes
// include/newui/linux).

#include <newui/subview.h>
#include <newui/delegate.h>

#include <memory>

namespace newui {

    // A view whose area another renderer draws: Vulkan (VK_KHR_wayland_surface), EGL, a video decoder. On Wayland it
    // owns a wl_surface of its own, a subsurface of the window's, which newui keeps over the view: placed with the
    // window's frames (in step with a resize), clipped to the views around it as they scroll, unmapped while the view
    // or one of its parents is hidden. Input still goes to the window: the surface takes none, so the view gets its
    // mouse events like any other.
    //
    // The renderer draws pixelSize() pixels and presents on nativeSurface() whenever it likes (its own thread
    // included). With Vulkan, use a present mode that doesn't wait on frame callbacks from the main thread (MAILBOX or
    // IMMEDIATE): while newui moves or resizes the surface it is briefly synchronized with the window, whose frame
    // comes later on the same thread. Render the new size promptly after onSurfaceResized (best within it, on the
    // main thread): while the view is clipped by a parent the crop is in pixels of that size.
    //
    // Heap-only, like every View.
    class SurfaceView : public SubView {
    public:
        typedef Delegate<SurfaceView> SurfaceDelegate;

        SurfaceView();
        ~SurfaceView() override;

        void destroy() override;

        // The wl_display* the surface is on, and the wl_surface* to render to: null without one (not yet in a shown
        // window, or the headless build). Valid from onSurfaceCreated to onSurfaceDestroyed.
        void* nativeDisplay() const;
        void* nativeSurface() const;

        // The size to render, in device pixels: the view's.
        Size pixelSize() const;

        // The surface was made (nativeSurface() is valid; pixelSize() is its size), changed size, or is about to go
        // (destroy what renders to it now: the VkSurfaceKHR, the swapchain). All on the main thread, from a window's
        // frame: onSurfaceCreated is followed straight away by onSurfaceResized.
        SurfaceDelegate onSurfaceCreated;
        SurfaceDelegate onSurfaceResized;
        SurfaceDelegate onSurfaceDestroyed;

        // The platform's state (surfaceview_wayland.cpp).
        struct Native;
        Native* native() const { return native_.get(); }

    private:
        std::unique_ptr<Native> native_;
    };

}
