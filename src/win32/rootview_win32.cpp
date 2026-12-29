// The Windows half of RootView: the child window (class registration, WndProc, creation/teardown), the message-to-event translation
// (handleMessage), pen input, the COM drop target, and the hooks declared in rootview_platform.h. Everything else is src/rootview.cpp.
#include "newui/rootview.h"
#include "newui/application.h"
#include "newui/clipboardmgr.h"
#include "newui/dragndrop.h"
#include "newui/win32/dragndrop_com.h"
#include "newui/frame.h"
#include "newui/mouse_constants.h"
#include "newui/subview.h"
#include "newui/uiinputmanager.h"
#include "newui/utils.h"
#include "newui/keyboard_constants.h"
#include "newui/uicolormanager.h"
#include "newui/viewstyle.h"
#include "newui/win32/themedstyles.h"
#include "newui/win32/geometryconv.h"
#include "newui/win32/nativehandles.h"
#include "newui/reflection.h"
#include "../rootview_platform.h"
#include "textinput_win32.h"

#include <cmath>

namespace {

	// True if candidate is subtreeRoot itself, or a descendant of it -
	// walks candidate's own parent() chain upward (each SubView's parent_
	// is set correctly at every depth by SubView::addChild()/
	// RootView::addChild(), regardless of nesting - see subview.h) until
	// it either reaches subtreeRoot (true) or the chain runs out at
	// something that isn't a SubView, i.e. the RootView itself (false).
	// Used by RootView::notifySubViewRemoved() to decide whether a
	// removed subtree carries away this RootView's hovered/captured/
	// focused pointer with it.

}

namespace {

	// A view in a window that never activates (a popup list beside the text being typed into) leaves the keyboard focus
	// where it is: creating it or clicking it must not take the keys from the window the user is typing in.
	bool takesFocus(HWND view) {
		HWND top = ::GetAncestor(view, GA_ROOT);
		return top == nullptr || (::GetWindowLongPtrW(top, GWL_EXSTYLE) & WS_EX_NOACTIVATE) == 0;
	}

}

namespace newui {

	namespace {
		// What RootView::comDropTarget_ points at (see rootview.h): keeps the COM object alive while registered.
		struct DropTargetRegistration {
			Microsoft::WRL::ComPtr<COMDropTarget> target;
		};
	}

	namespace detail {

		void applyNativeBounds(NativeWindowHandle window, const Rect& bounds) {
			::SetWindowPos(newui::win32::toHWND(window), NULL,
				(int)bounds.left(),
				(int)bounds.top(),
				(int)bounds.size().width,
				(int)bounds.size().height,
				SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_NOZORDER);
		}

		void flushNativePaint(NativeWindowHandle window) {
			::UpdateWindow(newui::win32::toHWND(window));
		}

		void applyCursor(const Cursor& cursor) {
			::SetCursor(win32::toHCURSOR(cursor.handle()));
		}

		void startNativeDrag(NativeWindowHandle window, std::vector<VirtualFile>& files, const std::u16string& text,
		                     bool providingFiles, const Point& windowPt, std::function<void(DropEffect)> done) {
			// DoDragDrop() (inside StartDragOperation()/StartVirtualFileDrag()) does its own mouse tracking/capture internally -
			// release the RootView's own Win32 capture first rather than leaving two independent capture holders active at once.
			// (The view's capturedSubView_ is left as-is: DoDragDrop() consumes the terminating button-up directly, so it never
			// sees a matching mouseUp() - a known, harmless rough edge.)
			::ReleaseCapture();
			POINT ptClient{ static_cast<LONG>(windowPt.x), static_cast<LONG>(windowPt.y) };

			DWORD rawEffect = DROPEFFECT_NONE;
			if (providingFiles) {
				StartVirtualFileDrag(newui::win32::toHWND(window), std::move(files), ptClient, DROPEFFECT_COPY, &rawEffect);
			}
			else {
				StartDragOperation(newui::win32::toHWND(window), text, ptClient, DROPEFFECT_COPY, &rawEffect);
			}
			done(toDropEffect(rawEffect));
		}

		void debugOutput(const char* message) {
			::OutputDebugStringW(utf8ToWide(message).c_str());
		}

	}

	bool RootView::penMessage(NativeMessage message, const PenState& state)
	{
		std::uint32_t keys = 0;
		if (::GetKeyState(VK_SHIFT) < 0) {
			keys |= MK_SHIFT;
		}
		if (::GetKeyState(VK_CONTROL) < 0) {
			keys |= MK_CONTROL;
		}
		if (message == WM_POINTERDOWN) {
			directPen_ = false;   // the previous contact's end never arrived
		}
		if (directPen_) {
			if (message == WM_POINTERUPDATE && state.inContact) {
				directPenPoint_ = state.position;
				directPenTap_ = directPenTap_ && withinTapSlop(directPenPressPoint_, state.position);
				mouseMove(state.position, mbmLeftButton, translateKeyMask(keys));
				return true;
			}
			// An update with the tip lifted means the up was missed: it ends the contact too, or the mouse stays ignored.
			if (message == WM_POINTERUP || message == WM_POINTERUPDATE || message == WM_POINTERCAPTURECHANGED) {
				directPen_ = false;
				if (directPenTap_ && message == WM_POINTERUP && withinTapSlop(directPenPressPoint_, state.position)) {
					lastTapTarget_ = directPenTarget_;
					lastTapPoint_ = directPenPressPoint_;
					lastTapSeconds_ = directPenPressSeconds_;
				}
				mouseUp(message == WM_POINTERCAPTURECHANGED ? directPenPoint_ : state.position, mbmLeftButton, translateKeyMask(keys));
				return true;
			}
			return false;
		}
		if (message != WM_POINTERDOWN || !state.inContact || state.barrel || state.eraser) {
			return false;
		}
		Point localPt;
		SubView* target = resolveInteractiveHit(state.position, localPt);
		if (target == nullptr || !target->takesPenDirectly(localPt)) {
			return false;
		}
		// DoDragDrop() does not work with a pen whose pointer messages are handled.
		const DropSource* source = target->dragSource();
		if (source != nullptr && (!source->onProvideFiles.empty() || !source->onProvideText.empty())) {
			return false;
		}
		const double now = state.timeSeconds > 0.0 ? state.timeSeconds : performanceNowSeconds();
		const bool secondTap = lastTapTarget_ == target && now - lastTapSeconds_ <= ::GetDoubleClickTime() / 1000.0
			&& withinTapSlop(lastTapPoint_, state.position);
		lastTapTarget_ = nullptr;
		directPen_ = true;
		directPenPoint_ = state.position;
		directPenPressPoint_ = state.position;
		directPenPressSeconds_ = now;
		directPenTarget_ = target;
		directPenTap_ = !secondTap;
		if (secondTap) {
			mouseDblClick(state.position, mbmLeftButton, translateKeyMask(keys));
		} else {
			mouseDown(state.position, mbmLeftButton, translateKeyMask(keys));
		}
		// As for a mouse press: the handler may have closed this window, which must then not take the focus.
		if (viewHandle_ != nullptr && ::IsWindowVisible(newui::win32::toHWND(viewHandle_)) && takesFocus(newui::win32::toHWND(viewHandle_))) {
			::SetFocus(newui::win32::toHWND(viewHandle_));
		}
		return true;
	}

	bool RootView::isViewSystemKey(NativeWParam virtualKey)
	{
		switch (virtualKey) {
			case VK_RETURN: case VK_UP: case VK_DOWN: case VK_LEFT: case VK_RIGHT:
			case VK_HOME: case VK_END: case VK_PRIOR: case VK_NEXT: case VK_INSERT: case VK_DELETE: case VK_BACK:
				return true;
			default:
				return virtualKey >= VK_F1 && virtualKey <= VK_F24 && virtualKey != VK_F4 && virtualKey != VK_F10;
		}
	}

	bool RootView::withinTapSlop(const Point& a, const Point& b) const
	{
		// Wider than the mouse's double-click rectangle: a pen tip does not land twice on the same pixels.
		const float slop = 16.0f * displayMetrics_.dpiScale();
		return std::abs(a.x - b.x) <= slop && std::abs(a.y - b.y) <= slop;
	}

	bool RootView::updatePenState(NativeWParam wParam)
	{
		const UINT32 pointerId = GET_POINTERID_WPARAM(wParam);
		POINTER_INPUT_TYPE type = PT_POINTER;
		POINTER_PEN_INFO penInfo = {};
		if (!::GetPointerType(pointerId, &type) || type != PT_PEN || !::GetPointerPenInfo(pointerId, &penInfo)) {
			if (type != PT_PEN) {
				penState_ = PenState();
			}
			return false;
		}

		POINT client = penInfo.pointerInfo.ptPixelLocation;
		::ScreenToClient(newui::win32::toHWND(viewHandle_), &client);

		PenInfo info;
		info.pointerFlags = penInfo.pointerInfo.pointerFlags;
		info.penFlags = penInfo.penFlags;
		info.penMask = penInfo.penMask;
		info.pressure = penInfo.pressure;
		info.rotation = penInfo.rotation;
		info.tiltX = penInfo.tiltX;
		info.tiltY = penInfo.tiltY;
		info.performanceCount = static_cast<unsigned long long>(penInfo.pointerInfo.PerformanceCount);
		penState_ = penStateFrom(info, Point(float(client.x), float(client.y)));
		return true;
	}

	bool RootView::handleMessage(NativeMessage message, NativeWParam wParam, NativeLParam lParam, NativeLResult& outLRESULT)
	{
		bool result = false;
		outLRESULT = 0;
		// A copy: what an input method types may free this view.
		const std::shared_ptr<detail::Win32TextInput> textInput = textInput_;
		if (textInput != nullptr && textInput->handleMessage(message, wParam, lParam, outLRESULT)) {
			return true;
		}
		switch (message) {
			case WM_CREATE: {
				viewCreated();
				result = true;
			}
			break;

			case WM_DESTROY: {
				textInput_.reset();
				result = false;
			}
			break;

			case WM_SIZE: {
				// Only for a standalone RootView (no Frame) - Windows
				// delivers this directly when something else (e.g. a VSIX
				// host, or this RootView's own setBounds() below via its
				// ::SetWindowPos() call - WM_SIZE is dispatched synchronously,
				// reentrantly, before that call even returns) resizes this
				// RootView's own real HWND, and nothing external does that
				// C++-side setBounds() call for it the way
				// Frame::updateViewBounds() does in the Frame-owned case.
				// Explicitly gated on parentFrame_ rather than relying on
				// setBounds()'s own "bounds == bounds_" early-out to make a
				// Frame-owned call here harmless - Frame is already the one
				// true owner of this RootView's bounds in that case, and
				// this stays a deliberate no-op (falls through to
				// DefWindowProcW) rather than a second, merely-redundant
				// path to the same result.
				//
				// bounds_.pos() here, not a hardcoded Point(0,0) - WM_SIZE's
				// lParam only ever carries the new client size, never a
				// position, so this has to reuse whatever position bounds_
				// already holds rather than inventing one. That happens to
				// already equal (0,0) for the one pre-existing standalone
				// use case (a RootView hosted as a WS_CHILD inside a VSIX
				// host's own window, always at that parent's origin), so
				// this is a no-op change there - but a WS_POPUP standalone
				// RootView (PopupTool, popuptool.h) has real *screen*
				// coordinates in bounds_, and a hardcoded Point(0,0) here
				// would silently snap it to the screen's top-left corner on
				// every resize (via the reentrant path above) instead of
				// leaving its position alone.
				if (nullptr == parentFrame_) {
					Size sz(LOWORD(lParam), HIWORD(lParam));
					setBounds(Rect(bounds_.pos(), sz));
					result = true;
				}
			}
			break;

			case WM_DPICHANGED: {
				// Only ever actually fires for a genuinely top-level RootView
				// (PopupTool, via its own WS_POPUP preCreateHints()) - Windows
				// never delivers this to a WS_CHILD window, which is what
				// this RootView's own viewHwnd_ is for every other case (see
				// refreshDisplayMetrics()'s own doc comment for who handles
				// those instead). Harmless dead code otherwise.
				refreshDisplayMetrics();

				// lParam points at Windows' own suggested new window rect for
				// the new DPI - applying it keeps the window from visually
				// jumping mid-drag across a DPI boundary (the documented
				// WM_DPICHANGED handling pattern).
				const RECT* suggested = reinterpret_cast<const RECT*>(lParam);
				if (suggested != nullptr) {
					::SetWindowPos(newui::win32::toHWND(viewHandle_), nullptr,
						suggested->left, suggested->top,
						suggested->right - suggested->left, suggested->bottom - suggested->top,
						SWP_NOZORDER | SWP_NOACTIVATE);
				}

				result = true;
			}
			break;

			case WM_PAINT: {

				//this checks if we truly have work to do,
				//if non zero return then returns with no painting
				if (!GetUpdateRect(newui::win32::toHWND(viewHandle_), NULL, FALSE)) {
					outLRESULT = 0;
					result = true;
					return result;
				}

				PAINTSTRUCT ps;
				HDC hdc = ::BeginPaint(newui::win32::toHWND(viewHandle_), &ps);

				newui::Rect paintRect = win32::fromRECT(ps.rcPaint);

				surface_->paint(newui::win32::toNativeDC(hdc), paintRect);
				::EndPaint(newui::win32::toHWND(viewHandle_), &ps);
				result = true;
			}
			break;

			case WM_SHOWWINDOW: {
				if (wParam == FALSE) {
					directPen_ = false;   // a window hidden under the pen may never hear it lift
				}
				result = false;
			}
			break;

			case WM_ERASEBKGND: {
				// surface_->paint() (WM_PAINT above) always covers
				// the whole client area from the surface's buffer - a separate erase
				// first just flashes the window class's own background brush
				// before that real paint overwrites it, causing visible
				// flicker on every resize/redraw.
				outLRESULT = 1;
				result = true;
			}
			break;

			case WM_POINTERENTER: case WM_POINTERUPDATE: case WM_POINTERDOWN: case WM_POINTERUP: case WM_POINTERLEAVE: {
				// Unless a view takes the pen directly (penMessage), left unhandled on purpose: the default procedure
				// turns a pen's pointer messages into the mouse messages the rest of this handler already routes.
				result = updatePenState(wParam) && penMessage(message, penState_);
			}
			break;

			case WM_POINTERCAPTURECHANGED: {
				POINTER_INPUT_TYPE type = PT_POINTER;
				if (::GetPointerType(GET_POINTERID_WPARAM(wParam), &type) && type == PT_PEN) {
					penMessage(message, penState_);
				}
				result = false;
			}
			break;

			// The side buttons (XBUTTON1 back, XBUTTON2 forward) go to View::onNavigateButton on the press (a quick
			// second press comes as a double-click: a press as well), never to mouseDown(). Handled, the messages
			// return TRUE, as they must; the release does nothing (it isn't passed on either, so no WM_APPCOMMAND).
			case WM_XBUTTONDOWN: case WM_XBUTTONDBLCLK: {
				Point pt(static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam)));
				const std::uint32_t button = GET_XBUTTON_WPARAM(wParam) == XBUTTON1 ? mbmBackButton : mbmForwardButton;
				navigateButton(pt, button, translateKeyMask(GET_KEYSTATE_WPARAM(wParam)));
				outLRESULT = TRUE;
				result = true;
			}
			break;

			case WM_XBUTTONUP: {
				outLRESULT = TRUE;
				result = true;
			}
			break;

			case WM_LBUTTONDOWN: case WM_MBUTTONDOWN: case WM_RBUTTONDOWN: {
				// Signed: a captured drag that leaves the window above or to the left reports negative coordinates.
				Point pt(static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam)));
				auto btnMask = translateButtonMask(wParam);
				auto keyMask = translateKeyMask(wParam);
				

				/*
				Scrollable* scrollable = msg->control_->getScrollable();
				if (NULL != scrollable) {
					pt.x_ += scrollable->getHorizontalPosition();
					pt.y_ += scrollable->getVerticalPosition();
				}
				*/

				mouseDown(pt, btnMask, keyMask);

				// mouseDown() above may have synchronously torn this
				// window down (a target's own onMouseDown handler closing
				// a popup RootView it was hosted in, e.g. DropDownList
				// dismissing its PopupFrame's popup on a row click,
				// controls.cpp) - if so, this window is already hidden by
				// the time control returns here, and stealing OS focus/
				// capture onto it now would silently pull real keyboard
				// input into a window nothing can see anymore, undoing
				// whatever the nested handler had already refocused
				// instead (confirmed live: exactly this, reported as "the
				// dropdown control loses focus" after selecting a popup
				// row - DropDownList::closePopup()'s own refocus onto the
				// main window ran *before* this tail code, which then
				// unconditionally overwrote it right back onto the
				// popup's own now-hidden HWND).
				if (::IsWindowVisible(newui::win32::toHWND(viewHandle_))) {
					if (pressTakesFocus_ && takesFocus(newui::win32::toHWND(viewHandle_))) {
						::SetFocus(newui::win32::toHWND(viewHandle_));
					}
					// Keeps delivering WM_MOUSEMOVE/WM_*BUTTONUP to this
					// window even once the cursor leaves it - needed so
					// capturedSubView_ (set by mouseDown() above) keeps
					// receiving mouseMove()/mouseUp() for the rest of a
					// drag that goes outside the window's bounds. Released
					// on the matching button-up below (or via
					// WM_CAPTURECHANGED if something else steals it first).
					// Not when the button is already up: a handler that ran a modal loop (a context menu) had its
					// button-up eaten, and capturing now would swallow the next click anywhere else.
					const int button = message == WM_LBUTTONDOWN ? VK_LBUTTON : (message == WM_MBUTTONDOWN ? VK_MBUTTON : VK_RBUTTON);
					if ((::GetKeyState(button) & 0x8000) != 0) {
						::SetCapture(newui::win32::toHWND(viewHandle_));
					} else {
						capturedSubView_ = nullptr;
					}
				}
				result = true;
			}
			break;

			case WM_LBUTTONUP: case WM_MBUTTONUP: case WM_RBUTTONUP: {
				Point pt(static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam)));

				

				/*
				Scrollable* scrollable = msg->control_->getScrollable();
				if (NULL != scrollable) {
					pt.x_ += scrollable->getHorizontalPosition();
					pt.y_ += scrollable->getVerticalPosition();
				}
				*/

				WPARAM tmpWParam = wParam;
				switch (message) {
					case WM_LBUTTONUP: {
						tmpWParam |= MK_LBUTTON;
					}
					break;
					case WM_MBUTTONUP: {
						tmpWParam |= MK_MBUTTON;
					}
					break;

					case WM_RBUTTONUP: {
						tmpWParam |= MK_RBUTTON;
					}
					break;
				}

				auto btnMask = translateButtonMask(tmpWParam);
				auto keyMask = translateKeyMask(tmpWParam);

				mouseUp(pt, btnMask, keyMask);
				// Matches the SetCapture() in WM_LBUTTONDOWN/WM_MBUTTONDOWN/
				// WM_RBUTTONDOWN - releases capture once mouseUp() above
				// has already cleared capturedSubView_. Safe to call even
				// if this window doesn't currently hold capture (e.g. a
				// button-up with no matching prior button-down).
				::ReleaseCapture();
				result = true;
			}
			break;

			case WM_MOUSEMOVE: {
				if (directPen_) {
					// Windows still sends mouse moves while the pen is taken directly, with a cursor position left
					// behind at the press: passing them on would drag the stroke back to its start.
					result = true;
					break;
				}

				Point pt(static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam)));

				auto btnMask = translateButtonMask(wParam);
				auto keyMask = translateKeyMask(wParam);

				if (false == mouseEnteredControl_) {

					TRACKMOUSEEVENT trackmouseEvent = { 0,0,0,0 };
					trackmouseEvent.cbSize = sizeof(trackmouseEvent);
					trackmouseEvent.dwFlags = TME_LEAVE;
					trackmouseEvent.hwndTrack = newui::win32::toHWND(viewHandle_);
					trackmouseEvent.dwHoverTime = HOVER_DEFAULT;

					if (_TrackMouseEvent(&trackmouseEvent)) {
						//event->setType(Control::MOUSE_ENTERED);
						//peerControl_->handleEvent(event);

						//event->setType(Control::MOUSE_MOVE);
						mouseEntered(pt);
					}
				}

				mouseEnteredControl_ = true;

				mouseMove(pt, btnMask, keyMask);
				result = true;
			}
			break;

			case WM_MOUSEWHEEL:
			{
				// Unlike the other mouse messages, lParam here is in *screen* coordinates (and signed - a
				// second monitor to the left/above gives negatives): convert, or the hit test only lands
				// right when this window happens to sit at the screen's origin.
				POINT screenPt = { static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam)) };
				::ScreenToClient(newui::win32::toHWND(viewHandle_), &screenPt);
				Point pt(static_cast<float>(screenPt.x), static_cast<float>(screenPt.y));
				auto btnMask = translateButtonMask(wParam);
				auto keyMask = translateKeyMask(wParam);
				short mouseDelta = (short)HIWORD(wParam);   // wheel rotation
				mouseWheel(pt, mouseDelta, btnMask, keyMask);
				result = true;
			}
			break;

			case WM_MOUSEHWHEEL:
			{
				POINT screenPt = { static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam)) };
				::ScreenToClient(newui::win32::toHWND(viewHandle_), &screenPt);
				Point pt(static_cast<float>(screenPt.x), static_cast<float>(screenPt.y));
				// Positive is a tilt to the right here, toward the left in mouseScroll().
				const float sideways = -static_cast<float>(static_cast<short>(HIWORD(wParam)));
				mouseScroll(pt, Point(sideways, 0.0f), false, 0.0f);
				result = true;
			}
			break;

			case WM_MOUSELEAVE: {
				POINT pt = { 0,0 };
				::GetCursorPos(&pt);
				ScreenToClient(newui::win32::toHWND(viewHandle_), &pt);

				Point pt2(pt.x, pt.y);
				
				/*
				* Scrollable* scrollable = msg->control_->getScrollable();
				if (NULL != scrollable) {
					pt2.x_ += scrollable->getHorizontalPosition();
					pt2.y_ += scrollable->getVerticalPosition();
				}
				*/

				auto btnMask = translateButtonMask(0);
				auto keyMask = translateKeyMask(0);
				
				mouseEnteredControl_ = false;   // the next move asks for WM_MOUSELEAVE again: it comes once per asking
				mouseLeft(pt2, btnMask, keyMask);
				result = true;
			}
			break;

			case WM_LBUTTONDBLCLK: case WM_MBUTTONDBLCLK: case WM_RBUTTONDBLCLK: {

				Point pt(static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam)));
				/*
				Scrollable* scrollable = msg->control_->getScrollable();
				if (NULL != scrollable) {
					pt.x_ += scrollable->getHorizontalPosition();
					pt.y_ += scrollable->getVerticalPosition();
				}
				*/
				auto btnMask = translateButtonMask(wParam);
				auto keyMask = translateKeyMask(wParam);

				mouseDblClick(pt, btnMask, keyMask);
				// See the WM_LBUTTONDOWN/etc. comment - mouseDblClick()
				// re-establishes capturedSubView_ the same way mouseDown()
				// does, since Windows sends WM_LBUTTONDBLCLK instead of a
				// second WM_LBUTTONDOWN, so the Win32-level capture needs
				// re-establishing here too.
				::SetCapture(newui::win32::toHWND(viewHandle_));
				result = true;
			}
			break;

			case WM_CAPTURECHANGED: {
				// Something else (a system drag operation, another
				// window, ...) took over mouse capture out from under us -
				// capturedSubView_ would no longer receive real
				// WM_MOUSEMOVE/WM_*BUTTONUP messages to route, so drop it
				// rather than have it linger stale until some unrelated
				// future click happens to overwrite it.
				capturedSubView_ = nullptr;
				result = true;
			}
			break;

			case WM_CHAR: case WM_KEYDOWN: case WM_KEYUP: {

				KeyboardEventInfo keyData = {};
				translateKeyEventInfo(newui::win32::toHWND(viewHandle_), message, wParam, lParam, keyData);

				int  keyCharVal = 0;
				int eventType = keUndefined;

				// keyData.keyMask is already newui's own kmShift/kmCtrl/
				// kmAlt bits (translateKeyEventInfo() builds it straight
				// from GetAsyncKeyState(), not a raw Win32 MK_* mask) - do
				// NOT re-run it through translateKeyMask(), which expects
				// the mouse-message MK_CONTROL/MK_SHIFT encoding instead.
				// Doing so used to corrupt it: kmCtrl (0x4) collides with
				// MK_SHIFT (0x4), so a real Ctrl press got reported as
				// Shift while Ctrl itself never registered (only Alt
				// happened to still work, since translateKeyMask()
				// re-queries VK_MENU directly rather than trusting its own
				// argument for that bit).
				auto keyMask = static_cast<std::uint32_t>(keyData.keyMask);

				switch (message) {
					case WM_CHAR: {
						//eventType = Control::KEYBOARD_PRESSED;
						eventType = keKeyPress;
						keyCharVal = (int)wParam;
						if (keyCharVal >= 0x80) {
							// The scan code of an injected character is not a key's, and could read as Tab.
							keyData.VKeyCode = vkUndefined;
						} else if (isgraph(keyCharVal)) {
							keyData.VKeyCode = translateCharToVKCode(keyCharVal);
						}
					}
					break;

					case WM_KEYDOWN: {
						keyCharVal = keyData.character;
						eventType = keKeyDown;

						keyData.VKeyCode = translateVirtualKey(wParam,0);
					}
					break;

					case WM_KEYUP: {
						eventType = keKeyUp;
						
						keyCharVal = keyData.character;
						keyData.VKeyCode = translateVirtualKey(wParam, 0);
					}
					break;
				}


				keyEvent(eventType, keyMask, keyCharVal, keyData.repeatCount, keyData.VKeyCode);
				result = true;
			}
			break;


			case WM_SYSKEYDOWN: {
				if (!isViewSystemKey(wParam)) {
					break;   // Windows' own: menus, Alt+Space, Alt+F4
				}
				KeyboardEventInfo keyData = {};
				translateKeyEventInfo(viewHandle_, message, wParam, lParam, keyData);
				keyData.VKeyCode = translateVirtualKey(wParam, 0);
				swallowSysChar_ = true;
				keyEvent(keKeyDown, static_cast<std::uint32_t>(keyData.keyMask), keyData.character, keyData.repeatCount, keyData.VKeyCode);
				// Not marked handled: Windows still sees a key went down with Alt, so releasing Alt
				// doesn't open the menu bar. Its only other reaction, a beep, comes from WM_SYSCHAR.
			}
			break;

			case WM_SYSCHAR: {
				if (swallowSysChar_) {
					swallowSysChar_ = false;
					result = true;
				}
			}
			break;


			case WM_SETFOCUS: {
				gotFocus();
				result = true;
			}
			break;

			case WM_KILLFOCUS: {
				lostFocus();
				result = true;
			}
			break;

			case WM_RENDERFORMAT: {
				// No OpenClipboard()/CloseClipboard() here - this
				// message's own documented contract is that the
				// clipboard is already open and owned by this window
				// for its duration. See ClipboardManager::
				// setDelayedRenderer()/handleRenderFormat().
				ClipboardManager::handleRenderFormat(static_cast<UINT>(wParam));
				result = true;
			}
			break;

			case WM_RENDERALLFORMATS: {
				// Fired just before this window (the clipboard owner)
				// is destroyed - unlike WM_RENDERFORMAT, this one does
				// need its own OpenClipboard()/CloseClipboard(), which
				// ClipboardManager::handleRenderAllFormats() does
				// internally.
				ClipboardManager::handleRenderAllFormats(viewHandle_);
				result = true;
			}
			break;

			default: {
				result = false; // Message not handled
			}				
			break;
		}

		return result;
	}

	RootView* RootView::fromWindow(NativeWindowHandle handle)
	{
		HWND hwnd = newui::win32::toHWND(handle);
		if (hwnd == nullptr || !::IsWindow(hwnd) || ::GetWindowLongPtrW(hwnd, GWLP_WNDPROC) != reinterpret_cast<LONG_PTR>(&RootView::WndProc)) {
			return nullptr;
		}
		return reinterpret_cast<RootView*>(::GetWindowLongPtrW(hwnd, GWLP_USERDATA));
	}

	NativeLResult RootView::WndProc(NativeWindowHandle hWndHandle, NativeMessage message, NativeWParam wParam, NativeLParam lParam)
	{
		HWND hWnd = newui::win32::toHWND(hWndHandle);
		RootView* thisPtr = nullptr;
		if (message == WM_NCCREATE) {
			// Extract the 'this' pointer from CREATESTRUCT passed via CreateWindowEx
			auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
			thisPtr = reinterpret_cast<RootView*>(cs->lpCreateParams);
			// Associate the pointer with the HWND for future messages
			::SetWindowLongPtrW(hWnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(thisPtr));

			// Save the handle inside the object
			thisPtr->viewHandle_ = newui::win32::toNativeHandle(hWnd);
			thisPtr->surface_->setWindow(hWnd);
		}
		else {
			thisPtr = reinterpret_cast<RootView*>(::GetWindowLongPtrW(hWnd, GWLP_USERDATA));
		}

		if (thisPtr) {
			LRESULT lres = 0;
			bool handled = false;
			const std::shared_ptr<bool> alive = thisPtr->aliveFlag_;
			{
				FrameDispatchScope dispatching(thisPtr->parentFrame_);
				handled = thisPtr->handleMessage(message, wParam, lParam, lres);
				if (*alive && thisPtr->textInput_ != nullptr) {
					thisPtr->textInput_->update();
				}
			}
			if (!handled) {
				return DefWindowProcW(hWnd, message, wParam, lParam);
			}
			else {
				return lres;
			}
		}


		return 0;
	}

#define SIMPLE_VIEW	 WS_CHILD | WS_CLIPSIBLINGS | WS_CLIPCHILDREN | WS_OVERLAPPED

	bool RootView::initialize()
	{
		bool result = true;

		HWND parent = newui::win32::toHWND(parentFrame_ ? parentFrame_->frameHandle() : externalParentHandle_);
		HINSTANCE hinst = newui::win32::toHINSTANCE(parentFrame_ ? Application::instance().instanceHandle() : externalInstanceHandle_);

		if (nullptr == parent) {
			return false;
		}

		if (name_.empty()) {
			return false;
		}


		

		WNDCLASSEXW wcex;
		const std::wstring className = L"View" + utf8ToWide(name_);
		wcex.cbSize = sizeof(wcex);

		wcex.style = CS_HREDRAW | CS_VREDRAW | CS_DBLCLKS;
		wcex.lpfnWndProc = reinterpret_cast<WNDPROC>(&RootView::WndProc);
		wcex.cbClsExtra = 0;
		wcex.cbWndExtra = 0;
		wcex.hInstance = hinst;
		wcex.hIcon = NULL;
		wcex.hCursor = NULL;//LoadCursor(NULL, IDC_ARROW);
		wcex.hbrBackground = (HBRUSH)(COLOR_HIGHLIGHT+1);
		wcex.lpszMenuName = NULL;
		wcex.lpszClassName = className.c_str();
		wcex.hIconSm = NULL;


		size_t wndClassFlags = wcex.style;
		size_t windowStyleFlags = SIMPLE_VIEW;
		size_t windowExStyleFlags = 0;
		preCreateHints(wndClassFlags, windowStyleFlags, windowExStyleFlags);
		wcex.style = static_cast<UINT>(wndClassFlags);

		RegisterClassExW(&wcex);

		auto hwnd = ::CreateWindowExW( static_cast<DWORD>(windowExStyleFlags), className.c_str(), L"",
						windowStyleFlags,
						bounds_.left(),
						bounds_.top(),
						bounds_.size().width,
						bounds_.size().height,
						parent,
						NULL,
						hinst,
						this
					);


		if (!hwnd) {
			result = false;
			return result;
		}

		//frameHandle_ was set in WndProc during WM_NCCREATE, so we can check it here
		//should be the same as hwnd returned from CreateWindowExW
		if (hwnd != newui::win32::toHWND(this->viewHandle_)) {
			result = false;
			return result;
		}

		resizeImageBuffer((int)bounds_.size().width, (int)bounds_.size().height);

		postCreate();

		::ShowWindow(newui::win32::toHWND(viewHandle_), SW_SHOW);
		if (takesFocus(newui::win32::toHWND(viewHandle_))) {
			::SetFocus(newui::win32::toHWND(viewHandle_));
		}

		return View::initialize();
	}

	void RootView::viewCreated()
	{
		refreshDisplayMetrics();
		textInput_ = std::make_shared<detail::Win32TextInput>(*this, newui::win32::toHWND(viewHandle_));

		onCreated(*this);

		// Every window gets exactly one real IDropTarget, registered
		// automatically - see comDropTarget_'s own comment (rootview.h).
		// RegisterDragDrop() needs OLE initialized on this thread -
		// RunLoop::run() does that, but only once it actually starts
		// (Application::run() calls Frame::initialize() - which is what
		// gets here via WM_CREATE - before runLoop_.run() even begins, so
		// this genuinely fires first). OleInitialize() is reference-
		// counted per thread, so calling it again here is safe/idempotent
		// even once RunLoop::run() goes on to make its own call - matched
		// by OleUninitialize() in destroy() below. Both OleInitialize()
		// and RegisterDragDrop() can fail gracefully (a still-not-fatal
		// stance - same as CoCreateInstance failures throughout
		// dragndrop.cpp) - comDropTarget_ just stays null either way.
		if (SUCCEEDED(::OleInitialize(nullptr))) {
			auto registration = std::make_shared<DropTargetRegistration>();
			registration->target = Microsoft::WRL::Make<COMDropTarget>(*this);
			if (FAILED(::RegisterDragDrop(newui::win32::toHWND(viewHandle_), registration->target.Get()))) {
				::OleUninitialize();
			} else {
				comDropTarget_ = registration;
			}
		}
	}

	void RootView::releaseWindow() {
		if (nullptr != newui::win32::toHWND(viewHandle_)) {
			if (comDropTarget_) {
				::RevokeDragDrop(newui::win32::toHWND(viewHandle_));
				comDropTarget_.reset();
				::OleUninitialize();
			}
			DestroyWindow(newui::win32::toHWND(viewHandle_));
			viewHandle_ = nullptr;
			surface_->setWindow(nullptr);
		}
	}

}
