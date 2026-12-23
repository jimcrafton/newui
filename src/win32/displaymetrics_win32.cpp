// DisplayMetrics::forWindow(): needs the window's DPI.
#include "newui/displayunit.h"

#include "newui/win32/nativehandles.h"

namespace newui {

    DisplayMetrics DisplayMetrics::forWindow(NativeWindowHandle handle) {
        HWND hwnd = newui::win32::toHWND(handle);
        unsigned dpi = kBaselineDpi;
        if (hwnd != nullptr) {
            UINT hwndDpi = ::GetDpiForWindow(hwnd);
            if (hwndDpi != 0) {
                dpi = hwndDpi;
            }
        }
        return forDpi(dpi);
    }

}
