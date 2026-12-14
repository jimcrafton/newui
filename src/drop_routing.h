#pragma once
// Which View an incoming drag is for and what it is told: shared by COMDropTarget (dragndrop.cpp) and the Mac's NUIRootView,
// which only translate their native drag into a DropOffer/DropPayload. Internal: not installed with the public headers.
#include <functional>
#include <string>
#include <vector>

#include <blend2d/blend2d.h>

#include "newui/geometry.h"

namespace newui {

    class RootView;
    class View;

    namespace detail {

        // What a drag carries. text is null if it has none, else it must outlive the call.
        struct DropOffer {
            bool files = false;
            bool image = false;
            const std::u16string* text = nullptr;
        };

        // Read only at drop time, and only for the kind actually delivered.
        struct DropPayload {
            std::function<bool(std::vector<std::wstring>&)> files;
            std::function<bool(BLImage&)> image;
        };

        // The drag is at clientPt (rootView's coordinates). hoverView is the caller's to keep between calls (null to begin
        // with). True if a drop here would be accepted.
        bool updateDropHover(RootView& rootView, const Point& clientPt, const DropOffer& offer, View*& hoverView);

        // The drag left or was cancelled: fires onDragLeave on hoverView, if any, and clears it.
        void endDropHover(View*& hoverView);

        // Delivers the drop to whichever View accepts it at clientPt. canCopy: the drag's source allows a copy.
        bool performDrop(RootView& rootView, const Point& clientPt, const DropOffer& offer, const DropPayload& payload,
                         bool canCopy, View*& hoverView);

    }

}
