#include "newui/frame.h"
#include <algorithm>
#include <iostream>
#include "newui/application.h"
#include "frame_platform.h"

namespace newui {

	Frame::Frame()
	{
		rootView_ = new RootView(this, bounds_, "rootview");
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
		// Before the views go: unbinding disconnects from the still-live controls.
		for (Binding* binding : bindings_) {
			delete binding;
		}
		bindings_.clear();
		for (Converter* converter : converters_) {
			delete converter;
		}
		converters_.clear();
		for (BindingGroup* group : groups_) {
			delete group;
		}
		groups_.clear();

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
			rootView_->destroy();
			delete rootView_;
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
	setBounds(tmp);
}

bool Frame::frameCreated()
{
	//cretate main view

	if (!rootView_->initialize()) {
		delete rootView_;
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
		rootView_->destroy();
		delete rootView_;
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
