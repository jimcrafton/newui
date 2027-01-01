#include "newui/dialogs.h"
#include "dialogs_platform.h"

#include "newui/application.h"
#include "newui/rootview.h"
#include "newui/subview.h"
#include "newui/runloop.h"
#include "newui/utils.h"

#include <optional>

namespace newui {

Dialog::Dialog() {
    // Frame::onClosed explicitly (not onClosed - Dialog::onClosed above shadows Frame's own
    // member of that name, same type-erased-by-name shadowing any derived class gets when it
    // declares a member with the same name as one already in its base; here that's deliberate,
    // since Dialog::onClosed's own richer DialogResult-flavored meaning is what external callers
    // should get from a plain dialog.onClosed).
    Frame::onClosed.add(this, &Dialog::handleFrameClosed);
}

Dialog::~Dialog() {
    // Frame::~Frame() throws if a live window still exists with its rootView_ not yet torn down
    // (see frame.cpp) - close()/the user closing the window normally already does this via
    // WM_CLOSE -> WM_DESTROY, but if this Dialog is destroyed while still open (show()'d and
    // never closed), force the window down synchronously here first so Frame::~Frame() - which
    // runs right after this destructor's own body finishes, same as it always did as a base class
    // now instead of a member - never sees a live rootView_ next to a live frameHandle_. A Dialog
    // that was never shown at all needs no such help: frameHandle_ is still null, and
    // Frame::~Frame() itself already knows a never-created window has nothing to tear down.
    if (frameHandle() != nullptr) {
        detail::destroyNativeWindow(frameHandle());
    }
}

bool Dialog::ensureInitialized() {
    if (closed_) {
        return false;  // single-show - see class comment in dialogs.h
    }
    if (frameHandle() != nullptr) {
        return true;
    }
    return initialize();
}

SyncReturn Dialog::handleFrameClosed(Frame&) {
    if (result_ == DialogResult::None) {
        // The window closed some other way than Dialog::close() (native X
        // button / Alt+F4/System menu Close) - treat that the same as an
        // explicit Cancel.
        result_ = DialogResult::Cancel;
    }
    closed_ = true;
    onClosed(*this);
    return SyncReturn::Handled;
}

Dialog::FileDialogDelegate& Dialog::onFileDialogOpening() {
    static FileDialogDelegate opening;
    return opening;
}

namespace {

// What a listener decided instead of the dialog: false when it was cancelled, true with paths when it was answered. Nothing: it opens.
std::optional<bool> decided(FileDialogRequest::Kind kind, const FileDialogOptions& options, std::vector<std::string>& paths) {
    FileDialogRequest request{kind, options};
    Dialog::onFileDialogOpening()(request);
    if (request.cancelled) {
        return false;
    }
    if (request.answer.empty()) {
        return std::nullopt;
    }
    paths = request.answer;
    return true;
}

std::optional<bool> decided(FileDialogRequest::Kind kind, const FileDialogOptions& options, std::string& path) {
    std::vector<std::string> paths;
    const std::optional<bool> result = decided(kind, options, paths);
    if (!paths.empty()) {
        path = paths.front();
    }
    return result;
}

}

bool Dialog::showOpenFile(NativeWindowHandle owner, const FileDialogOptions& options, std::string& outPath) {
    const std::optional<bool> done = decided(FileDialogRequest::Kind::Open, options, outPath);
    return done ? *done : nativeOpenFile(owner, options, outPath);
}

bool Dialog::showOpenFileMulti(NativeWindowHandle owner, const FileDialogOptions& options, std::vector<std::string>& outPaths) {
    const std::optional<bool> done = decided(FileDialogRequest::Kind::OpenMulti, options, outPaths);
    return done ? *done : nativeOpenFileMulti(owner, options, outPaths);
}

bool Dialog::showSaveFile(NativeWindowHandle owner, const FileDialogOptions& options, std::string& outPath, std::size_t* outFilter) {
    const std::optional<bool> done = decided(FileDialogRequest::Kind::Save, options, outPath);
    if (done && *done && outFilter != nullptr) {
        *outFilter = options.filter;
    }
    return done ? *done : nativeSaveFile(owner, options, outPath, outFilter);
}

bool Dialog::showBrowseForFolder(NativeWindowHandle owner, const FileDialogOptions& options, std::string& outPath) {
    const std::optional<bool> done = decided(FileDialogRequest::Kind::Folder, options, outPath);
    return done ? *done : nativeBrowseForFolder(owner, options, outPath);
}

bool Dialog::show() {
    return ensureInitialized();
}

DialogResult Dialog::showModal(Frame* owner) {
    NativeWindowHandle ownerHandle = (owner != nullptr) ? owner->frameHandle() : nullptr;
    
	return showModal(ownerHandle);
}


DialogResult Dialog::showModal(View* view)
{
    return showModal(view->rootView()->windowHandle());
}


DialogResult Dialog::showModal(NativeWindowHandle hwnd, RunLoop* runLoop) {

	modalOwner_ = hwnd;

    if (!ensureInitialized()) {
        return DialogResult::Cancel;
    }


    RunLoop* loopToUse = runLoop ? runLoop : &RunLoop::current();


    if (!*loopToUse) {
        throw std::runtime_error("newui::Dialog::showModal: no RunLoop is running on this thread");
    }


    bool completedNormally = loopToUse->runModal(
        frameHandle(), hwnd, [this]() { return closed_; });

    if (!completedNormally) {
        // runModal() gave up because WM_QUIT reached this thread (the app
        // itself is shutting down), not because closed_ actually became
        // true - nothing else is going to close this dialog now, so
        // finalize it here instead of leaving isClosed()/result() stuck
        // mid-flight.
        if (result_ == DialogResult::None) {
            result_ = DialogResult::Cancel;
        }
        closed_ = true;
    }

    return result_;
}

void Dialog::close(DialogResult result) {
    if (result_ != DialogResult::None) {
        return;  // first close() (or the user closing the window) already won
    }
    result_ = result;
    if (frameHandle() != nullptr) {
        // Async on purpose - lets this run from inside a handler that's
        // itself on the frame's message-dispatch call stack (e.g. a
        // button's onClicked) without reentering DestroyWindow from
        // there. Funnels through the exact same WM_CLOSE path a native X
        // click takes, so handleFrameClosed() above is the single place
        // that actually finalizes things.
        detail::requestNativeClose(frameHandle());
    } else {
        closed_ = true;
        onClosed(*this);
    }
}

}
