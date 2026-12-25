// The Windows half of RunLoop: the message pump (run, runModal, runTillNotified), the thread-message wake-ups and the
// ::SetTimer() primitives behind postDelayed(). Everything platform-independent is in src/runloop.cpp.
#include "newui/runloop.h"
#include "newui/action.h"
#include "newui/keyboard_constants.h"
#include "newui/rootview.h"
#include "newui/uiinputmanager.h"
#include "newui/utils.h"
#include "newui/win32/nativehandles.h"
#include <algorithm>
#include <bitset>

namespace newui {

    namespace {
        // The ::SetTimer() callback: forwards to RunLoop::timerFired() so the public header needs no Win32 types.
        void CALLBACK winTimerProc(HWND /*hwnd*/, UINT /*message*/, UINT_PTR idEvent, DWORD /*dwTime*/) {
            RunLoop::timerFired(static_cast<RunLoop::TimerHandle>(idEvent));
        }
    }

    static_assert(kTaskMessage == WM_APP + 1, "kTaskMessage must equal WM_APP + 1");

    void RunLoop::initPlatform() {}

    size_t RunLoop::currentThreadId() { return static_cast<size_t>(::GetCurrentThreadId()); }

    RunLoop::TimerHandle RunLoop::startTimer(std::chrono::milliseconds interval) {
        return static_cast<TimerHandle>(::SetTimer(nullptr, 0, static_cast<UINT>(interval.count()), &winTimerProc));
    }

    void RunLoop::stopTimer(TimerHandle handle) { ::KillTimer(nullptr, static_cast<UINT_PTR>(handle)); }

    void RunLoop::run() {

        
        HRESULT hr = OleInitialize(NULL);
        if (!SUCCEEDED(hr)) {
            throw std::runtime_error("newui::RunLoop: OleInitialize failed");
        }

        {
            std::lock_guard<std::mutex> lock(mutex_);
            started_ = true;
        }
        startedCv_.notify_all();
		onStart(*this);

        MSG msg;
        BOOL getMessageResult;
		BYTE keyState[256];
		HACCEL hAccelTable = NULL;

        bool done = false;
		bool isIdle = true;

        while (!done ) {
			while (isIdle && (!::PeekMessageW(&msg, NULL, NULL, NULL, PM_NOREMOVE))) {
				idleProcessing();
				if (!hasIdleTasks()) {
					isIdle = false;
				} else {
					// There's still idle work pending (e.g. AnimationManager,
					// or any other permanent postIdle() task - see
					// RunLoop::postIdle()'s doc comment on "never returns
					// true" tasks) but nothing new happened just now -
					// without this wait, this loop spins re-checking
					// PeekMessage as fast as the CPU allows, pegging a full
					// core the entire time any such task is registered,
					// even completely untouched (confirmed live: an idle
					// newui app showing ~5% CPU in Task Manager - see
					// HANDOFF.md). MsgWaitForMultipleObjects blocks for at
					// most 1ms (in practice however long the system's timer
					// resolution actually grants, typically ~15ms - still
					// far more than enough headroom for 30-60fps idle work)
					// but wakes immediately if a real message arrives, so
					// this doesn't add latency to normal message handling.
					::MsgWaitForMultipleObjects(0, nullptr, FALSE, 1, QS_ALLINPUT);
				}
			}

			do {
				bool doTranslateAndDispatch = true;

				if (GetMessageW(&msg, NULL, 0, 0)) {
					switch (msg.message) {

						case kTaskMessage: {
							drainTasks();
							doTranslateAndDispatch = false;
						}
						break;

						case WM_KEYDOWN:  case WM_SYSKEYDOWN: {

							KeyboardEventInfo keyData = {};
							translateKeyEventInfo(newui::win32::toNativeHandle(msg.hwnd), msg.message, msg.wParam, msg.lParam, keyData);

							int  keyCharVal = 0;
							int eventType = keUndefined;

							// keyData.keyMask is already newui's own kmShift/
							// kmCtrl/kmAlt bits (translateKeyEventInfo()
							// builds it straight from GetAsyncKeyState(), not
							// a raw Win32 MK_* mask) - do NOT re-run it
							// through translateKeyMask(), which expects the
							// mouse-message MK_CONTROL/MK_SHIFT encoding
							// instead. Doing so corrupts it: kmCtrl (0x4)
							// collides with MK_SHIFT (0x4), so a real Ctrl
							// press gets reported as Shift while Ctrl itself
							// never registers - see the identical fix/comment
							// on RootView::handleMessage()'s own WM_KEYDOWN
							// case (rootview.cpp), which hit this same bug
							// first; this call site (the hotkey matching, just
							// below) still had it.
							auto keyMask = static_cast<std::uint32_t>(keyData.keyMask);

							keyData.VKeyCode = translateVirtualKey(msg.wParam, 0);

							RootView* target = nullptr;
							for (HWND window = msg.hwnd; window != nullptr && target == nullptr; window = ::GetParent(window)) {
								target = RootView::fromWindow(newui::win32::toNativeHandle(window));   // a native control's key belongs to the root view it sits in
							}
							if (dispatchHotkey(target, static_cast<std::uint32_t>(keyData.VKeyCode), keyMask)) {
								doTranslateAndDispatch = false;
							}
						}
						break;
					}
					if (doTranslateAndDispatch) {
						if (!TranslateAcceleratorW(msg.hwnd, hAccelTable, &msg)) {
							TranslateMessage(&msg);
							DispatchMessageW(&msg);
						}
					}
				}
				else {
					// GetMessageW() returns FALSE (0) only when it
					// retrieves WM_QUIT - this is the only place that
					// ever happens (msg.message can never actually equal
					// WM_QUIT past this point - see onEnding's own doc
					// comment), so it's where onEnding fires. canQuit
					// lets a subscriber veto ending the loop; the WM_QUIT
					// itself is already consumed - there's no way to put
					// it back on the queue - so "vetoing" just means
					// keep pumping as if nothing happened, not that the
					// quit request is retried later.
					bool canQuit = true;
					onEnding(*this, canQuit);
					if (!canQuit) {
						continue;
					}
					done = true;
					break;
				}

				bool isIdleMessage = ((msg.message != WM_PAINT) && (msg.message != 0x0118));
				if (isIdleMessage) {
					if ((msg.message == WM_MOUSEMOVE) || (msg.message == WM_NCMOUSEMOVE)) {
						//check the prev mouse pt;
					}
				}

				if (isIdleMessage) {
					isIdle = true;
				}

			} while (::PeekMessageW(&msg, NULL, NULL, NULL, PM_NOREMOVE) );
        }


        OleUninitialize();

        // Any postDelayed() timers still outstanding at this point belong
        // to this thread's message queue, which is about to stop being
        // pumped - kill them explicitly rather than leaving them to fire
        // WM_TIMER messages nobody will ever process again.
        for (auto& entry : timerTasks_) {
            ::KillTimer(nullptr, entry.first);
        }
        timerTasks_.clear();
        

		onEnd(*this);

        {
            std::lock_guard<std::mutex> lock(mutex_);
            started_ = false;
        }
    }

    void RunLoop::postTaskMsg() const
    {
        ::PostThreadMessageW(threadId_, kTaskMessage, 0, 0);
    }

    void RunLoop::postQuitMsg() const
    {
        ::PostThreadMessageW(threadId_, WM_QUIT, 0, 0);
    }

    bool RunLoop::runModal(NativeWindowHandle modalNative, NativeWindowHandle ownerNative, std::function<bool()> isDone)
    {
        checkCalledFromLoopThread("runModal");

        HWND modalHandle = newui::win32::toHWND(modalNative);
        HWND ownerHandle = newui::win32::toHWND(ownerNative);

        onModalStart(*this);

        HWND hwndTrueRoot = nullptr;
        if (ownerHandle != nullptr) {

            
            if (::GetCapture() != NULL)
            {
                ::ReleaseCapture();
            }

            //find root windows for app
            hwndTrueRoot = GetAncestor(ownerHandle, GA_ROOT);
            if (hwndTrueRoot != ::GetDesktopWindow()) {
                ::EnableWindow(hwndTrueRoot, FALSE);
            }
        }

        
        ShowWindow(modalHandle, SW_SHOWNORMAL);
        UpdateWindow(modalHandle);
        SetFocus(modalHandle);

        bool quitSeen = false;
        MSG msg;
        bool isIdle = true;
        while (!isDone()) {
            // Real, live-diagnosed bug: this loop used to go straight to a blocking GetMessageW()
            // with no way for a postIdle() task to ever run - and every real repaint funnels
            // through exactly that (View::redraw()/RootView::markDirty() -> scheduleRepaint() ->
            // RunLoop::current().postIdle(...), see rootview.cpp) - so a click that correctly
            // updated a control's own state (confirmed live: SegmentedControl::selectedIndex_
            // really did change) never got drawn, since the modal dialog's own message loop was
            // the one running at the time and never gave that deferred task a turn. GetMessageW()
            // itself has no "queue's empty" signal to hook into (unlike PeekMessage) - this same
            // "poll with PeekMessage, run idle work while the queue is empty" shape RunLoop::run()
            // already uses (above) is what actually creates that opportunity.
            while (isIdle && !::PeekMessageW(&msg, nullptr, 0, 0, PM_NOREMOVE)) {
                idleProcessing();
                if (!hasIdleTasks()) {
                    isIdle = false;
                } else {
                    // Same reasoning as run()'s own identical wait above - without this, an
                    // idle-but-not-done modal loop (e.g. AnimationManager still registered) would
                    // spin re-checking PeekMessage as fast as the CPU allows.
                    ::MsgWaitForMultipleObjects(0, nullptr, FALSE, 1, QS_ALLINPUT);
                }
            }

            BOOL got = ::GetMessageW(&msg, nullptr, 0, 0);
            isIdle = true;  // a real message just arrived - give idle work another turn next pass
            if (got == 0 || got == -1) {
                // WM_QUIT reached this thread (or GetMessage itself
                // failed) - stop waiting rather than swallow it; re-post
                // so the outer run() still sees WM_QUIT once this call
                // returns and unwinds back to it.
                if (got == 0) {
                    ::PostQuitMessage(static_cast<int>(msg.wParam));
                }
                quitSeen = true;
                break;
            }

            bool doTranslateAndDispatch = true;

            if (modalHandle != nullptr) {
                if (msg.hwnd == modalHandle && msg.message == WM_CLOSE) {
                    bool canClose = true;
                    onModalEnding(*this, canClose);
                    if (!canClose) {
                        // Swallow it - never reaches modalHandle's own
                        // WndProc, so it doesn't actually close.
                        doTranslateAndDispatch = false;
                    }
                }
                else if (msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE
                         && ::GetAncestor(msg.hwnd, GA_ROOT) == modalHandle) {
                    // Escape arrives targeting whichever control actually
                    // has keyboard focus, not necessarily modalHandle
                    // itself - e.g. a Dialog's RootView is a child window
                    // that grabs focus on its own (see
                    // RootView::initialize()'s SetFocus() call), so msg.hwnd
                    // here is that child, never the top-level frame. Walk
                    // up to the owning top-level window before comparing,
                    // so this still fires regardless of which of
                    // modalHandle's descendants currently has focus.
                    //
                    // Translate Escape into the same close request a
                    // native titlebar X click sends, so the WM_CLOSE
                    // handling above - veto included - is the one and
                    // only place that decides whether a close request
                    // actually goes through, for either trigger, instead
                    // of firing onModalEnding twice with two different
                    // ways to answer it.
                    //
                    // The window's own views get the key first, though: a focused
                    // control that uses Escape, or a Cancel button (Control::
                    // isCancelControl()), takes it instead of the close request.
                    std::uint32_t keyMask = 0;
                    if (::GetKeyState(VK_CONTROL) < 0) keyMask |= kmCtrl;
                    if (::GetKeyState(VK_MENU) < 0) keyMask |= kmAlt;
                    if (::GetKeyState(VK_SHIFT) < 0) keyMask |= kmShift;
                    RootView* target = RootView::fromWindow(newui::win32::toNativeHandle(msg.hwnd));
                    if (target == nullptr || !UIInputManager::instance().routeDialogKeyDown(*target, keyMask, 0, 1, vkEscape)) {
                        ::PostMessageW(modalHandle, WM_CLOSE, 0, 0);
                    }
                    doTranslateAndDispatch = false;
                }
            }

            if (doTranslateAndDispatch) {
                ::TranslateMessage(&msg);
                ::DispatchMessageW(&msg);
            }
        }

        if (ownerHandle != nullptr) {

            if (hwndTrueRoot != ::GetDesktopWindow()) {
                //::EnableWindow(hwndTrueRoot, FALSE);

                ::EnableWindow(hwndTrueRoot, TRUE);
                ::SetForegroundWindow(hwndTrueRoot);
                ::SetFocus(hwndTrueRoot);

            }

            
        }

        onModalEnd(*this);

        return !quitSeen;
    }

    void RunLoop::runTillNotified(std::condition_variable& cv, std::mutex& mtx)
    {
        for (;;)
        {
            std::unique_lock<std::mutex> lock(mtx);
            auto waitMs = std::chrono::steady_clock::now() + std::chrono::milliseconds(100);
            auto success = cv.wait_until(lock, waitMs);


            if (success == std::cv_status::no_timeout)
            {
                return;
            }

            MSG msg;
            while (::PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE))
            {
                ::TranslateMessage(&msg);
                ::DispatchMessageW(&msg);
            }
        }
    }
}
