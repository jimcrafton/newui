#pragma once

#include <gtest/gtest.h>

#include <chrono>
#include <string>
#include <thread>

#ifdef _WIN32
#include "newui/win32/winheaders.h"
#endif

// The clipboard is one for the whole desktop. A test that uses it holds a ClipboardTurn: other newui_tests processes wait for it, and it
// starts once the clipboard can be opened. Between two steps another program (clipboard history, a remote desktop) can still have it
// open for a moment, so a step that is meant to succeed goes through whenFree(), which tries it again while it returns false.
class ClipboardTurn {
public:
#ifdef _WIN32
    ClipboardTurn() : mutex_(::CreateMutexW(nullptr, FALSE, L"Local\\newuiTestsClipboard")) {
        const DWORD waited = ::WaitForSingleObject(mutex_, 60000);
        held_ = waited == WAIT_OBJECT_0 || waited == WAIT_ABANDONED;
        if (!held_) {
            problem_ = "another newui_tests process kept the clipboard for a minute";
        } else if (desktopIsLocked()) {
            problem_ = "the workstation is locked, so Windows opens the clipboard for nobody: unlock it and run this again";
        } else if (!whenFree([] { return ::OpenClipboard(nullptr) && ::CloseClipboard(); })) {
            problem_ = "the clipboard stayed busy: " + holder() + " has it open";
        }
    }

    ~ClipboardTurn() {
        if (held_) {
            ::ReleaseMutex(mutex_);
        }
        ::CloseHandle(mutex_);
    }
#else
    ClipboardTurn() = default;   // these builds use a clipboard inside the process
#endif

    ClipboardTurn(const ClipboardTurn&) = delete;
    ClipboardTurn& operator=(const ClipboardTurn&) = delete;

    // Empty when the clipboard is there to use.
    const std::string& problem() const { return problem_; }

    template<typename Step>
    static bool whenFree(Step step) {
        const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        while (!step()) {
            if (std::chrono::steady_clock::now() > end) {
                return false;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        return true;
    }

private:
#ifdef _WIN32
    static bool desktopIsLocked() {
        const HDESK desktop = ::OpenInputDesktop(0, FALSE, DESKTOP_READOBJECTS);
        if (desktop != nullptr) {
            ::CloseDesktop(desktop);
        }
        return desktop == nullptr;
    }

    static std::string holder() {
        DWORD process = 0;
        const HWND window = ::GetOpenClipboardWindow();
        if (window != nullptr) {
            ::GetWindowThreadProcessId(window, &process);
        }
        return process != 0 ? "process " + std::to_string(process) : std::string("a program without a window");
    }

    HANDLE mutex_ = nullptr;
    bool held_ = false;
#endif
    std::string problem_;
};

// The base of a test suite that uses the clipboard.
class ClipboardTest : public ::testing::Test {
protected:
    void SetUp() override { ASSERT_EQ(turn_.problem(), ""); }

    template<typename Step>
    static bool whenFree(Step step) {
        return ClipboardTurn::whenFree(step);
    }

private:
    ClipboardTurn turn_;
};
