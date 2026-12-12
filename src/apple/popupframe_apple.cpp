// iOS placeholder for PopupFrame (macOS: src/macos/popupframe_macos.mm).
// TODO(macport): UIKit presentation.
#include "newui/popupframe.h"

namespace newui {

    PopupFrame::PopupFrame() {
    }

    PopupFrame::~PopupFrame() {
        removeOutsideClickHook();
    }

    bool PopupFrame::initialize(NativeWindowHandle owner) {
        owner_ = owner;
        return false;
    }

    void PopupFrame::moveTo(const Rect& screenBounds) {
        setBounds(screenBounds);
    }

    void PopupFrame::show() {
    }

    void PopupFrame::hide() {
    }

    bool PopupFrame::isVisible() const {
        return false;
    }

    void PopupFrame::installOutsideClickHook() {
    }

    void PopupFrame::removeOutsideClickHook() {
        mouseHook_ = nullptr;
    }

    NativeLResult PopupFrame::MouseHookProc(int, NativeWParam, NativeLParam) {
        return 0;
    }

    bool PopupFrame::handleMessage(NativeMessage message, NativeWParam wParam, NativeLParam lParam, NativeLResult& outLRESULT) {
        return Frame::handleMessage(message, wParam, lParam, outLRESULT);
    }

}
