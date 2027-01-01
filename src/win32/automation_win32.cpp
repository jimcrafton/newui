// The Windows half of Automation: a named pipe only this user can open, and reading the native popup menu.
#include "../automation_platform.h"

#include "newui/dialogs.h"
#include "newui/menus.h"
#include "newui/popupframe.h"
#include "newui/rootview.h"
#include "newui/utils.h"
#include "newui/win32/nativehandles.h"

#include <sddl.h>

#include <algorithm>
#include <atomic>
#include <thread>
#include <vector>

namespace newui {
namespace detail {

namespace {

constexpr const char* kPipePrefix = "\\\\.\\pipe\\";

// The UI loop's thread (set by start); 0 when no server runs, then the calling thread is the one asked about.
std::atomic<DWORD> uiThreadId{0};

// SendInput returns before its events are in the app's queue. The driver ends its input with the release of a key that does not
// exist, its number in the scan code: Windows keeps input in order, so once that is here, all before it is too.
constexpr WPARAM kMarkKey = 0xE8;
HHOOK markHook = nullptr;

LRESULT CALLBACK takeInputMark(int code, WPARAM removed, LPARAM param) {
    MSG* message = reinterpret_cast<MSG*>(param);
    if (code == HC_ACTION && removed == PM_REMOVE && message->wParam == kMarkKey &&
        (message->message == WM_KEYUP || message->message == WM_SYSKEYUP)) {
        inputMarkSeen(int((message->lParam >> 16) & 0xFF));
        message->message = WM_NULL;
    }
    return ::CallNextHookEx(nullptr, code, removed, param);
}

HWND openPopupMenuWindow() {
    struct Search { HWND found = nullptr; } search;
    const DWORD thread = uiThreadId != 0 ? uiThreadId.load() : ::GetCurrentThreadId();
    ::EnumThreadWindows(thread, [](HWND window, LPARAM param) -> BOOL {
        wchar_t className[16] = {};
        ::GetClassNameW(window, className, int(std::size(className)));
        if (std::wstring(className) == L"#32768" && ::IsWindowVisible(window)) {
            reinterpret_cast<Search*>(param)->found = window;
            return FALSE;
        }
        return TRUE;
    }, reinterpret_cast<LPARAM>(&search));
    return search.found;
}

// A protected DACL granting full access to the current user's SID alone.
struct SecurityDescriptor {
    PSECURITY_DESCRIPTOR descriptor = nullptr;

    SecurityDescriptor() = default;
    SecurityDescriptor(const SecurityDescriptor&) = delete;
    SecurityDescriptor& operator=(const SecurityDescriptor&) = delete;
    ~SecurityDescriptor() {
        if (descriptor != nullptr) {
            ::LocalFree(descriptor);
        }
    }

    bool forCurrentUser() {
        HANDLE token = nullptr;
        if (!::OpenProcessToken(::GetCurrentProcess(), TOKEN_QUERY, &token)) {
            return false;
        }
        DWORD size = 0;
        ::GetTokenInformation(token, TokenUser, nullptr, 0, &size);
        std::vector<char> buffer(size);
        bool ok = size != 0 && ::GetTokenInformation(token, TokenUser, buffer.data(), size, &size);
        ::CloseHandle(token);
        if (!ok) {
            return false;
        }
        LPWSTR sid = nullptr;
        if (!::ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER*>(buffer.data())->User.Sid, &sid)) {
            return false;
        }
        std::wstring sddl = std::wstring(L"D:P(A;;GA;;;") + sid + L")";
        ::LocalFree(sid);
        return ::ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl.c_str(), SDDL_REVISION_1, &descriptor, nullptr) != FALSE;
    }
};

// Server state: one pipe instance, one client at a time (a test run).
std::atomic<bool> running{false};
std::atomic<HANDLE> pipeHandle{INVALID_HANDLE_VALUE};
std::thread serverThread;

bool readLine(HANDLE pipe, std::string& line) {
    line.clear();
    char c;
    DWORD got = 0;
    while (::ReadFile(pipe, &c, 1, &got, nullptr) && got == 1) {
        if (c == '\n') {
            return true;
        }
        if (c != '\r') {
            line += c;
        }
    }
    return false;
}

void writeLine(HANDLE pipe, const std::string& text) {
    std::string out = text + "\n";
    DWORD written = 0;
    ::WriteFile(pipe, out.data(), static_cast<DWORD>(out.size()), &written, nullptr);
}

}

bool isInFront(const RootView& root) {
    HWND window = newui::win32::toHWND(root.windowHandle());
    HWND foreground = ::GetForegroundWindow();
    return window != nullptr && (window == foreground || ::GetAncestor(window, GA_ROOT) == foreground);
}

// The native popup menu that is open right now (a menu bar button's dropdown or a context menu): each item's
// label (mnemonic marker and shortcut text removed), state and screen rect. Native menus run their own modal
// loop, so this is how a driver finds what to click.
bool isShowing(const RootView& root) {
    HWND window = newui::win32::toHWND(root.windowHandle());
    return window != nullptr && ::IsWindowVisible(window);
}

void addOpenDialogsAndPopups(std::vector<RootView*>& roots) {
    const DWORD thread = uiThreadId != 0 ? uiThreadId.load() : ::GetCurrentThreadId();
    ::EnumThreadWindows(thread, [](HWND window, LPARAM param) -> BOOL {
        Frame* frame = Frame::fromHandle(newui::win32::toNativeHandle(window));
        auto* dialog = dynamic_cast<Dialog*>(frame);
        auto* popup = dynamic_cast<PopupFrame*>(frame);
        const bool open = (dialog != nullptr && !dialog->isClosed()) || (popup != nullptr && popup->isVisible());
        if (open && ::IsWindowVisible(window)) {
            auto* found = reinterpret_cast<std::vector<RootView*>*>(param);
            if (std::find(found->begin(), found->end(), &frame->rootView()) == found->end()) {
                found->push_back(&frame->rootView());
            }
        }
        return TRUE;
    }, reinterpret_cast<LPARAM>(&roots));
}

double inputScale(const RootView&) {
    return 1.0;
}

bool openPopupMenuItems(std::string& items, std::string& error) {
    HWND window = openPopupMenuWindow();
    if (window == nullptr) {
        error = "no menu is open";
        return false;
    }
    constexpr UINT kGetMenuHandle = 0x01E1;   // MN_GETHMENU
    HMENU menu = reinterpret_cast<HMENU>(::SendMessageW(window, kGetMenuHandle, 0, 0));
    if (menu == nullptr) {
        error = "the open menu has no handle";
        return false;
    }
    const int count = ::GetMenuItemCount(menu);
    for (int i = 0; i < count; ++i) {
        wchar_t text[256] = {};
        MENUITEMINFOW info = { sizeof(info) };
        info.fMask = MIIM_STRING | MIIM_FTYPE | MIIM_STATE | MIIM_SUBMENU;
        info.dwTypeData = text;
        info.cch = 255;
        ::GetMenuItemInfoW(menu, static_cast<UINT>(i), TRUE, &info);
        RECT box = {};
        ::GetMenuItemRect(nullptr, menu, static_cast<UINT>(i), &box);
        std::string label = stripMnemonics(wideToUtf8(text));
        size_t tab = label.find('\t');
        if (tab != std::string::npos) {
            label.resize(tab);
        }
        const bool separator = (info.fType & MFT_SEPARATOR) != 0;
        const bool enabled = (info.fState & (MFS_DISABLED | MFS_GRAYED)) == 0;
        items += (items.empty() ? "" : ",") + std::string("{\"text\":") + jsonQuote(label) +
            ",\"separator\":" + (separator ? "true" : "false") + ",\"enabled\":" + (enabled ? "true" : "false") +
            ",\"checked\":" + ((info.fState & MFS_CHECKED) != 0 ? "true" : "false") +
            ",\"hasSubmenu\":" + (info.hSubMenu != nullptr ? "true" : "false") +
            ",\"x\":" + std::to_string(box.left) + ",\"y\":" + std::to_string(box.top) +
            ",\"w\":" + std::to_string(box.right - box.left) + ",\"h\":" + std::to_string(box.bottom - box.top) + "}";
    }
    return true;
}

bool startAutomationServer(const std::string& name, std::size_t uiThread, std::function<std::string(const std::string&)> answer) {
    if (running.exchange(true)) {
        return false;
    }
    uiThreadId = static_cast<DWORD>(uiThread);
    std::wstring path = utf8ToWide(kPipePrefix + name);
    // Only the account that runs the app may connect, and never over the network.
    SecurityDescriptor access;
    if (!access.forCurrentUser()) {
        running = false;
        return false;
    }
    SECURITY_ATTRIBUTES attributes = { sizeof(attributes), access.descriptor, FALSE };
    HANDLE pipe = ::CreateNamedPipeW(path.c_str(), PIPE_ACCESS_DUPLEX | FILE_FLAG_FIRST_PIPE_INSTANCE,
        PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS, 1, 65536, 65536, 0, &attributes);
    if (pipe == INVALID_HANDLE_VALUE) {
        running = false;
        return false;
    }
    pipeHandle = pipe;
    markHook = ::SetWindowsHookExW(WH_GETMESSAGE, takeInputMark, nullptr, uiThreadId);
    serverThread = std::thread([pipe, answer]() {
        while (running) {
            bool connected = ::ConnectNamedPipe(pipe, nullptr) || ::GetLastError() == ERROR_PIPE_CONNECTED;
            if (!connected) {
                break;
            }
            std::string line;
            while (running && readLine(pipe, line)) {
                writeLine(pipe, answer(line));
            }
            ::DisconnectNamedPipe(pipe);
        }
    });
    return true;
}

void stopAutomationServer() {
    if (!running.exchange(false)) {
        return;
    }
    if (markHook != nullptr) {
        ::UnhookWindowsHookEx(markHook);
        markHook = nullptr;
    }
    HANDLE pipe = pipeHandle.exchange(INVALID_HANDLE_VALUE);
    if (pipe != INVALID_HANDLE_VALUE) {
        ::CancelIoEx(pipe, nullptr);
        ::DisconnectNamedPipe(pipe);
    }
    if (serverThread.joinable()) {
        serverThread.join();
    }
    if (pipe != INVALID_HANDLE_VALUE) {
        ::CloseHandle(pipe);
    }
}

bool injectInput(const std::vector<AutomationInput>&, std::string& error) {
    error = "input is sent as real events on Windows (SendInput)";
    return false;
}

}
}
