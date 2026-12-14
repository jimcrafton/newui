// The Apple half of Application. TODO(macport): NSApplication setup (activation policy, the main menu, delegate), and driving the main
// thread's event pump from RunLoop::run(); on iOS UIApplicationMain. Until then there is no native window, so Frame::initialize() fails and
// run() reports that.
#include "newui/application.h"
#include "newui/themedata.h"
#include "../application_platform.h"

namespace newui {

    namespace detail {

        void startPlatform(const std::string&, NativeInstanceHandle& instanceHandle, NativeWindowHandle& dummyWindowHandle) {
            instanceHandle = nullptr;
            dummyWindowHandle = nullptr;

            // Same first-paint behaviour as Windows: the theme data for the current Light/Dark mode, if the app ships any.
            ThemeData::instance().reloadForCurrentMode();
        }

        void stopPlatform() {}

        void destroyDummyWindow(NativeWindowHandle) {}

    }

}
