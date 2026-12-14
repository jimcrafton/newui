// Apple placeholder for ToolFrame (top-level tool window, non-activating by default).
// TODO: NSPanel (nonactivating, floating) / UIKit equivalent.
#include "newui/toolframe.h"

namespace newui {

    ToolFrame::ToolFrame() {
    }

    ToolFrame::~ToolFrame() {
    }

    bool ToolFrame::initialize(NativeWindowHandle owner) {
        owner_ = owner;
        return false;
    }

    void ToolFrame::setActivatesOnClick(bool activates) {
        activatesOnClick_ = activates;
    }

    void ToolFrame::moveTo(const Rect& screenBounds) {
        setBounds(screenBounds);
    }

    void ToolFrame::show() {
    }

    void ToolFrame::hide() {
    }

    bool ToolFrame::isVisible() const {
        return false;
    }

    bool ToolFrame::handleMessage(NativeMessage message, NativeWParam wParam, NativeLParam lParam, NativeLResult& outLRESULT) {
        return Frame::handleMessage(message, wParam, lParam, outLRESULT);
    }

}
