#pragma once

#include <newui/delegate.h>
#include <newui/toolframe.h>

namespace newui {

    // The tool window a floating panel lives in. While the user drags it by its caption it reports where the pointer is, and where it
    // let go, so the owner can dock the panel back when the pointer is over its dock. A resize from the edge fires nothing.
    // @reflect ignore=true
    class PanelFrame : public ToolFrame {
    public:
        // Screen coordinates of the pointer.
        Delegate<PanelFrame, const Point&> onMoving;
        Delegate<PanelFrame, const Point&> onMoveEnded;

    protected:
        bool handleMessage(NativeMessage message, NativeWParam wParam, NativeLParam lParam, NativeLResult& outLRESULT) override;

    private:
        bool moved_ = false;
    };

}
