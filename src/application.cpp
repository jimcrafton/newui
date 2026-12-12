#include "newui/application.h"
#include "application_platform.h"

#include "newui/frame.h"
#include "newui/newui.h"
#include "newui/runloop.h"
#include "newui/themedata.h"
#include "newui/uicolormanager.h"

#include <cstdio>
#include <stdexcept>

namespace newui {

std::atomic<bool> Application::instantiated_{false};

Application& Application::instance() {
    static Application instance;
    return instance;
}

Application::Application() {
    bool expected = false;
    if (!instantiated_.compare_exchange_strong(expected, true)) {
        throw std::logic_error("newui::Application: only one instance may be created");
    }
}

Application::~Application() = default;

void Application::setName(const std::string& name) {
    
    name_ = name;
}


void Application::setFrame(Frame* frame) {
    
    frame_ = frame;
}

// Fired from WM_CLOSE before the window is destroyed, so registered components are all still alive.
SyncReturn FrameClosed(Frame& frame) {
	Application::instance().settings().storeAll();

	return SyncReturn::Handled;
}

SyncReturn FrameDestroyed(Frame& frame) {
	detail::destroyDummyWindow(Application::instance().dummyWindowHandle());

	return SyncReturn::Handled;
}

void Application::run() {
    if (nullptr == frame_) {
        return;
    }

	try {
		// The native half of startup: process-wide setup (DPI awareness, dark mode, the theme data for the current mode, common
		// controls...) and the hidden helper window popups are owned by. Sets instanceHandle_/dummyWindowHandle_.
		detail::startPlatform(name_, instanceHandle_, dummyWindowHandle_);

		if (!frame_->initialize()) {
			throw std::runtime_error("newui::Application: Failed to initialize frame");
		}

		frame_->onDestroyed += FrameDestroyed;
		frame_->onClosed += FrameClosed;


		onStartup(*this);

		//runLoop_.onEnding += Application::runLoopEnding;
		//runLoop_.onEnd += Application::runLoopDone;

		RunLoop::current().run();

		detail::stopPlatform();

		onShutdown(*this);
	}
	catch (const std::exception& e) {
		printf("exception trapped: %s", e.what());
		throw e;
	}
}

SyncReturn Application::runLoopEnding(RunLoop&)
{
	return newui::SyncReturn::Handled;
}

SyncReturn Application::runLoopDone(RunLoop&)
{
	return newui::SyncReturn::Handled;
}

}