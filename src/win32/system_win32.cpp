// The Windows half of system.h.
#include "newui/system.h"
#include "../system_platform.h"

#include "newui/utils.h"
#include "newui/win32/geometryconv.h"
#include "newui/win32/winheaders.h"

#include <psapi.h>
#include <shellapi.h>
#include <tlhelp32.h>

namespace newui {

    bool isKeyDown(std::uint32_t key) {
        if (key == 0) {
            return false;
        }
        for (int code = 1; code < 255; ++code) {
            if (translateVirtualKey(code, 0) == key && (::GetAsyncKeyState(code) & 0x8000) != 0) {
                return true;
            }
        }
        return false;
    }

    bool isApplicationActive() {
        DWORD owner = 0;
        ::GetWindowThreadProcessId(::GetForegroundWindow(), &owner);
        return owner == ::GetCurrentProcessId();
    }

    namespace {

        BOOL CALLBACK addScreen(HMONITOR monitor, HDC, LPRECT, LPARAM data) {
            MONITORINFOEXW info = {};
            info.cbSize = sizeof(info);
            if (::GetMonitorInfoW(monitor, &info)) {
                Screen screen;
                screen.name = wideToUtf8(info.szDevice);
                screen.bounds = win32::fromRECT(info.rcMonitor);
                screen.workArea = win32::fromRECT(info.rcWork);
                screen.primary = (info.dwFlags & MONITORINFOF_PRIMARY) != 0;
                reinterpret_cast<std::vector<Screen>*>(data)->push_back(screen);
            }
            return TRUE;
        }

    }

    std::vector<Screen> screens() {
        std::vector<Screen> found;
        ::EnumDisplayMonitors(nullptr, nullptr, addScreen, reinterpret_cast<LPARAM>(&found));
        return found;
    }

    std::size_t processMemoryBytes() {
        PROCESS_MEMORY_COUNTERS counters = {};
        counters.cb = sizeof(counters);
        return ::GetProcessMemoryInfo(::GetCurrentProcess(), &counters, sizeof(counters)) ? std::size_t(counters.WorkingSetSize) : 0;
    }

    unsigned processThreadCount() {
        HANDLE snapshot = ::CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
        if (snapshot == INVALID_HANDLE_VALUE) {
            return 0;
        }
        const DWORD self = ::GetCurrentProcessId();
        unsigned threads = 0;
        PROCESSENTRY32W entry = {};
        entry.dwSize = sizeof(entry);
        for (BOOL more = ::Process32FirstW(snapshot, &entry); more; more = ::Process32NextW(snapshot, &entry)) {
            if (entry.th32ProcessID == self) {
                threads = unsigned(entry.cntThreads);
                break;
            }
        }
        ::CloseHandle(snapshot);
        return threads;
    }

    namespace detail {

        bool openNativeFolder(const std::string& path) {
            // Above 32 is ShellExecute's success.
            return reinterpret_cast<INT_PTR>(::ShellExecuteW(nullptr, L"open", utf8ToWide(path).c_str(), nullptr, nullptr, SW_SHOWNORMAL)) > 32;
        }

    }

}
