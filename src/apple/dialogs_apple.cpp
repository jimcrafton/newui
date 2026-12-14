// The Apple half of Dialog. TODO(macport): NSAlert / NSOpenPanel / NSSavePanel on macOS, UIAlertController / UIDocumentPicker on iOS,
// and a modal NSWindow (beginSheetModalForWindow / runModalForWindow) for a Dialog frame. Until then every native dialog reports "cancelled"
// and a Dialog frame can't be created; the portable parts (result, closed state, onClosed, close() before show) are src/dialogs.cpp.
#include "newui/dialogs.h"
#include "../dialogs_platform.h"

namespace newui {

    DialogResult Dialog::showMessageBox(NativeWindowHandle, const std::string&, const std::string&, MessageBoxButtons, MessageBoxIcon, DialogPosition) {
        return DialogResult::Cancel;
    }

    bool Dialog::showOpenFile(NativeWindowHandle, const FileDialogOptions&, std::string&) { return false; }

    bool Dialog::showOpenFileMulti(NativeWindowHandle, const FileDialogOptions&, std::vector<std::string>&) { return false; }

    bool Dialog::showSaveFile(NativeWindowHandle, const FileDialogOptions&, std::string&) { return false; }

    bool Dialog::showBrowseForFolder(NativeWindowHandle, const FileDialogOptions&, std::string&) { return false; }

    bool Dialog::initialize() { return false; }

    bool Dialog::handleMessage(NativeMessage message, NativeWParam wParam, NativeLParam lParam, NativeLResult& outLRESULT) {
        return Frame::handleMessage(message, wParam, lParam, outLRESULT);
    }

    namespace detail {

        void destroyNativeWindow(NativeWindowHandle) {}
        void requestNativeClose(NativeWindowHandle) {}

    }

}
