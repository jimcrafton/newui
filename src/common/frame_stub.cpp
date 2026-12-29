// Frame's native half on iOS and headless Linux (macOS: src/macos/frame_macos.mm): there is no native window, so
// initialize() fails and the hooks have nothing to talk to.
#include "newui/frame.h"
#include "../frame_platform.h"
#include "../dialogs_platform.h"

namespace newui {

    namespace detail {

        void setNativeTitle(NativeWindowHandle, const std::string&) {}
        bool nativeClientSize(NativeWindowHandle, Size&) { return false; }
        void setNativeFrameBounds(NativeWindowHandle, const Rect&) {}
        bool nativeIsMaximized(NativeWindowHandle) { return false; }
        void maximizeNative(NativeWindowHandle) {}
        std::string nativeScreenName(NativeWindowHandle) { return std::string(); }
        bool nativeRestoredRect(NativeWindowHandle, Rect&) { return false; }
        void setNativeDarkFrame(NativeWindowHandle, bool) {}

        // dialogs_platform.h: for every kind of frame, not only dialogs.
        void destroyNativeWindow(NativeWindowHandle) {}
        void requestNativeClose(NativeWindowHandle) {}

    }

    bool Frame::initialize() { return false; }

    Rect Frame::windowRect() const { return Rect(); }

    // Nothing delivers native messages here.
    bool Frame::handleMessage(NativeMessage, NativeWParam, NativeLParam, NativeLResult&) { return false; }

}
