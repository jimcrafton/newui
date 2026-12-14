// ToolFrame (top-level tool window, non-activating by default) on iOS and headless Linux (macOS:
// src/macos/toolframe_macos.mm): never shows.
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
