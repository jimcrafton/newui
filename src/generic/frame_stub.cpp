// Frame's native half on iOS and headless Linux (macOS: src/macos/frame_macos.mm): there is no native window, so
// initialize() fails and the hooks have nothing to talk to.
#include "newui/frame.h"
#include "../frame_platform.h"

namespace newui {

    namespace detail {

        void setNativeTitle(NativeWindowHandle, const std::string&) {}
        bool nativeClientSize(NativeWindowHandle, Size&) { return false; }

    }

    bool Frame::initialize() { return false; }

    // Nothing delivers native messages on Apple; events come in through the native view instead.
    bool Frame::handleMessage(NativeMessage, NativeWParam, NativeLParam, NativeLResult&) { return false; }

}
