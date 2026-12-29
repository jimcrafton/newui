#include "newui/application.h"
#include "newui/frame.h"
#include "newui/toolframe.h"
#include "newui/uicolormanager.h"
#include "newui/win32/nativehandles.h"
#include "newui/win32/geometryconv.h"

#include <dwmapi.h>
#include <gtest/gtest.h>


namespace {

    void pumpMessages() {
        MSG message;
        while (::PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
            ::TranslateMessage(&message);
            ::DispatchMessageW(&message);
        }
    }

}

TEST(FrameWindowRect, IsEmptyWithoutAWindow) {
    newui::Frame frame;
    EXPECT_TRUE(frame.windowRect().empty());
}

TEST(FrameWindowRect, IsTheOuterWindowRectInScreenCoordinatesAfterAMove) {
    auto* owner = newui::Application::instance().createFrame<newui::Frame>();
    ASSERT_TRUE(owner->initialize());
    ::ShowWindow(newui::win32::toHWND(owner->frameHandle()), SW_HIDE);
    auto* tool = owner->createOwned<newui::ToolFrame>();
    ASSERT_TRUE(tool->initialize(owner->frameHandle()));

    const newui::Rect wanted(140.0f, 120.0f, 420.0f, 300.0f);
    tool->moveTo(wanted);
    pumpMessages();

    const newui::Rect seen = tool->windowRect();
    EXPECT_FLOAT_EQ(seen.left(), wanted.left());
    EXPECT_FLOAT_EQ(seen.top(), wanted.top());
    EXPECT_FLOAT_EQ(seen.width(), wanted.width());
    EXPECT_FLOAT_EQ(seen.height(), wanted.height());

    RECT native{};
    ASSERT_TRUE(::GetWindowRect(newui::win32::toHWND(tool->frameHandle()), &native));
    EXPECT_EQ(newui::win32::fromRECT(native), seen);

    const newui::Rect moved(200.0f, 160.0f, 420.0f, 300.0f);
    tool->moveTo(moved);
    pumpMessages();
    EXPECT_FLOAT_EQ(tool->windowRect().left(), moved.left()) << "follows a move, which getBounds() does not";
    EXPECT_FLOAT_EQ(tool->windowRect().top(), moved.top());

    owner->free();
    pumpMessages();
}

// setBounds() on a shown frame moves and sizes its window, to the outer rect, as when it was made; the root view
// follows the new client area. A resize the window reports comes back through setBounds() without being sent back.
TEST(FrameWindowRect, SetBoundsOnAShownFrameMovesAndSizesItsWindow) {
    auto* frame = newui::Application::instance().createFrame<newui::Frame>();
    frame->setBounds(newui::Rect(100.0f, 100.0f, 400.0f, 300.0f));
    ASSERT_TRUE(frame->initialize());
    pumpMessages();

    const newui::Rect wanted(150.0f, 130.0f, 520.0f, 380.0f);
    frame->setBounds(wanted);
    pumpMessages();
    const newui::Rect seen = frame->windowRect();
    EXPECT_FLOAT_EQ(seen.left(), wanted.left());
    EXPECT_FLOAT_EQ(seen.top(), wanted.top());
    EXPECT_FLOAT_EQ(seen.width(), wanted.width());
    EXPECT_FLOAT_EQ(seen.height(), wanted.height());

    RECT client{};
    ASSERT_TRUE(::GetClientRect(newui::win32::toHWND(frame->frameHandle()), &client));
    EXPECT_FLOAT_EQ(frame->rootView().bounds().width(), float(client.right - client.left));
    EXPECT_FLOAT_EQ(frame->rootView().bounds().height(), float(client.bottom - client.top));

    // A resize from outside (as by the user): reported, and the window keeps the size it was given.
    ::SetWindowPos(newui::win32::toHWND(frame->frameHandle()), nullptr, 0, 0, 600, 420, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    pumpMessages();
    EXPECT_FLOAT_EQ(frame->windowRect().width(), 600.0f);
    EXPECT_FLOAT_EQ(frame->windowRect().height(), 420.0f);

    frame->free();
    pumpMessages();
}

TEST(FrameWindowRect, IsEmptyOnceTheWindowIsGone) {
    newui::Frame frame;
    ASSERT_TRUE(frame.initialize());
    ::ShowWindow(newui::win32::toHWND(frame.frameHandle()), SW_HIDE);
    EXPECT_FALSE(frame.windowRect().empty());
    ::DestroyWindow(newui::win32::toHWND(frame.frameHandle()));
    EXPECT_TRUE(frame.windowRect().empty());
}

// The title bar and border follow the mode: at creation and on a switch.
TEST(FrameDarkTitleBar, FollowsTheMode) {
    const auto isDark = [](newui::Frame& frame) {
        BOOL dark = FALSE;
        EXPECT_TRUE(SUCCEEDED(::DwmGetWindowAttribute(newui::win32::toHWND(frame.frameHandle()), DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark))));
        return dark != FALSE;
    };
    newui::UIColorManager::setDarkModeOverride(true);
    auto* frame = newui::Application::instance().createFrame<newui::Frame>();
    ASSERT_TRUE(frame->initialize());
    ::ShowWindow(newui::win32::toHWND(frame->frameHandle()), SW_HIDE);
    EXPECT_TRUE(isDark(*frame));
    newui::UIColorManager::setDarkModeOverride(false);
    newui::UIColorManager::instance().notifyThemeChanged();
    EXPECT_FALSE(isDark(*frame));
    newui::UIColorManager::setDarkModeOverride(true);
    newui::UIColorManager::instance().notifyThemeChanged();
    EXPECT_TRUE(isDark(*frame));
    newui::UIColorManager::setDarkModeOverride(std::nullopt);
    newui::UIColorManager::instance().notifyThemeChanged();
    frame->free();
    pumpMessages();
}
