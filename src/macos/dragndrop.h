#pragma once
// The NSPasteboard/NSDragging half of drag and drop, for NUIRootView (rootview_macos.mm). Internal.
#import <AppKit/AppKit.h>

#include <string>
#include <vector>

#include "newui/dragndrop.h"
#include "newui/geometry.h"

namespace newui {

    class RootView;
    class View;

    namespace detail {

        // The pasteboard types a RootView registers for.
        NSArray<NSPasteboardType>* draggedTypes();

        // drag is at clientPt. Both return what AppKit is told; hoverView is as for updateDropHover().
        NSDragOperation updateIncomingDrag(RootView& rootView, id<NSDraggingInfo> drag, const Point& clientPt, View*& hoverView);
        bool performIncomingDrop(RootView& rootView, id<NSDraggingInfo> drag, const Point& clientPt, View*& hoverView);

        // What an outgoing drag carries, pictured at the point at (the source view's coordinates): the text, or one file
        // promise per VirtualFile, written only if the destination asks for it.
        NSArray<NSDraggingItem*>* draggingItems(const std::vector<VirtualFile>& files, const std::u16string& text,
                                                bool providingFiles, NSPoint at);

    }

}
