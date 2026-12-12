#include "../controllers_platform.h"
#include "newui/win32/nativehandles.h"

namespace newui {

    namespace detail {

        NativeWindowHandle activeNativeWindow() {
            return newui::win32::toNativeHandle(::GetActiveWindow());
        }

        void postQuit(int exitCode) {
            ::PostQuitMessage(exitCode);
        }

    }

}
