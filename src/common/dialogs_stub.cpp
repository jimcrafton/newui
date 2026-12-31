// Dialog's native half on iOS and headless Linux (macOS: src/macos/dialogs_macos.mm; Wayland:
// src/linux/wayland/dialogs_wayland.cpp). Every native dialog reports "cancelled" and a Dialog frame can't be created;
// the portable parts (result, closed state, onClosed, close() before show) are src/dialogs.cpp.
#include "newui/dialogs.h"
#include "../dialogs_platform.h"

namespace newui {

    DialogResult Dialog::showMessageBox(NativeWindowHandle, const std::string&, const std::string&, MessageBoxButtons, MessageBoxIcon, DialogPosition) {
        return DialogResult::Cancel;
    }

    bool Dialog::nativeOpenFile(NativeWindowHandle, const FileDialogOptions&, std::string&) { return false; }

    bool Dialog::nativeOpenFileMulti(NativeWindowHandle, const FileDialogOptions&, std::vector<std::string>&) { return false; }

    bool Dialog::nativeSaveFile(NativeWindowHandle, const FileDialogOptions&, std::string&, std::size_t*) { return false; }

    bool Dialog::nativeBrowseForFolder(NativeWindowHandle, const FileDialogOptions&, std::string&) { return false; }

    Size Dialog::chromeSize() { return Size(); }

    bool Dialog::initialize() { return false; }

    bool Dialog::handleMessage(NativeMessage message, NativeWParam wParam, NativeLParam lParam, NativeLResult& outLRESULT) {
        return Frame::handleMessage(message, wParam, lParam, outLRESULT);
    }

    // detail::destroyNativeWindow()/requestNativeClose() (dialogs_platform.h) act on any frame's window: they are with
    // the frame, in frame_stub.cpp (Wayland: src/linux/wayland/frame_wayland.cpp).

}
