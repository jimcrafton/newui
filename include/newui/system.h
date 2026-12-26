#pragma once

#include <newui/geometry.h>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace newui {

    // What an application asks the system, without a platform header. Paths are UTF-8.

    // Whether a key (a vk... constant, keyboard_constants.h) is down at this moment, whichever application has the keyboard. Any thread.
    // For the modifiers as of the event being handled use currentKeyModifiers() (utils.h). False where the system does not tell (Wayland).
    bool isKeyDown(std::uint32_t key);

    // Whether the window in front is one of this process's. Any thread on Windows.
    bool isApplicationActive();

    // One attached screen, in screen pixels.
    // @reflect ignore=true
    struct Screen {
        std::string name;   // the same for a screen as long as it stays attached ("\\.\DISPLAY1" on Windows)
        Rect bounds;
        Rect workArea;      // bounds without the taskbar, the menu bar and the like
        bool primary = false;
    };
    // Empty where the system does not tell (Wayland).
    std::vector<Screen> screens();

    // The memory this process has in use (its working set), in bytes, and how many threads it has; 0 where the system cannot say.
    // Counting threads walks every process of the system on Windows: not for code that runs often.
    std::size_t processMemoryBytes();
    unsigned processThreadCount();

    // The running program's file, or empty if the system won't say.
    std::string executablePath();

    // Shows a folder in the system's file browser. False if it could not be opened.
    bool openFolder(const std::string& path);
    // What openFolder() calls in place of the system, for a test; null goes back to the system.
    void setFolderOpener(std::function<bool(const std::string&)> opener);

}
