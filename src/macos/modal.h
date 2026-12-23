#pragma once
// The AppKit side of RunLoop::runModal() (dialogs_macos.mm): registered by application_macos.mm in mainloop.h's table.
#include "newui/platform.h"

namespace newui::detail {

    void* beginModalWindow(NativeWindowHandle modal, NativeWindowHandle owner);
    void pumpModalWindow(void* session, bool idlePending);  // waits for at most a moment
    void endModalWindow(void* session);

}
