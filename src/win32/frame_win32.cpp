// The Windows half of Frame: the top-level window (class registration, WndProc, creation) and the message handling. Everything else
// is src/frame.cpp.
#include "newui/frame.h"
#include "newui/win32/nativehandles.h"
#include "newui/win32/geometryconv.h"
#include <algorithm>
#include <iostream>
#include "newui/application.h"
#include "newui/menus.h"
#include "newui/win32/menus_win32.h"
#include "newui/themedata.h"
#include "newui/uicolormanager.h"
#include "../frame_platform.h"
#include "newui/utils.h"

#include <dwmapi.h>

namespace newui {

namespace detail {

	void setNativeTitle(NativeWindowHandle window, const std::string& title) {
		HWND hwnd = newui::win32::toHWND(window);
		if (::IsWindow(hwnd)) {
			::SetWindowTextW(hwnd, utf8ToWide(title).c_str());
		}
	}

	void setNativeDarkFrame(NativeWindowHandle window, bool dark) {
		const BOOL on = dark ? TRUE : FALSE;
		::DwmSetWindowAttribute(newui::win32::toHWND(window), DWMWA_USE_IMMERSIVE_DARK_MODE, &on, sizeof(on));
	}

	bool nativeClientSize(NativeWindowHandle window, Size& out) {
		RECT clientRect = {};
		if (!::GetClientRect(newui::win32::toHWND(window), &clientRect)) {
			return false;
		}
		out = Size(clientRect.right - clientRect.left, clientRect.bottom - clientRect.top);
		return true;
	}

	void setNativeFrameBounds(NativeWindowHandle window, const Rect& bounds) {
		HWND hwnd = newui::win32::toHWND(window);
		if (::IsWindow(hwnd)) {
			// The outer rect, as CreateWindowExW() is given it; WM_SIZE then reports the new client size.
			::SetWindowPos(hwnd, nullptr, int(bounds.left()), int(bounds.top()), int(bounds.size().width),
				int(bounds.size().height), SWP_NOZORDER | SWP_NOACTIVATE);
		}
	}

	namespace {
		bool placementOf(NativeWindowHandle window, WINDOWPLACEMENT& placement) {
			placement = {};
			placement.length = sizeof(placement);
			return ::GetWindowPlacement(newui::win32::toHWND(window), &placement) != FALSE;
		}
	}

	bool nativeIsMaximized(NativeWindowHandle window) {
		WINDOWPLACEMENT placement;
		return placementOf(window, placement) && (placement.showCmd == SW_SHOWMAXIMIZED ||
			(placement.showCmd == SW_SHOWMINIMIZED && (placement.flags & WPF_RESTORETOMAXIMIZED) != 0));
	}

	void maximizeNative(NativeWindowHandle window) {
		::ShowWindow(newui::win32::toHWND(window), SW_MAXIMIZE);
	}

	std::string nativeScreenName(NativeWindowHandle window) {
		MONITORINFOEXW info = {};
		info.cbSize = sizeof(info);
		HMONITOR monitor = ::MonitorFromWindow(newui::win32::toHWND(window), MONITOR_DEFAULTTONEAREST);
		return ::GetMonitorInfoW(monitor, &info) ? wideToUtf8(info.szDevice) : std::string();
	}

	bool nativeRestoredRect(NativeWindowHandle window, Rect& out) {
		WINDOWPLACEMENT placement;
		if (!placementOf(window, placement) || placement.showCmd == SW_SHOWNORMAL) {
			return false;
		}
		// The normal rectangle is in workspace coordinates, relative to the primary work area.
		RECT work = {};
		::SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
		RECT rect = placement.rcNormalPosition;
		::OffsetRect(&rect, work.left, work.top);
		out = newui::win32::fromRECT(rect);
		return true;
	}

}

Rect Frame::windowRect() const
{
	RECT rect{};
	if (frameHandle_ == nullptr || !::GetWindowRect(newui::win32::toHWND(frameHandle_), &rect)) {
		return Rect();
	}
	return newui::win32::fromRECT(rect);
}

#define FRAME_WINDOW			WS_OVERLAPPEDWINDOW

Frame* Frame::fromHandle(NativeWindowHandle handle)
{
	// Only a window running Frame::WndProc keeps a Frame* in GWLP_USERDATA; other windows use it for their own data.
	HWND window = newui::win32::toHWND(handle);
	if (window == nullptr || ::GetWindowLongPtrW(window, GWLP_WNDPROC) != reinterpret_cast<LONG_PTR>(&Frame::WndProc)) {
		return nullptr;
	}
	return reinterpret_cast<Frame*>(::GetWindowLongPtrW(window, GWLP_USERDATA));
}

NativeLResult Frame::WndProc(NativeWindowHandle hWndHandle, NativeMessage message, NativeWParam wParam, NativeLParam lParam)
{
	HWND hWnd = newui::win32::toHWND(hWndHandle);
	Frame* thisPtr = nullptr;
	if (message == WM_NCCREATE) {
		// Extract the 'this' pointer from CREATESTRUCT passed via CreateWindowEx
		auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
		thisPtr = reinterpret_cast<Frame*>(cs->lpCreateParams);
		// Associate the pointer with the HWND for future messages
		::SetWindowLongPtrW(hWnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(thisPtr));

		// Save the handle inside the object
		thisPtr->frameHandle_ = newui::win32::toNativeHandle(hWnd);
		detail::setNativeDarkFrame(thisPtr->frameHandle_, UIColorManager::isDarkMode());
	}
	else {
		thisPtr = reinterpret_cast<Frame*>(::GetWindowLongPtrW(hWnd, GWLP_USERDATA));
	}

	if (thisPtr) {
		if (message == WM_DESTROY) {
			thisPtr->windowGoing_ = true;
		}

		LRESULT lres = 0;
		bool handled = false;
		{
			FrameDispatchScope dispatching(thisPtr);
			handled = thisPtr->handleMessage(message, wParam, lParam, lres);
		}

		if (message == WM_DESTROY) {
			if (thisPtr->owner() != nullptr && !thisPtr->isBeingFreed() && thisPtr->freesWithWindow()) {
				thisPtr->freeAfterWindowGone();
			}
		}
		else if (message == WM_NCDESTROY) {
			// The last message: the handle is dead from here on.
			thisPtr->frameHandle_ = nullptr;
			::SetWindowLongPtrW(hWnd, GWLP_USERDATA, 0);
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

bool Frame::handleMessage(NativeMessage message, NativeWParam wParam, NativeLParam lParam, NativeLResult& outLRESULT)
{
	bool result = false;
	outLRESULT = 0;

	switch (message) {
		case WM_CREATE: {
			if (!frameCreated() && Application::instance().quitsWith(*this)) {
				::PostMessageW(newui::win32::toHWND(frameHandle_), WM_QUIT, 0, 0);
			}
			result = true;
		}
		break;

		case WM_SIZE: {
			Size sz(LOWORD(lParam), HIWORD(lParam));			
			sizeChange(sz);
			result = true;
		}
		break;

		case WM_MOVE: {
			Point pt(LOWORD(lParam),HIWORD(lParam));
			onPosChanged(*this, pt);
			result = true;
		}
		break;

		// The frame itself never reads keys: whatever focuses it (a modal loop showing a dialog, a click on the title bar) hands the focus to the root view.
		case WM_SETFOCUS: {
			if (rootView_ != nullptr && newui::win32::toHWND(rootView_->windowHandle()) != nullptr && ::IsWindow(newui::win32::toHWND(rootView_->windowHandle()))) {
				::SetFocus(newui::win32::toHWND(rootView_->windowHandle()));
				result = true;
			}
		}
		break;

		case WM_CLOSE: {
			bool canClose = true;
			onClosing(*this, canClose);
			if (!canClose) {
				result = true;  // vetoed: swallow the close, the window stays
				break;
			}
			onClosed(*this);

			DestroyWindow(newui::win32::toHWND(frameHandle_));

			result = true;
		}
		break;

		case WM_DESTROY: {
			destroy();

			if (Application::instance().quitsWith(*this)) {
				::PostQuitMessage(0);
			}
			result = true;
		}
		break;

		case WM_QUERYENDSESSION: {
			// wParam is reserved/unused; lParam carries ENDSESSION_*
			// reason flags (Vista+). We answer this ourselves (outLRESULT),
			// so no fall-through to DefWindowProcW needed.
			bool canEnd = true;
			Application::instance().onQueryEndSession(Application::instance(), canEnd,
				static_cast<std::uint32_t>(lParam));
			outLRESULT = canEnd ? TRUE : FALSE;
			result = true;
		}
		break;

		case WM_ENDSESSION: {
			Application::instance().onEndSession(Application::instance(), wParam != 0,
				static_cast<std::uint32_t>(lParam));
			result = true;
		}
		break;

		case WM_THEMECHANGED: {
			// Drop every ThemedViewStyle's cached HTHEME across this
			// Frame's whole view tree and redraw before anyone gets
			// notified, so onThemeChanged subscribers already see the new
			// look reflected if they query anything view-related. Still
			// falls through to DefWindowProcW afterward (result stays
			// false) - it does its own default WM_THEMECHANGED handling
			// for the window's native non-client chrome, which this
			// doesn't touch.
			UIColorManager::instance().notifyThemeChanged();
			Application::instance().onThemeChanged(Application::instance());
		}
		break;

		case WM_DPICHANGED: {
			// The real top-level window here is frameHandle_, not
			// rootView_'s own HWND (a WS_CHILD - see
			// RootView::refreshDisplayMetrics()'s own doc comment) - so
			// Frame is what actually receives this, and has to push the
			// refresh down explicitly.
			if (nullptr != rootView_) {
				rootView_->refreshDisplayMetrics();
			}

			// lParam points at Windows' own suggested new window rect for
			// the new DPI - applying it keeps the frame from visually
			// jumping mid-drag across a DPI boundary (the documented
			// WM_DPICHANGED handling pattern).
			const RECT* suggested = reinterpret_cast<const RECT*>(lParam);
			if (suggested != nullptr) {
				::SetWindowPos(newui::win32::toHWND(frameHandle_), nullptr,
					suggested->left, suggested->top,
					suggested->right - suggested->left, suggested->bottom - suggested->top,
					SWP_NOZORDER | SWP_NOACTIVATE);
			}

			// SetWindowPos above is expected to dispatch WM_SIZE synchronously (same as an
			// ordinary interactive resize), which would reach sizeChange()/updateViewBounds()
			// on its own - but live-testing found the content tree left stale/misaligned after
			// a DPI-driven resize even though a manual resize right afterward snapped it into
			// place correctly, so something about that nested-message path isn't reliable here.
			// Calling this directly guarantees rootView_ actually gets resized to the frame's
			// real new client rect - harmless if WM_SIZE already did it (setBounds() no-ops on
			// an unchanged size).
			updateViewBounds();

			result = true;
		}
		break;

		case WM_DWMCOLORIZATIONCOLORCHANGED: {
			// Same "refresh then notify" ordering as WM_THEMECHANGED above -
			// an accent-color change affects themed chrome just as much as
			// an actual theme switch does.
			UIColorManager::instance().notifyThemeChanged();
			// wParam is already exactly the 0xAARRGGBB layout Color's
			// (uint32_t, hasAlpha) constructor expects - see
			// ColorizationColorChangedDelegate's doc comment in
			// application.h for why this isn't a Win32 COLORREF.
			Application::instance().onColorizationColorChanged(Application::instance(),
				Color(static_cast<std::uint32_t>(wParam), true), lParam != 0);
		}
		break;

		case WM_SETTINGCHANGE: {
			std::string settingName;
			if (lParam != 0) {
				settingName = wideToUtf8(reinterpret_cast<const wchar_t*>(lParam));
			}

			// "ImmersiveColorSet" is what Windows actually sends for a
			// light/dark mode toggle (Settings > Personalization > Colors),
			// with wParam always 0 - it's a string-only, undocumented
			// notification, not one of the SPI_*-coded settings changes
			// that use wParam for an action code. WM_THEMECHANGED is a
			// different, less common setting (switching between whole
			// .theme files) and isn't guaranteed to fire from a light/
			// dark flip, which is why this needs its own check rather
			// than relying on that case alone. See
			// RootView::refreshThemes()'s doc comment for what this
			// does and does not actually change visually.
			if (settingName == "ImmersiveColorSet") {
				// Un-stick native ContextMenu popups from whichever mode
				// was cached at first use - see
				// refreshNativeMenuDarkModePolicy()'s own doc comment
				// (uicolormanager.h) for why refreshThemes() alone
				// (app-drawn chrome only) doesn't reach them.
				refreshNativeMenuDarkModePolicy();
				// Picks up the matching Themes/light.theme or dark.theme
				// (themedata.h) live - before refreshThemes() below
				// triggers the actual repaint, so that repaint already
				// sees the newly-loaded data instead of needing a second
				// toggle to catch up. A no-op (isLoaded() stays whatever
				// it already was) if neither file exists.
				ThemeData::instance().reloadForCurrentMode();
				UIColorManager::instance().notifyThemeChanged();
			}
			if (wParam == SPI_SETNONCLIENTMETRICS) {
				FontManager::refreshSystemUiFont();
			}

			Application::instance().onSettingChange(Application::instance(),
				static_cast<std::uint32_t>(wParam), settingName);
		}
		break;

		case WM_MEASUREITEM: {
			// Owner-drawn items inside a ContextMenu popup shown with
			// this Frame's window as TrackPopupMenu's owner arrive here -
			// stateless (identifies the MenuItem via itemData directly),
			// so no MenuBar/ContextMenu instance is needed - see menus.h.
			result = DispatchMenuMeasureItem(*reinterpret_cast<MEASUREITEMSTRUCT*>(lParam));
		}
		break;

		case WM_DRAWITEM: {
			result = DispatchMenuDrawItem(*reinterpret_cast<DRAWITEMSTRUCT*>(lParam));
		}
		break;

		default: {
			result = false; // Message not handled
		}			
		break;
	}

	return result;
}

bool Frame::initialize()
{
	if (nullptr == rootView_) {
		return false;
	}
	if (nullptr != frameHandle_) {
		return true;
	}

	bool result = true;
	WNDCLASSEXW wcex;
	const std::wstring className = L"Frame";
	wcex.cbSize = sizeof(wcex);

	wcex.style = CS_HREDRAW | CS_VREDRAW | CS_DBLCLKS;
	wcex.lpfnWndProc = reinterpret_cast<WNDPROC>(&Frame::WndProc);
	wcex.cbClsExtra = 0;
	wcex.cbWndExtra = 0;
	wcex.hInstance = newui::win32::toHINSTANCE(Application::instance().instanceHandle());
	wcex.hIcon = NULL;
	wcex.hCursor = NULL;//LoadCursor(NULL, IDC_ARROW);
	wcex.hbrBackground = NULL;//(HBRUSH)(COLOR_WINDOW+1);
	wcex.lpszMenuName = NULL;
	wcex.lpszClassName = className.c_str();
	wcex.hIconSm = NULL;

	RegisterClassExW(&wcex);


	auto hwnd = ::CreateWindowExW(
		0, className.c_str(), utf8ToWide(title_).c_str(), FRAME_WINDOW,
		bounds_.left(), bounds_.top(), bounds_.size().width, bounds_.size().height,
		newui::win32::toHWND(Application::instance().dummyWindowHandle()), 
		NULL,
		newui::win32::toHINSTANCE(Application::instance().instanceHandle()), 
		this
	);


	if (!hwnd) {
		result = false;
		return result;
	}

	//frameHandle_ was set in WndProc during WM_NCCREATE, so we can check it here
	//should be the same as hwnd returned from CreateWindowExW
	if (hwnd != newui::win32::toHWND(this->frameHandle_)) {
		result = false;
		return result;
	}

	::ShowWindow(newui::win32::toHWND(frameHandle_), SW_SHOW);
	::RedrawWindow(newui::win32::toHWND(frameHandle_), NULL, NULL, RDW_INVALIDATE | RDW_ERASENOW | RDW_ALLCHILDREN);

	return Component::initialize();
}

}
