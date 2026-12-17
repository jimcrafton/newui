#include "newui/frame.h"
#include <algorithm>
#include <iostream>
#include "newui/application.h"
#include "newui/fontmanager.h"
#include "newui/menus.h"
#include "newui/runloop.h"
#include "newui/themedata.h"
#include "newui/uicolormanager.h"

#include <algorithm>
#include <cassert>
#include <vector>

namespace newui {

	namespace {

		// The frames the calling thread is handling a message for, outermost first.
		std::vector<const Frame*>& dispatchingFrames() {
			thread_local std::vector<const Frame*> frames;
			return frames;
		}

	}

	FrameDispatchScope::FrameDispatchScope(const Frame* frame) : entered_(frame != nullptr) {
		if (entered_) {
			dispatchingFrames().push_back(frame);
		}
	}

	FrameDispatchScope::~FrameDispatchScope() {
		if (entered_) {
			dispatchingFrames().pop_back();
		}
	}

	bool FrameDispatchScope::contains(const Frame* frame) {
		const std::vector<const Frame*>& frames = dispatchingFrames();
		return std::find(frames.begin(), frames.end(), frame) != frames.end();
	}

	Frame::Frame()
	{
		rootView_ = createOwned<RootView>(this, bounds_, "rootview");
	}

	bool Frame::renderAllViewsToFile(const std::string& path) {
		rootView_->markDirty();

		BLImage& buffer = rootView_->getImageBuffer();
		if (buffer.is_empty()) {
			return false;
		}

		return buffer.write_to_file(path.c_str()) == BL_SUCCESS;
	}

	Frame::~Frame()
	{
		if (freeLoop_ != nullptr) {
			freeLoop_->cancelPosts(this);
		}
		if (nullptr != rootView_) {
			if (nullptr != frameHandle_) {
				// A live native window still exists and was never torn
				// down through the normal WM_CLOSE/WM_DESTROY path (see
				// destroy()) - that's a real leak (both the HWND and
				// rootView_ still alive), so keep failing loudly instead
				// of silently leaking it.
				throw std::runtime_error("root view not destroyed!!!");
			}

			// initialize() was never called (or never got as far as
			// creating frameHandle_) - there's no live window and never
			// will be, so there's nothing for the normal WM_DESTROY-driven
			// teardown (destroy()) to wait for. Free rootView_ directly
			// instead - safe even if the caller already built content on
			// it via rootView() (View::destroy()/SubView::destroy() need
			// no live HWND). Skips destroy()'s onDestroyed(*this) - this
			// Frame was never actually shown, so nothing was "destroyed"
			// in the sense any onDestroyed listener would expect.
			RootView* root = rootView_;
			root->free();
			rootView_ = nullptr;
		}

		if (Application::instance().getFrame() == this) {
			Application::instance().setFrame(nullptr);
		}
	}

	void Frame::freeAfterWindowGone() {
		if (freeLoop_ != nullptr) {
			return;
		}
		markDestroyingTree();
		freeLoop_ = &RunLoop::current();
		freeLoop_->post(this, [this]() {
			freeLoop_ = nullptr;
			free();
		});
	}

	void Frame::markDestroyingTree() {
		const bool insideOwnHandler = isBeingFreed() && FrameDispatchScope::contains(this);
		assert(!insideOwnHandler && "newui::Frame free()d from inside its own event handler - post WM_CLOSE instead");
		(void)insideOwnHandler;
		Component::markDestroyingTree();
	}

	void Frame::freeOwnedComponent(Component& component) {
		Component* const target = &component;
		// Closing the window takes the views apart before the frame's other components go, so free() does too: owned frames
		// first, while this window is still there, then the window and its views, then the rest.
		if (rootView_ != nullptr && target != rootView_ && dynamic_cast<Frame*>(target) == nullptr) {
			const auto stillOwned = [this](const Component* wanted) {
				return std::find(components().begin(), components().end(), wanted) != components().end();
			};
			const std::vector<Component*> owned = components();
			for (auto it = owned.rbegin(); it != owned.rend(); ++it) {
				if (stillOwned(*it) && dynamic_cast<Frame*>(*it) != nullptr) {
					freeOwnedComponent(**it);
				}
			}
			if (rootView_ != nullptr) {
				freeOwnedComponent(*rootView_);
			}
			if (!stillOwned(target)) {
				return;  // freed while the frames or the views were going
			}
		}
		if (target == rootView_ && frameHandle_ != nullptr) {
			::DestroyWindow(frameHandle_);
			if (rootView_ != target) {
				return;  // WM_DESTROY has freed it
			}
		}
		component.free();
		if (target == rootView_) {
			rootView_ = nullptr;  // an owner being freed is not told that a component has gone
		}
	}

	void Frame::tearDownForFree() {
		if (frameHandle_ != nullptr) {
			::DestroyWindow(frameHandle_);
		}
	}

	void Frame::notification(Component& component, Operation operation) {
		if (operation == Operation::Removing && &component == rootView_) {
			rootView_ = nullptr;
		}
	}


void Frame::setTitle(const std::string& title)
{
	if (title_ == title) {
		return;
	}
	std::string oldTitle = title_;
	title_ = title;
	if (frameHandle_ != nullptr && ::IsWindow(frameHandle_)) {
		::SetWindowTextA(frameHandle_, title_.c_str());
	}
	onTitleChanged.syncCall(*this, oldTitle, title);
}

void Frame::setBounds(const Rect& bounds)
{

	if (bounds == bounds_) {
		return;
	}

	bool notifySizeChange = (bounds.size() != bounds_.size());
	bool notifyPosChange = (bounds.pos() != bounds_.pos());

	bounds_ = bounds;

	if (notifySizeChange) {
		onSizeChanged(*this, bounds.size());
	}
	if (notifyPosChange) {
		onPosChanged(*this, bounds.pos());
	}

	updateViewBounds();
}

Rect Frame::windowRect() const
{
	RECT rect{};
	if (frameHandle_ == nullptr || !::GetWindowRect(frameHandle_, &rect)) {
		return Rect();
	}
	return Rect(rect);
}

#define FRAME_WINDOW			WS_OVERLAPPEDWINDOW

Frame* Frame::fromHandle(HWND window)
{
	// Only a window running Frame::WndProc keeps a Frame* in GWLP_USERDATA; other windows use it for their own data.
	if (window == nullptr || reinterpret_cast<WNDPROC>(::GetWindowLongPtrA(window, GWLP_WNDPROC)) != &Frame::WndProc) {
		return nullptr;
	}
	return reinterpret_cast<Frame*>(::GetWindowLongPtrA(window, GWLP_USERDATA));
}


LRESULT CALLBACK Frame::WndProc(HWND hWnd, UINT message, WPARAM wParam, LPARAM lParam)
{
	Frame* thisPtr = nullptr;
	if (message == WM_NCCREATE) {
		// Extract the 'this' pointer from CREATESTRUCT passed via CreateWindowEx
		auto* cs = reinterpret_cast<CREATESTRUCT*>(lParam);
		thisPtr = reinterpret_cast<Frame*>(cs->lpCreateParams);
		// Associate the pointer with the HWND for future messages
		::SetWindowLongPtr(hWnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(thisPtr));

		// Save the handle inside the object
		thisPtr->frameHandle_ = hWnd;
	}
	else {
		thisPtr = reinterpret_cast<Frame*>(::GetWindowLongPtr(hWnd, GWLP_USERDATA));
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
			::SetWindowLongPtr(hWnd, GWLP_USERDATA, 0);
		}

		if (!handled) {
			return DefWindowProcA(hWnd, message, wParam, lParam);
		}
		else {
			return lres;
		}
	}


	return 0;
}

void Frame::updateViewBounds()
{
	if (nullptr != rootView_) {
		RECT clientRect = {};
		if (GetClientRect(frameHandle_, &clientRect)) {
			Size clientSize(clientRect.right - clientRect.left, clientRect.bottom - clientRect.top);
			rootView_->setBounds(Rect(Point(0,0), clientSize));
		}
	}
}

void Frame::sizeChange(const Size& newSize)
{
	if (bounds_.size() == newSize) {
		return;
	}

	auto tmp = bounds_;
	tmp.setSize(newSize);
	setBounds(tmp);
}

bool Frame::handleMessage(UINT message, WPARAM wParam, LPARAM lParam, LRESULT& outLRESULT)
{
	bool result = false;
	outLRESULT = 0;

	switch (message) {
		case WM_CREATE: {
			if (!frameCreated() && Application::instance().quitsWith(*this)) {
				::PostMessage(frameHandle_, WM_QUIT, 0, 0);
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
			if (rootView_ != nullptr && rootView_->windowHandle() != nullptr && ::IsWindow(rootView_->windowHandle())) {
				::SetFocus(rootView_->windowHandle());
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

			DestroyWindow(frameHandle_);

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
			// so no fall-through to DefWindowProcA needed.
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
			// falls through to DefWindowProcA afterward (result stays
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
				::SetWindowPos(frameHandle_, nullptr,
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
			// lParam is an ANSI string pointer here (not wide) - Frame's
			// window class was registered via RegisterClassExA, so Windows
			// has already thunked this message to the ANSI form by the
			// time it reaches this WndProc, same as every other string-ish
			// Win32 API this codebase calls with an explicit "A" suffix.
			std::string settingName;
			if (lParam != 0) {
				settingName = reinterpret_cast<const char*>(lParam);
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

bool Frame::frameCreated()
{
	//cretate main view

	if (!rootView_->initialize()) {
		RootView* root = rootView_;
		root->free();  // with anything already owned by or built on it
		rootView_ = nullptr;

		return false;
	}

	onCreated(*this);
	return true;
}

void Frame::destroy()
{
	onDestroyed(*this);

	if (nullptr != rootView_) {
		RootView* root = rootView_;
		root->free();
	}
	rootView_ = nullptr;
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
	WNDCLASSEXA wcex;
	std::string className = "Frame";
	wcex.cbSize = sizeof(wcex);

	wcex.style = CS_HREDRAW | CS_VREDRAW | CS_DBLCLKS;
	wcex.lpfnWndProc = (WNDPROC)Frame::WndProc;
	wcex.cbClsExtra = 0;
	wcex.cbWndExtra = 0;
	wcex.hInstance = Application::instance().instanceHandle();
	wcex.hIcon = NULL;
	wcex.hCursor = NULL;//LoadCursor(NULL, IDC_ARROW);
	wcex.hbrBackground = NULL;//(HBRUSH)(COLOR_WINDOW+1);
	wcex.lpszMenuName = NULL;
	wcex.lpszClassName = className.c_str();
	wcex.hIconSm = NULL;

	RegisterClassExA(&wcex);


	auto hwnd = ::CreateWindowExA(
		0, className.c_str(), title_.c_str(), FRAME_WINDOW,
		bounds_.left(), bounds_.top(), bounds_.size().width, bounds_.size().height,
		Application::instance().dummyWindowHandle(), 
		NULL,
		Application::instance().instanceHandle(), 
		this
	);


	if (!hwnd) {
		result = false;
		return result;
	}

	//frameHandle_ was set in WndProc during WM_NCCREATE, so we can check it here
	//should be the same as hwnd returned from CreateWindowExA
	if (hwnd != this->frameHandle_) {
		result = false;
		return result;
	}

	::ShowWindow(frameHandle_, SW_SHOW);
	::RedrawWindow(frameHandle_, NULL, NULL, RDW_INVALIDATE | RDW_ERASENOW | RDW_ALLCHILDREN);

	return Component::initialize();
}

std::tuple<Frame*, RootView*> Frame::getTarget(HWND hwnd) 
{
	Frame* targetFrame = nullptr;
	RootView* targetView = nullptr;

	if (hwnd == frameHandle_) {
		targetFrame = this;
	}
	else {
		if (nullptr != rootView_) {
			SubView* subViewTarget = nullptr;
			std::tie(targetView, subViewTarget) = rootView_->getTarget(hwnd);
		}
	}

	return std::make_tuple(targetFrame, targetView);
}


void Frame::addBinding(Binding* binding) {
	if (binding == nullptr || std::find(bindings_.begin(), bindings_.end(), binding) != bindings_.end()) {
		return;
	}
	bindings_.push_back(binding);
}

void Frame::removeBinding(Binding* binding) {
	auto it = std::find(bindings_.begin(), bindings_.end(), binding);
	if (it != bindings_.end()) {
		(*it)->unbind();
		bindings_.erase(it);
	}
}

void Frame::addGroup(BindingGroup* group) {
	if (group == nullptr || std::find(groups_.begin(), groups_.end(), group) != groups_.end()) {
		return;
	}
	group->setFrame(this);
	groups_.push_back(group);
}

void Frame::removeGroup(BindingGroup* group) {
	auto it = std::find(groups_.begin(), groups_.end(), group);
	if (it != groups_.end()) {
		(*it)->setFrame(nullptr);
		groups_.erase(it);
	}
}

BindingGroup& Frame::bindingGroup(const std::string& name) {
	for (BindingGroup* group : groups_) {
		if (group->name() == name) {
			return *group;
		}
	}
	auto* group = new BindingGroup();
	group->setName(name);
	addGroup(group);
	return *group;
}

void Frame::addConverter(Converter* converter) {
	if (converter == nullptr || std::find(converters_.begin(), converters_.end(), converter) != converters_.end()) {
		return;
	}
	converters_.push_back(converter);
}

void Frame::removeConverter(Converter* converter) {
	auto it = std::find(converters_.begin(), converters_.end(), converter);
	if (it != converters_.end()) {
		converters_.erase(it);
	}
}

const Converter* Frame::findConverter(const std::string& name) const {
	for (const Converter* converter : converters_) {
		if (converter->name() == name) {
			return converter;
		}
	}
	return nullptr;
}

bool Frame::findBindingSource(const std::string& name, BindingSource& out) const {
	auto it = bindingSources_.find(name);
	if (it == bindingSources_.end()) {
		return false;
	}
	out = it->second;
	return true;
}

bool Frame::resolveBindings() {
	bool all = true;
	for (Binding* binding : bindings_) {
		if (!binding->resolve(*this)) {
			std::cerr << "Frame::resolveBindings(): " << binding->lastError() << std::endl;
			all = false;
		}
	}
	return all;
}
}
