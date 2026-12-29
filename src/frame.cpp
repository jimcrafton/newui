#include "newui/frame.h"
#include <algorithm>
#include <iostream>
#include "newui/application.h"

#include "newui/fontmanager.h"
#include "newui/menus.h"
#include "newui/runloop.h"
#include "newui/themedata.h"
#include "newui/uicolormanager.h"
#include "newui/utils.h"

#include "frame_platform.h"
#include "dialogs_platform.h"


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
		connect(UIColorManager::instance().onThemeChanged, [this](UIColorManager&) {
			if (frameHandle_ != nullptr) {
				detail::setNativeDarkFrame(frameHandle_, UIColorManager::isDarkMode());
			}
			return SyncReturn::Ignored;
		});
	}

	bool Frame::renderAllViewsToFile(const std::string& path) {
		rootView_->markDirty();

		BLImage& buffer = rootView_->getImageBuffer();
		if (buffer.is_empty()) {
			return false;
		}

		return buffer.write_to_file(path.c_str()) == BL_SUCCESS;
	}

	void Frame::requestClose() {
		if (frameHandle_ != nullptr) {
			detail::requestNativeClose(frameHandle_);
		}
	}

	bool Frame::isMaximized() const {
		return frameHandle_ != nullptr && detail::nativeIsMaximized(frameHandle_);
	}

	void Frame::maximize() {
		if (frameHandle_ != nullptr) {
			detail::maximizeNative(frameHandle_);
		}
	}

	Rect Frame::normalRect() const {
		Rect rect;
		return frameHandle_ != nullptr && detail::nativeRestoredRect(frameHandle_, rect) ? rect : windowRect();
	}

	std::string Frame::screenName() const {
		return frameHandle_ != nullptr ? detail::nativeScreenName(frameHandle_) : std::string();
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
			detail::destroyNativeWindow(frameHandle_);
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
			detail::destroyNativeWindow(frameHandle_);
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
	if (frameHandle_ != nullptr) {
		detail::setNativeTitle(frameHandle_, title_);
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

	if (frameHandle_ != nullptr && !sizeFromWindow_ && !placesOwnWindow()) {
		detail::setNativeFrameBounds(frameHandle_, bounds);
	}

	updateViewBounds();
}


void Frame::updateViewBounds()
{
	if (nullptr != rootView_) {
		Size clientSize;
		if (detail::nativeClientSize(frameHandle_, clientSize)) {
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
	const bool outer = sizeFromWindow_;
	sizeFromWindow_ = true;
	try {
		setBounds(tmp);
	} catch (...) {
		sizeFromWindow_ = outer;
		throw;
	}
	sizeFromWindow_ = outer;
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

std::tuple<Frame*, RootView*> Frame::getTarget(NativeWindowHandle hwnd) 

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
