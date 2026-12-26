// What system.h, Frame, RootView and Dialog tell an application so that it needs no Win32 of its own, against what Windows says.
#include "newui/application.h"
#include "newui/dialogs.h"
#include "newui/frame.h"
#include "newui/keyboard_constants.h"
#include "newui/panelframe.h"
#include "newui/rootview.h"
#include "newui/system.h"
#include "newui/utils.h"
#include "newui/win32/geometryconv.h"
#include "newui/win32/nativehandles.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <random>
#include <string>
#include <vector>

using namespace newui;

namespace {

    void pumpMessages() {
        MSG message;
        while (::PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
            ::DispatchMessageW(&message);
        }
    }

    bool sendKey(WORD code, bool down) {
        INPUT input = {};
        input.type = INPUT_KEYBOARD;
        input.ki.wVk = code;
        input.ki.dwFlags = down ? 0 : KEYEVENTF_KEYUP;
        return ::SendInput(1, &input, sizeof(input)) == 1;
    }

    // SendInput returns before the key state is updated.
    bool waitForKey(std::uint32_t key, bool down) {
        for (int i = 0; i < 100 && isKeyDown(key) != down; ++i) {
            ::Sleep(5);
        }
        return isKeyDown(key) == down;
    }

    class SystemWindow : public ::testing::Test {
    protected:
        void SetUp() override {
            frame_ = Application::instance().createFrame<Frame>();
            frame_->setBounds(Rect(120.0f, 110.0f, 500.0f, 360.0f));
            ASSERT_TRUE(frame_->initialize());
            pumpMessages();
        }

        void TearDown() override {
            frame_->free();
            pumpMessages();
        }

        HWND handle() const { return win32::toHWND(frame_->frameHandle()); }

        Frame* frame_ = nullptr;
    };

}

TEST(SystemKeys, AKeyIsDownWhileItIsHeld) {
    ASSERT_FALSE(isKeyDown(vkScrollLock));
    if (!sendKey(VK_SCROLL, true)) {
        GTEST_SKIP() << "no input can be sent in this session";
    }
    const bool seen = waitForKey(vkScrollLock, true);
    sendKey(VK_SCROLL, false);
    const bool released = waitForKey(vkScrollLock, false);
    sendKey(VK_SCROLL, true);   // the light back as it was
    sendKey(VK_SCROLL, false);
    if (!seen && ::GetForegroundWindow() == nullptr) {
        GTEST_SKIP() << "the screen is locked";
    }
    EXPECT_TRUE(seen);
    EXPECT_TRUE(released);
    EXPECT_FALSE(isKeyDown(vkUndefined));
}

TEST(SystemScreens, AreTheOnesWindowsHas) {
    const std::vector<Screen> found = screens();
    ASSERT_EQ(int(found.size()), ::GetSystemMetrics(SM_CMONITORS));
    const auto primary = std::find_if(found.begin(), found.end(), [](const Screen& s) { return s.primary; });
    ASSERT_NE(primary, found.end());
    EXPECT_FLOAT_EQ(primary->bounds.width(), float(::GetSystemMetrics(SM_CXSCREEN)));
    EXPECT_FLOAT_EQ(primary->bounds.height(), float(::GetSystemMetrics(SM_CYSCREEN)));
    RECT work = {};
    ::SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    EXPECT_EQ(primary->workArea, win32::fromRECT(work));
}

TEST(SystemText, Utf8AndUtf16ConvertAsWindowsDoes) {
    std::mt19937 random(7);
    const char32_t samples[] = {U'a', 0xE9, 0x3A9, 0x4E2D, 0x1F600, 0xFFFD, 0x7FF, 0x800, 0xFFFF, 0x10FFFF};
    for (int round = 0; round < 2000; ++round) {
        std::u16string text;
        for (int i = 0; i < 12; ++i) {
            const char32_t c = samples[random() % std::size(samples)];
            if (c > 0xFFFF) {
                text += char16_t(0xD800 + ((c - 0x10000) >> 10));
                text += char16_t(0xDC00 + ((c - 0x10000) & 0x3FF));
            } else {
                text += char16_t(c);
            }
        }
        if (round % 2 != 0) {
            text[random() % text.size()] = char16_t(0xD800 + random() % 0x800);   // a surrogate that may stand alone
        }
        const std::string utf8 = utf16ToUtf8(text);
        ASSERT_EQ(utf8, wideToUtf8(toWideString(text)));
        ASSERT_EQ(utf8ToUtf16(utf8), fromWide(utf8ToWide(utf8)));
    }
}

TEST_F(SystemWindow, KnowsItsNormalRectWhileMaximizedOrMinimized) {
    EXPECT_FALSE(frame_->isMaximized());
    const Rect normal = frame_->windowRect();
    EXPECT_EQ(frame_->normalRect(), normal);

    frame_->maximize();
    pumpMessages();
    EXPECT_TRUE(::IsZoomed(handle()));
    EXPECT_TRUE(frame_->isMaximized());
    EXPECT_EQ(frame_->normalRect(), normal);
    EXPECT_NE(frame_->windowRect(), normal);

    ::ShowWindow(handle(), SW_MINIMIZE);
    pumpMessages();
    EXPECT_TRUE(frame_->isMaximized()) << "it comes back maximized";
    EXPECT_EQ(frame_->normalRect(), normal);

    ::ShowWindow(handle(), SW_SHOWNORMAL);
    ::ShowWindow(handle(), SW_SHOWNORMAL);
    pumpMessages();
    EXPECT_FALSE(frame_->isMaximized());
    EXPECT_EQ(frame_->normalRect(), normal);
}

TEST_F(SystemWindow, SaysWhichScreenItIsOn) {
    const std::vector<Screen> found = screens();
    const auto on = std::find_if(found.begin(), found.end(), [this](const Screen& s) { return s.name == frame_->screenName(); });
    ASSERT_NE(on, found.end());
    EXPECT_TRUE(on->bounds.intersects(frame_->windowRect()));
}

TEST_F(SystemWindow, WithoutAWindowNothingIsKnown) {
    Frame none;
    none.maximize();
    EXPECT_FALSE(none.isMaximized());
    EXPECT_TRUE(none.normalRect().empty());
    EXPECT_TRUE(none.screenName().empty());
    none.rootView().paintNow();
}

TEST_F(SystemWindow, PaintNowLeavesNothingWaitingToBePainted) {
    frame_->rootView().repaintNow();
    HWND view = win32::toHWND(frame_->rootView().windowHandle());
    ::InvalidateRect(view, nullptr, FALSE);
    ASSERT_TRUE(::GetUpdateRect(view, nullptr, FALSE));
    frame_->rootView().paintNow();
    EXPECT_FALSE(::GetUpdateRect(view, nullptr, FALSE));
}

TEST_F(SystemWindow, ADialogsChromeIsWhatItsWindowHasAroundTheClientArea) {
    Dialog dialog;
    dialog.setBounds(Rect(100.0f, 100.0f, 400.0f, 300.0f));
    ASSERT_TRUE(dialog.initialize());
    RECT client = {};
    ASSERT_TRUE(::GetClientRect(win32::toHWND(dialog.frameHandle()), &client));
    const Rect outer = dialog.windowRect();
    EXPECT_FLOAT_EQ(Dialog::chromeSize().width, outer.width() - float(client.right));
    EXPECT_FLOAT_EQ(Dialog::chromeSize().height, outer.height() - float(client.bottom));
    dialog.close();
    pumpMessages();
}

TEST_F(SystemWindow, APanelFrameTellsWhenItIsMovedAndLetGoButNotWhenItIsSized) {
    auto* panel = frame_->createOwned<PanelFrame>();
    panel->setBounds(Rect(200.0f, 200.0f, 240.0f, 180.0f));
    ASSERT_TRUE(panel->initialize(frame_->frameHandle()));
    int moving = 0, ended = 0;
    panel->onMoving.add([&moving](PanelFrame&, const Point&) {
        ++moving;
        return SyncReturn::Handled;
    });
    panel->onMoveEnded.add([&ended](PanelFrame&, const Point&) {
        ++ended;
        return SyncReturn::Handled;
    });
    HWND window = win32::toHWND(panel->frameHandle());
    ::SendMessageW(window, WM_EXITSIZEMOVE, 0, 0);
    EXPECT_EQ(ended, 0) << "a resize";
    RECT where = {210, 210, 450, 390};
    ::SendMessageW(window, WM_MOVING, 0, reinterpret_cast<LPARAM>(&where));
    ::SendMessageW(window, WM_EXITSIZEMOVE, 0, 0);
    EXPECT_EQ(moving, 1);
    EXPECT_EQ(ended, 1);
}
