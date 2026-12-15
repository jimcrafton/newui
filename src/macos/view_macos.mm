// View's screen <-> local point conversions, which need the hosting window.
#include "newui/view.h"
#include "newui/rootview.h"
#include "coordinates.h"

namespace newui {

    namespace {

        NSView* hostView(const View& view) {
            const RootView* root = view.rootView();
            return root != nullptr ? (__bridge NSView*)root->windowHandle() : nil;
        }

    }

    Point View::localToScreen(const Point& localPt) const {
        Point rootPt = localToRoot(localPt);
        NSView* host = hostView(*this);
        if (host == nil || host.window == nil) {
            return rootPt;
        }
        const CGFloat scale = detail::scaleOf(host.window);
        NSPoint inWindow = [host convertPoint:NSMakePoint(rootPt.x / scale, rootPt.y / scale) toView:nil];
        NSPoint onScreen = [host.window convertPointToScreen:inWindow];
        return Point(float(onScreen.x * scale), float((detail::primaryScreenHeight() - onScreen.y) * scale));
    }

    Point View::screenToLocal(const Point& screenPt) const {
        NSView* host = hostView(*this);
        Point rootPt = screenPt;
        if (host != nil && host.window != nil) {
            const CGFloat scale = detail::scaleOf(host.window);
            NSPoint onScreen = NSMakePoint(screenPt.x / scale, detail::primaryScreenHeight() - screenPt.y / scale);
            NSPoint local = [host convertPoint:[host.window convertPointFromScreen:onScreen] fromView:nil];
            rootPt = Point(float(local.x * scale), float(local.y * scale));
        }
        return rootToLocal(rootPt);
    }

}
