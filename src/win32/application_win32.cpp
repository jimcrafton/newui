// The Windows half of Application: process-wide Win32 setup/teardown, and the hidden helper window (with its WndProc) that owns popups.
// The singleton, name/frame, settings and the run skeleton are src/application.cpp.
#include "newui/application.h"
#include "newui/win32/nativehandles.h"
#include "../application_platform.h"
#include "../rootview_platform.h"

#include "newui/frame.h"
#include "newui/newui.h"
#include "newui/runloop.h"
#include "newui/themedata.h"
#include "newui/uicolormanager.h"
#include "newui/utils.h"

#include <uxtheme.h>

#include <cstdio>
#include <stdexcept>

// Forces the linker to merge a comctl32 v6 ("visual styles") dependency
// into whatever final .exe links this static library - without it,
// OpenThemeData() (see ThemedViewStyle, viewstyle.h/.cpp) silently returns
// null even with InitCommonControlsEx() called below, since theming
// requires the process to declare this dependency in its manifest. A
// manifest *resource* embedded in a static library's own .res doesn't
// propagate into the final .exe's linked-in manifest the way object-file
// symbols do, but this linker-pragma directive is honored from any .obj
// pulled into the final link - so it reaches every consumer (examples,
// unittests, newui_app) automatically, with nothing to add on their side.
#pragma comment(linker, \
    "\"/manifestdependency:type='Win32' name='Microsoft.Windows.Common-Controls' " \
    "version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")

namespace newui {

static NativeLResult dummyWndProc(NativeWindowHandle hWndHandle, NativeMessage message, NativeWParam wParam, NativeLParam lParam)
{
	HWND hWnd = newui::win32::toHWND(hWndHandle);
	LRESULT result = 0;	

	switch (message) {

		case WM_COPYDATA: {
			COPYDATASTRUCT* cpd = (COPYDATASTRUCT*)lParam;
			if (NULL != cpd) {
				
			}
		}
		break;

		case WM_INPUTLANGCHANGE: {
		
		}
		break;

		case WM_SETTINGCHANGE: {
			//settings change!						
		}
		break;

		case WM_ACTIVATEAPP: {

			BOOL fActive = (BOOL)wParam;

			/**
			this is a total hack to get around the fact that if I create the dummyParentWnd_
			with a WS_CHILD style it causes a WM_NCACTIVATE with a active=0 to teh new popup
			window, which de-activates the caption bar and focus. However if I change the
			creation style to WS_POPUP it avoids the above, but then any time a popup window
			(like that of the ComboBox popup) is created it causes the main parent window to
			lose focus. So...create the dummyParentWnd_ with a WS_POPUP style to avoid the first
			goof, and then switch it back to a WS_CHILD style here to avoid the other goof.
			Of course, ideally it would be nice to never get either goof, but...
			*/
			static bool changeStyle = true;			

			if (changeStyle) {

				LONG_PTR style = ::GetWindowLongPtrW(newui::win32::toHWND(Application::instance().dummyWindowHandle()), GWL_STYLE);
				if (style & WS_POPUP) {
					style &= ~WS_POPUP;
					style |= WS_CHILD;
					::SetWindowLongPtrW(newui::win32::toHWND(Application::instance().dummyWindowHandle()), GWL_STYLE, style);
					::SetWindowPos(newui::win32::toHWND(Application::instance().dummyWindowHandle()), NULL, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_FRAMECHANGED | SWP_NOACTIVATE);
				}
			}
			changeStyle = false;

			if (fActive) {
				//activate main frmae
			}
			else {
				//kill tool tips
			}
		}
		break;

		case WM_CREATE: {

		}
		break;

		case WM_TIMER: {
			UINT wTimerID = wParam;
			//tooltip stuff if we want it
		}
		break;

		case WM_DESTROY: {
			result = DefWindowProcW(hWnd, message, wParam, lParam);			
		}
		break;

		case WM_NOTIFY: {
			NMHDR* notificationHdr = (LPNMHDR)lParam;
			//use notificationHdr->hwndFrom to get the HWND of the control that sent the notification
			
			/*
			else {
				//handle some special case messages here that wouldn't ordinarily get caught
				//because they are from child windows of a common control (like the header control in a listview)
				switch (notificationHdr->code) {
					case HDN_GETDISPINFOW: case HDN_ITEMCHANGING: case HDN_TRACK: case HDN_ENDTRACK: case HDN_BEGINTRACK: {
						HWND parent = ::GetParent(notificationHdr->hwndFrom);

					}
					break;
				}
			}
			*/
		}
		break;

		case WM_COMMAND: {
			HWND hwndCtl = (HWND)lParam;		
			
			result = DefWindowProcW(hWnd, message, wParam, lParam);
		}
		break;

		case WM_DRAWITEM: {
			DRAWITEMSTRUCT* drawItem = (DRAWITEMSTRUCT*)lParam;
			if (ODT_BUTTON == drawItem->CtlType ||
				ODT_COMBOBOX == drawItem->CtlType) {
				HWND hwndCtl = drawItem->hwndItem;
				
				
			}
			else {				
				
			}
			result = DefWindowProcW(hWnd, message, wParam, lParam);
		}
		break;

		case WM_MEASUREITEM: {
			MEASUREITEMSTRUCT* measureItem = (MEASUREITEMSTRUCT*)lParam;
			if (ODT_COMBOBOX == measureItem->CtlType) {
				HWND hwndCtl = GetDlgItem(hWnd, measureItem->CtlID);

				result = DefWindowProcW(hWnd, message, wParam, lParam);
			}
			else {
				result = DefWindowProcW(hWnd, message, wParam, lParam);
			}
		}
		break;
		default: {
			//post event?

			result = DefWindowProcW(hWnd, message, wParam, lParam);
		}
		break;
	}

    return result;
}

namespace detail {

namespace {
	bool g_bufferedPaintInitialized = false;
}

void startPlatform(const std::string& appName, NativeInstanceHandle& instanceHandle, NativeWindowHandle& dummyWindowHandle) {
	instanceHandle = newui::win32::toNativeInstance(::GetModuleHandleW(NULL));

	// Declares this process per-monitor-v2 DPI aware, so Windows stops
	// bitmap-stretching our windows on a non-96-DPI display (a
	// DPI-unaware process renders blurry and wrong-sized there
	// instead). Has to run before any window class is registered or
	// any window created - RegisterClassExW/CreateWindowExW below read
	// the calling thread's current DPI awareness context. Not fatal
	// if it fails (e.g. pre-Windows 10 1703) - same "degrade, don't
	// throw" convention as BufferedPaintInit() just below. This only
	// stops the blur, though: View/Layout/RootView's own pixel-based
	// coordinates aren't scaled for DPI yet, so content can still
	// render at physical-pixel (i.e. too-small-looking) size on a
	// scaled display - real per-DPI scaling is a separate, larger
	// follow-up task, not attempted here.
	if (!::SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2)) {
		printf("newui::Application: SetProcessDpiAwarenessContext failed - window may render blurry on a scaled display\n");
	}

	if (::GetACP() != CP_UTF8) {
		const char* warning = "newui::Application: the process code page is not UTF-8 (cmake/utf8CodePage.manifest needs Windows 10 1903 or "
			"later) - files whose names have characters outside it may not open or save\n";
		printf("%s", warning);
		debugOutput(warning);
	}

	// Opts this process into following the system Light/Dark mode
	// setting on native surfaces this toolkit doesn't draw itself -
	// chiefly a ContextMenu's real TrackPopupMenuEx() popup
	// (uicolormanager.h) - undocumented, so silently a no-op on a
	// Windows build old enough not to export it, same "degrade,
	// don't throw" convention as the DPI awareness call just above.
	enableProcessDarkModeSupport();

	// Loads Resources/Themes/light.theme or dark.theme (themedata.h),
	// if either exists next to the .exe - a no-op (isLoaded() stays
	// false) for an app that never ran tools/themesgen/themesgen.py,
	// so this doesn't change behavior for anything that doesn't have
	// one. Frame's own WM_SETTINGCHANGE("ImmersiveColorSet") handler
	// re-runs this on every live Light/Dark toggle - this call is
	// just what gets the very first paint already using it too,
	// rather than only after the first live toggle.
	ThemeData::instance().reloadForCurrentMode();

	INITCOMMONCONTROLSEX icc{};
	icc.dwSize = sizeof(icc);
	icc.dwICC = ICC_WIN95_CLASSES;
	if (!::InitCommonControlsEx(&icc)) {
		throw std::runtime_error("newui::Application: InitCommonControlsEx failed");
	}

	// BufferedPaintInit()/UnInit() bracket any use of the buffered-paint
	// APIs (BeginBufferedPaint/GetBufferedPaintBits/EndBufferedPaint) on
	// this thread - required before ThemedViewStyle::paint() (viewstyle.cpp)
	// can use them. Not treated as fatal if it fails - a themed style's
	// paint() already no-ops gracefully when it can't render (see its
	// comment), so a plain View just misses its native chrome rather than
	// the whole application failing to start.
	g_bufferedPaintInitialized = true;
	if (FAILED(::BufferedPaintInit())) {
		printf("newui::Application: BufferedPaintInit failed - themed styles won't render\n");
		g_bufferedPaintInitialized = false;
	}

	HWND parent = ::GetDesktopWindow();

	//RegisterWin32ToolKitClass(::GetModuleHandleW(NULL));
	WNDCLASSEXW wcex;
	const std::wstring className = L"Application-dummy-" + utf8ToWide(appName);

	wcex.cbSize = sizeof(wcex);

	wcex.style = 0;
	wcex.lpfnWndProc = reinterpret_cast<WNDPROC>(&dummyWndProc);
	wcex.cbClsExtra = 0;
	wcex.cbWndExtra = 0;
	wcex.hInstance = newui::win32::toHINSTANCE(instanceHandle);
	wcex.hIcon = NULL;
	wcex.hCursor = NULL;
	wcex.hbrBackground = 0;
	wcex.lpszMenuName = NULL;
	wcex.lpszClassName = className.c_str();
	wcex.hIconSm = NULL;

	::RegisterClassExW(&wcex);


	dummyWindowHandle = newui::win32::toNativeHandle(::CreateWindowExW(0, className.c_str(), NULL, WS_POPUP, 0, 0, 0, 0, parent, NULL, newui::win32::toHINSTANCE(instanceHandle), NULL));
}

void stopPlatform() {
	if (g_bufferedPaintInitialized) {
		::BufferedPaintUnInit();
		g_bufferedPaintInitialized = false;
	}
}

void destroyDummyWindow(NativeWindowHandle window) {
	::DestroyWindow(newui::win32::toHWND(window));
}

}  // namespace detail

}  // namespace newui
