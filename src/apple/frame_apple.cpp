// The Apple half of Frame: there is no native window yet, so initialize() fails and the hooks have nothing to talk to.
// TODO(macport): one NSWindow (macOS) / UIWindow (iOS) per Frame, with the RootView's native view as its content view.
#include "newui/frame.h"
#include "../frame_platform.h"

namespace newui {

    namespace detail {

        void setNativeTitle(NativeWindowHandle, const std::string&) {}
        bool nativeClientSize(NativeWindowHandle, Size&) { return false; }

    }

    bool Frame::initialize() { return false; }

    Rect Frame::windowRect() const { return Rect(); }

    // Nothing delivers native messages on Apple; events come in through the native view instead.
    bool Frame::handleMessage(NativeMessage, NativeWParam, NativeLParam, NativeLResult&) { return false; }

}
