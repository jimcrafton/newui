// Windows half of uiinputmanager_platform.h.
#include "../uiinputmanager_platform.h"
#include "newui/win32/winheaders.h"
#include "newui/win32/nativehandles.h"

#include <cmath>

namespace newui {

    namespace detail {

        NativeWindowHandle topLevelWindowOf(NativeWindowHandle window) {
            if (window == nullptr) {
                return nullptr;
            }
            HWND top = ::GetAncestor(win32::toHWND(window), GA_ROOT);
            return top != nullptr ? win32::toNativeHandle(top) : window;
        }

        NativeWindowHandle ownerWindowOf(NativeWindowHandle topLevel) {
            if (topLevel == nullptr) {
                return nullptr;
            }
            return win32::toNativeHandle(::GetWindow(win32::toHWND(topLevel), GW_OWNER));
        }

        // Windows counts ShowCursor calls; UIInputManager keeps them balanced.
        void hidePointer() {
            ::ShowCursor(FALSE);
        }

        void showPointer() {
            ::ShowCursor(TRUE);
        }

        bool pointerScreenPosition(Point& screen) {
            POINT pt{};
            if (::GetCursorPos(&pt) == FALSE) {
                return false;
            }
            screen = Point(float(pt.x), float(pt.y));
            return true;
        }

        bool setPointerScreenPosition(const Point& screen) {
            return ::SetCursorPos(int(std::lround(screen.x)), int(std::lround(screen.y))) != FALSE;
        }

    }

}
