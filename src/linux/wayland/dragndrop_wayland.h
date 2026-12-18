#pragma once
// Drag and drop on Wayland (dragndrop_wayland.cpp): the drag events clipboard_wayland.cpp's data device passes on, the
// in-app drag that injected input runs, and the plain pieces the tests check.
#include <cstdint>
#include <string>
#include <vector>

#include "newui/dragndrop.h"
#include "newui/geometry.h"

struct wl_data_offer;
struct wl_surface;

namespace newui {
    namespace detail {

        class WaylandWindow;

        // wl_data_device's drag events, over our surfaces (x, y: surface coordinates, logical). offer is null for a drag
        // that carries no data. dragDropped() delivers the drop and finishes the offer; the device destroys it after.
        void dragEntered(std::uint32_t serial, wl_surface* surface, double x, double y, wl_data_offer* offer);
        void dragMoved(double x, double y);
        void dragLeft();
        void dragDropped();

        // A drag started by injected input (automation) has no serial for the compositor, so it runs in the app: the
        // injected moves, release and Escape go here while dragInApp() (connection_wayland.cpp's inject* call these).
        bool dragInApp();
        void dragInAppMoved(WaylandWindow* window, double x, double y);
        void dragInAppReleased();
        void dragInAppCancelled();

        // A window going away: the drag over it no longer is.
        void dragForgetWindow(WaylandWindow* window);

        // The plain parts, for the tests.
        // A VirtualFile's name as a file name: its last path component, "untitled" if that is empty, "." or "..".
        std::wstring dragFileName(const std::wstring& name);
        // A wl_data_device_manager.dnd_action as a DropEffect (Ask and None: None).
        DropEffect dragEffect(std::uint32_t action);
        // What an offer of these types gives a drop target: files (text/uri-list), an image (image/png or another image/*),
        // text (one of the text types; the one to read in textType). A file list is offered alone, as on the Mac.
        struct DragOfferKinds {
            bool files = false, image = false, text = false;
            std::string imageType, textType;
        };
        DragOfferKinds dragOfferKinds(const std::vector<std::string>& types);

    }
}
