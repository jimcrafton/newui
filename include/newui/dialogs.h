#pragma once

#include <newui/newui.h>
#include <newui/delegate.h>
#include <newui/frame.h>
#include <newui/geometry.h>
#include <newui/rootview.h>

#include <string>
#include <vector>

namespace newui {

    // Shared outcome for both Dialog::close()/showModal() and
    // Dialog::ShowMessageBox() below - a custom Dialog and a native
    // message box both ultimately report "which button did the user
    // pick", so one enum covers both instead of two near-identical ones.
    enum class DialogResult {
        None,  // never closed yet - Dialog::result() before close()/showModal() finishes
        Ok,
        Cancel,
        Yes,
        No,
        Abort,
        Retry,
        Ignore,
    };

    // Where a dialog opens. The default centers it on the window it belongs to; the others are for
    // dialogs that are about something specific (the control you were working in, or where you just
    // clicked). Always kept inside the monitor's work area. Applies to message boxes and to Dialog
    // windows; the native file pickers (IFileDialog) place themselves and ignore it.
    enum class DialogPosition {
        CenterOnRootView,  // the owner window's center (default)
        CenterOnFocus,     // the focused view in the owner window (the owner's center when nothing is focused)
        CenterOnMouse,     // the mouse cursor
    };

    // ------------------------------------------------------------------
    // Simple message-box dialogs - a native, always-modal ::MessageBoxW()
    // with a title, body text, a button set and an icon.
    // ------------------------------------------------------------------

    enum class MessageBoxButtons {
        Ok,
        OkCancel,
        YesNo,
        YesNoCancel,
        RetryCancel,
        AbortRetryIgnore,
    };

    enum class MessageBoxIcon {
        None,
        Information,
        Warning,
        Error,
        Question,
    };

    // ------------------------------------------------------------------
    // Common Item Dialog (IFileDialog) options - native Open/Save/browse-
    // for-folder pickers (Vista and later), shown via Dialog::ShowOpenFile/
    // ShowOpenFileMulti/ShowSaveFile/ShowBrowseForFolder below.
    // ------------------------------------------------------------------

    struct FileDialogFilter {
        std::string name;     // e.g. "Text Files"
        std::string pattern;  // e.g. "*.txt;*.log"
    };

    struct FileDialogOptions {
        std::string title;
        std::string defaultFileName;
        std::string defaultExtension;  // no leading dot, e.g. "txt" - only
                                        // meaningful to ShowSaveFile,
                                        // appended when the user doesn't
                                        // type one of their own
        std::string initialDirectory;  // absolute filesystem path, optional
        std::vector<FileDialogFilter> filters;  // empty = no filtering (all files) -
                                                 // ignored entirely by ShowBrowseForFolder
        std::size_t filter = 0;  // the one of `filters` chosen when a save dialog opens (Windows)
    };

    // A native file dialog that is about to open. A listener that sets `cancelled` keeps it closed: the call then returns false, as when the
    // user cancels. One that fills `answer` keeps it closed too, and the call returns that as what the user chose (the first path, for a
    // dialog of one).
    // @reflect ignore=true
    struct FileDialogRequest {
        enum class Kind { Open, OpenMulti, Save, Folder };

        Kind kind = Kind::Open;
        const FileDialogOptions& options;
        bool cancelled = false;
        std::vector<std::string> answer;
    };

    // ------------------------------------------------------------------
    // Dialog - a top-level window hosting real newui content (via
    // rootView(), same as Frame), shown either non-modally ("floating" -
    // show() returns immediately, the caller's own RunLoop keeps pumping
    // it) or modally (showModal() blocks the caller and disables owner
    // until closed).
    //
    // Subclasses Frame directly (handleMessage() below overrides it) - an
    // earlier version composed a plain Frame member instead, on the belief
    // that Frame's message handling wasn't virtual and so offered no seam
    // for a derived class; that was wrong (handleMessage() already is
    // virtual, and PopupFrame - popupframe.h/.cpp - already overrides it
    // for exactly this same reason: a WM_DESTROY that must not
    // ::PostQuitMessage(0) the way Frame::handleMessage()'s own case does,
    // which is only correct for the application's real top-level window.
    // Every Frame anywhere in this codebase before Dialog *was* that one
    // window, so this went untested until a real Dialog was actually
    // shown+closed while the app kept running - closing it was quitting
    // the whole application. See handleMessage()'s own override for the
    // fix, same shape as PopupFrame's.
    //
    // Lifetime of content: closing tears down only the native window - rootView()'s child
    // SubView tree stays alive (and readable) until the Dialog object itself is destroyed. So
    // reading a child widget's state after showModal() returns, or from an onClosed handler, is
    // safe. (Earlier the tree was freed synchronously inside WM_CLOSE -> WM_DESTROY, before
    // showModal() ever returned - every such read was a use-after-free.)
    //
    // A modal dialog may be a stack value in the function that shows it: never free() it or give it an owner, and keep
    // its state in a plain session object, not in components it owns (they are freed after a subclass's members are gone).
    // A dialog that owns controllers or stays open without blocking is a heap object with an owner.
    //
    // Single-show: once closed, its native window is torn down for good
    // (Frame itself has no way to recreate a destroyed window) - build a
    // new Dialog to show another one. Add content via rootView() any time
    // before or after the first show()/showModal() call (both lazily
    // create the native window the first time they're called), same as
    // Frame's own rootView()/setTitle()/setBounds() work before
    // initialize().
    // ------------------------------------------------------------------

    // @reflect category=dialogs
    class Dialog : public Frame {
    public:
        Dialog();
        ~Dialog() override;

        Dialog(const Dialog&) = delete;
        Dialog& operator=(const Dialog&) = delete;

        // ------------------------------------------------------------------
        // Simple message-box dialog - static, not tied to any particular
        // Dialog instance. Blocks until the user picks a button - native
        // modal loop, same as any Win32 MessageBox (owner, if given, is
        // disabled for the duration and the box is centered over it).
        // Maps the pressed button back from Win32's IDOK/IDCANCEL/... to
        // DialogResult; DialogResult::None if the box couldn't be shown
        // at all.
        // ------------------------------------------------------------------

        static DialogResult showMessageBox(NativeWindowHandle owner, const std::string& text, const std::string& title,
                                            MessageBoxButtons buttons = MessageBoxButtons::Ok,
                                            MessageBoxIcon icon = MessageBoxIcon::None,
                                            DialogPosition position = DialogPosition::CenterOnRootView);

        // Where this dialog opens (showModal()'s owner is the reference; a dialog shown with show() has
        // no owner and keeps its own bounds). Set before showModal().
        // Settable from a dialog's .newui file as "position": "CenterOnRootView" | "CenterOnFocus" | "CenterOnMouse".
        DialogPosition position() const { return position_; }
        void setPosition(DialogPosition position) { position_ = position; }

        // How much bigger a Dialog's window (its bounds) is than its client area: the title bar and borders.
        static Size chromeSize();

        // ------------------------------------------------------------------
        // Native Common Item Dialog (IFileDialog) pickers - static, not
        // tied to any particular Dialog instance. Each call is self-
        // contained: COM is initialized (STA) for the duration if it isn't
        // already on this thread - newui::RunLoop::run() already does that
        // once at startup (see OleInitialize() in runloop.cpp), so on the
        // normal UI thread this is a no-op - and released again before
        // returning. Each returns false if the user cancelled, or the
        // dialog couldn't be shown at all (e.g. COM failure) - outPath/
        // outPaths are left untouched in that case. owner may be nullptr
        // (no owner window).
        // ------------------------------------------------------------------

        static bool showOpenFile(NativeWindowHandle owner, const FileDialogOptions& options, std::string& outPath);
        static bool showOpenFileMulti(NativeWindowHandle owner, const FileDialogOptions& options, std::vector<std::string>& outPaths);
        // outFilter, when given, is set to which of options.filters the user chose. Only Windows' dialog has such a choice: elsewhere it is options.filter.
        static bool showSaveFile(NativeWindowHandle owner, const FileDialogOptions& options, std::string& outPath, std::size_t* outFilter = nullptr);

        // FOS_PICKFOLDERS on an IFileOpenDialog - the modern Common Item
        // Dialog replacement for the old SHBrowseForFolder.
        static bool showBrowseForFolder(NativeWindowHandle owner, const FileDialogOptions& options, std::string& outPath);

        // Fired on the calling thread just before any of the four above opens its dialog, whoever asked for it.
        typedef Delegate<FileDialogRequest> FileDialogDelegate;
        static FileDialogDelegate& onFileDialogOpening();

        virtual bool initialize();


        // Same name as before (Frame's own equivalent is frameHandle()) - kept as the name this
        // class's own callers/tests already use.
        NativeWindowHandle dialogHandle() const {
            return frameHandle();
        }

        typedef Delegate<Dialog> ClosedDelegate;

        // Fires exactly once, right as the dialog's result becomes final -
        // for show() that's whenever something later calls close(); for
        // showModal() it fires before showModal() itself returns.
        ClosedDelegate onClosed;

        // Shows the dialog and returns immediately - the caller's own
        // RunLoop keeps pumping it alongside everything else. Returns
        // false if the native window couldn't be created, or this Dialog
        // was already closed (see class comment - single-show).
        bool show();

        // Shows the dialog, then blocks the caller via
        // Application::instance().runLoop().runModal() - see RunLoop::
        // runModal() for exactly what that means (disables owner,
        // pauses RunLoop::post()/postIdle() processing, requires
        // RunLoop::run() to already be pumping on this same thread) -
        // until close() is called or the user closes the dialog window
        // directly (X button / Alt+F4), which behaves like
        // close(DialogResult::Cancel). Returns DialogResult::Cancel
        // immediately, without showing anything, if the native window
        // couldn't be created or this Dialog was already closed.
        DialogResult showModal(Frame* owner = nullptr);
        DialogResult showModal(View* view);
        DialogResult showModal(NativeWindowHandle hwnd, RunLoop* runLoop=nullptr);

        // Closes the dialog, recording result - the first close() call
        // (whether this explicit call, or the user closing the window
        // directly) wins; later calls are ignored. Safe to call before
        // the dialog has ever been shown (just finalizes result() - no
        // window to tear down).
        void close(DialogResult result = DialogResult::Cancel);

        // DialogResult::None until close() (by either path above) has
        // actually finished.
        DialogResult result() const {
            return result_;
        }

        bool isClosed() const {
            return closed_;
        }

    protected:
        // Overrides Frame::handleMessage()'s own WM_DESTROY case to skip its unconditional
        // ::PostQuitMessage(0) - see this class's own comment above for why. Forwards every other
        // message unchanged.
        bool handleMessage(NativeMessage message, NativeWParam wParam, NativeLParam lParam, NativeLResult& outLRESULT) override;

        // Closing a dialog destroys its window, and its caller still reads its views: an owned Dialog stays until freed.
        bool freesWithWindow() const override { return false; }

    private:
        bool ensureInitialized();

        // The platform's half of the file dialogs.
        static bool nativeOpenFile(NativeWindowHandle owner, const FileDialogOptions& options, std::string& outPath);
        static bool nativeOpenFileMulti(NativeWindowHandle owner, const FileDialogOptions& options, std::vector<std::string>& outPaths);
        static bool nativeSaveFile(NativeWindowHandle owner, const FileDialogOptions& options, std::string& outPath, std::size_t* outFilter);
        static bool nativeBrowseForFolder(NativeWindowHandle owner, const FileDialogOptions& options, std::string& outPath);

        SyncReturn handleFrameClosed(Frame& frame);

        DialogResult result_ = DialogResult::None;
        bool closed_ = false;
        DialogPosition position_ = DialogPosition::CenterOnRootView;
		NativeWindowHandle modalOwner_ = nullptr;  // only valid during showModal() - the owner window disabled for the duration
    };

}
