#include <newui/panelframe.h>

#include <newui/win32/winheaders.h>

namespace newui {

    bool PanelFrame::handleMessage(NativeMessage message, NativeWParam wParam, NativeLParam lParam, NativeLResult& outLRESULT) {
        const bool handled = ToolFrame::handleMessage(message, wParam, lParam, outLRESULT);
        if (message == WM_MOVING || message == WM_EXITSIZEMOVE) {
            POINT cursor = {};
            ::GetCursorPos(&cursor);
            const Point at(float(cursor.x), float(cursor.y));
            if (message == WM_MOVING) {
                moved_ = true;
                onMoving(*this, at);
            } else if (moved_) {
                moved_ = false;
                onMoveEnded(*this, at);
            }
        }
        return handled;
    }

}
