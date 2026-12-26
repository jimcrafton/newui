#pragma once
// The few places where shared rootview.cpp has to touch the native window system. Implemented in src/win32/rootview_win32.cpp and
// src/common/rootview_stub.cpp, and src/macos (the same arrangement as fontmanager_platform.h). Internal: not installed with the public headers.
#include <functional>
#include <string>
#include <vector>

#include "newui/dragndrop.h"
#include "newui/geometry.h"
#include "newui/platform.h"

namespace newui {

    class Cursor;
    class View;

    namespace detail {

        // Moves/resizes the native window that hosts a RootView (Windows: SetWindowPos on the child window).
        void applyNativeBounds(NativeWindowHandle window, const Rect& bounds);

        // Puts what was painted but is still waiting to be shown on the screen (Windows: UpdateWindow).
        void flushNativePaint(NativeWindowHandle window);

        // Makes cursor the one the pointer shows right now.
        void applyCursor(const Cursor& cursor);

        // Starts a drag-and-drop operation out of window. Files take priority over text (providingFiles). windowPt is in the
        // window's own coordinates. done gets what the drop target did with it, exactly once: before this returns on Windows
        // (which blocks until the drag ends), later on the Mac.
        void startNativeDrag(NativeWindowHandle window, std::vector<VirtualFile>& files, const std::u16string& text,
                             bool providingFiles, const Point& windowPt, std::function<void(DropEffect)> done);

        // A diagnostic line for the platform's debugger channel (Windows: OutputDebugString), beyond stderr.
        void debugOutput(const char* message);

    }

}
