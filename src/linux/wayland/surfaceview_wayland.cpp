// SurfaceView on Wayland (include/newui/linux/surfaceview.h): a wl_surface per view, a subsurface of its window's,
// placed as each frame of the window is committed (docs/linux-wayland-port-plan.md 7.18, G1).
#include "newui/linux/surfaceview.h"
#include "wayland.h"

#include "viewporter-client-protocol.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace newui {

    // Per view: the surface (for its whole life in one window), its role (only while shown), and what was last told
    // to the compositor.
    struct SurfaceView::Native {
        SurfaceView* view = nullptr;
        detail::WaylandWindow* window = nullptr;
        wl_surface* surface = nullptr;
        wl_subsurface* subsurface = nullptr;
        wp_viewport* viewport = nullptr;
        bool synced = false;          // set_sync for the window's commit in progress
        // Last sent: the position (logical, in the window's surface), the destination size (logical), the source crop
        // (pixels of the view; empty: none), the buffer scale (without a viewport), and the pixel size announced.
        int x = 0, y = 0, destWidth = 0, destHeight = 0;
        Rect source;
        int bufferScale = 1;
        Size announced;
        bool placed = false;
    };

    namespace {

        std::vector<SurfaceView*>& allSurfaceViews() {
            static std::vector<SurfaceView*> views;
            return views;
        }

        // The window the view is in now, if that window has a surface.
        detail::WaylandWindow* currentWindow(const SurfaceView& view) {
            const RootView* root = view.rootView();
            if (root == nullptr) {
                return nullptr;
            }
            detail::WaylandWindow* window = detail::windowOf(root->windowHandle());
            return window != nullptr && window->surface() != nullptr ? window : nullptr;
        }

        // The part of the view that shows, in root (client pixel) coordinates: its bounds, cut by each parent's and the
        // root view's; empty if it or a parent is hidden.
        Rect visibleRect(const SurfaceView& view) {
            const RootView* root = view.rootView();
            if (root == nullptr) {
                return Rect();
            }
            const Point at = view.localToRoot(Point(0.0f, 0.0f));
            Rect visible(at.x, at.y, view.bounds().width(), view.bounds().height());
            for (const View* v = &view; v != nullptr; v = v->parent()) {
                // The root view's own flag says nothing: its window is shown.
                if (v != root && !v->isVisible()) {
                    return Rect();
                }
                if (v != &view) {
                    const Point origin = v->localToRoot(Point(0.0f, 0.0f));
                    const Rect area(origin.x, origin.y, v->bounds().width(), v->bounds().height());
                    const float left = std::max(visible.left(), area.left()), top = std::max(visible.top(), area.top());
                    const float right = std::min(visible.right(), area.right()), bottom = std::min(visible.bottom(), area.bottom());
                    if (right <= left || bottom <= top) {
                        return Rect();
                    }
                    visible = Rect(left, top, right - left, bottom - top);
                }
            }
            return visible;
        }

        void hide(SurfaceView::Native& n) {
            if (n.subsurface != nullptr) {
                wl_subsurface_destroy(n.subsurface);   // the surface is unmapped with its role
                n.subsurface = nullptr;
            }
            n.placed = false;
            n.synced = false;
        }

        // The surface goes (the view, or its place in this window, does): the renderer lets go of it first.
        void release(SurfaceView::Native& n) {
            if (n.surface == nullptr) {
                return;
            }
            n.view->onSurfaceDestroyed(*n.view);
            hide(n);
            if (n.viewport != nullptr) {
                wp_viewport_destroy(n.viewport);
                n.viewport = nullptr;
            }
            wl_surface_destroy(n.surface);
            n.surface = nullptr;
            n.window = nullptr;
            n.announced = Size();
        }

        void create(SurfaceView::Native& n, detail::WaylandWindow* window) {
            detail::WaylandConnection* connection = detail::WaylandConnection::get();
            n.window = window;
            n.surface = wl_compositor_create_surface(connection->compositor);
            // Input goes through to the window under it.
            wl_region* none = wl_compositor_create_region(connection->compositor);
            wl_surface_set_input_region(n.surface, none);
            wl_region_destroy(none);
            if (connection->viewporter != nullptr) {
                n.viewport = wp_viewporter_get_viewport(connection->viewporter, n.surface);
            }
            n.bufferScale = 1;
            n.source = Rect();
        }

        // Places one view's surface for the window's coming commit. True if it was synchronized for it.
        void place(SurfaceView& view, detail::WaylandWindow& window) {
            SurfaceView::Native& n = *view.native();
            detail::WaylandConnection* connection = detail::WaylandConnection::get();
            if (connection->subcompositor == nullptr) {
                return;
            }
            const Rect visible = visibleRect(view);
            if (visible.width() <= 0.0f || visible.height() <= 0.0f) {
                hide(n);
                return;
            }
            bool created = false;
            if (n.surface == nullptr) {
                create(n, &window);
                created = true;
            }
            const bool mapped = n.subsurface == nullptr;
            if (mapped) {
                n.subsurface = wl_subcompositor_get_subsurface(connection->subcompositor, n.surface, window.surface());
                n.placed = false;
            }

            const float scale = window.scale();
            const Point full = view.localToRoot(Point(0.0f, 0.0f));
            const Size size = view.pixelSize();
            int x, y, destWidth, destHeight, bufferScale = n.bufferScale;
            Rect source;
            if (n.viewport != nullptr) {
                // The part that shows, at its place; the crop is in the view's pixels, none when all of it shows.
                const Point topLeft = window.clientToSurface(Point(visible.left(), visible.top()));
                const Point bottomRight = window.clientToSurface(Point(visible.right(), visible.bottom()));
                x = int(std::lround(topLeft.x));
                y = int(std::lround(topLeft.y));
                destWidth = std::max(1, int(std::lround(bottomRight.x)) - x);
                destHeight = std::max(1, int(std::lround(bottomRight.y)) - y);
                const bool whole = visible.width() >= size.width && visible.height() >= size.height;
                if (!whole) {
                    source = Rect(visible.left() - full.x, visible.top() - full.y, visible.width(), visible.height());
                }
            } else {
                // No viewporter: whole pixels at an integer scale, unclipped.
                const Point topLeft = window.clientToSurface(full);
                x = int(std::lround(topLeft.x));
                y = int(std::lround(topLeft.y));
                bufferScale = std::max(1, int(std::lround(scale)));
                destWidth = int(size.width) / bufferScale;
                destHeight = int(size.height) / bufferScale;
            }

            const bool moved = !n.placed || x != n.x || y != n.y;
            const bool surfaceState = !n.placed || destWidth != n.destWidth || destHeight != n.destHeight ||
                                      source != n.source || bufferScale != n.bufferScale;
            const bool resized = created || size != n.announced;
            if (!moved && !surfaceState && !resized) {
                return;
            }
            // In step with the window's frame: what follows, and anything the renderer presents now, shows with it.
            wl_subsurface_set_sync(n.subsurface);
            n.synced = true;
            if (moved) {
                wl_subsurface_set_position(n.subsurface, x, y);
            }
            if (surfaceState) {
                if (n.viewport != nullptr) {
                    if (source.width() > 0.0f && source.height() > 0.0f) {
                        wp_viewport_set_source(n.viewport, wl_fixed_from_double(source.left()), wl_fixed_from_double(source.top()),
                                               wl_fixed_from_double(source.width()), wl_fixed_from_double(source.height()));
                    } else {
                        const wl_fixed_t unset = wl_fixed_from_int(-1);
                        wp_viewport_set_source(n.viewport, unset, unset, unset, unset);
                    }
                    wp_viewport_set_destination(n.viewport, destWidth, destHeight);
                } else if (bufferScale != n.bufferScale) {
                    wl_surface_set_buffer_scale(n.surface, bufferScale);
                }
            }
            n.x = x;
            n.y = y;
            n.destWidth = destWidth;
            n.destHeight = destHeight;
            n.source = source;
            n.bufferScale = bufferScale;
            n.placed = true;
            if (resized) {
                n.announced = size;
                if (created) {
                    view.onSurfaceCreated(view);
                }
                view.onSurfaceResized(view);
            }
            if (surfaceState && n.surface != nullptr) {
                wl_surface_commit(n.surface);   // cached until the window's commit
            }
        }

    }

    SurfaceView::SurfaceView() : native_(new Native) {
        native_->view = this;
        allSurfaceViews().push_back(this);
    }

    SurfaceView::~SurfaceView() {
        release(*native_);
        auto& views = allSurfaceViews();
        views.erase(std::remove(views.begin(), views.end(), this), views.end());
    }

    void SurfaceView::destroy() {
        release(*native_);
        SubView::destroy();
    }

    void* SurfaceView::nativeDisplay() const {
        detail::WaylandConnection* connection = detail::WaylandConnection::get();
        return native_->surface != nullptr && connection != nullptr ? connection->display : nullptr;
    }

    void* SurfaceView::nativeSurface() const {
        return native_->surface;
    }

    Size SurfaceView::pixelSize() const {
        return Size(std::max(1.0f, std::round(bounds().width())), std::max(1.0f, std::round(bounds().height())));
    }

    namespace detail {

        void surfaceViewsBeforeCommit(WaylandWindow& window) {
            // A copy: a handler may add or remove views.
            const std::vector<SurfaceView*> views = allSurfaceViews();
            for (SurfaceView* view : views) {
                SurfaceView::Native& n = *view->native();
                WaylandWindow* now = currentWindow(*view);
                if (n.window == &window && now != &window) {
                    release(n);   // moved to another window, or out of this one
                }
                if (now == &window) {
                    place(*view, window);
                }
            }
        }

        void surfaceViewsAfterCommit(WaylandWindow& window) {
            for (SurfaceView* view : allSurfaceViews()) {
                SurfaceView::Native& n = *view->native();
                if (n.window == &window && n.synced) {
                    n.synced = false;
                    if (n.subsurface != nullptr) {
                        wl_subsurface_set_desync(n.subsurface);   // the renderer's frames show as they come again
                    }
                }
            }
        }

        void surfaceViewsWindowGone(WaylandWindow& window) {
            const std::vector<SurfaceView*> views = allSurfaceViews();
            for (SurfaceView* view : views) {
                if (view->native()->window == &window) {
                    release(*view->native());
                }
            }
        }

    }

}
