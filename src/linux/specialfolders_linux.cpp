// SpecialFolders on Linux: the XDG base directories and xdg-user-dirs (docs/linux-wayland-port-plan.md 7.17).
//   roamingAppData  $XDG_CONFIG_HOME (~/.config): where settings go, as %APPDATA% is on Windows
//   localAppData    $XDG_DATA_HOME (~/.local/share)
//   programData     /etc/xdg: machine-wide settings, readable by everyone, writable only by root
//   programFiles    /usr
//   desktop, documents, downloads: user-dirs.dirs (localized names), else ~/Desktop, ~/Documents, ~/Downloads
#include "newui/utils.h"

#include <pwd.h>
#include <stdlib.h>
#include <unistd.h>

#include <cstdlib>
#include <fstream>
#include <string>
#include <vector>

namespace newui {

    namespace {

        std::string fromEnvironment(const char* name) {
            const char* value = std::getenv(name);
            return value != nullptr ? std::string(value) : std::string();
        }

        // An XDG variable is used only when it holds an absolute path (the spec says to ignore anything else).
        std::string xdgDirectory(const char* variable, const char* fallbackUnderHome) {
            const std::string value = fromEnvironment(variable);
            if (!value.empty() && value[0] == '/') {
                return normalizePath(value);
            }
            const std::string home = SpecialFolders::home();
            return home.empty() ? std::string() : home + "/" + fallbackUnderHome;
        }

        // XDG_<key>_DIR from $XDG_CONFIG_HOME/user-dirs.dirs: lines like XDG_DOCUMENTS_DIR="$HOME/Documents".
        std::string userDirectory(const char* key, const char* fallbackUnderHome) {
            const std::string home = SpecialFolders::home();
            const std::string wanted = std::string("XDG_") + key + "_DIR=";
            std::ifstream file(xdgDirectory("XDG_CONFIG_HOME", ".config") + "/user-dirs.dirs");
            std::string line;
            while (std::getline(file, line)) {
                if (line.compare(0, wanted.size(), wanted) != 0) {
                    continue;
                }
                std::string value = line.substr(wanted.size());
                if (value.size() >= 2 && value.front() == '"' && value.back() == '"') {
                    value = value.substr(1, value.size() - 2);
                }
                if (value.compare(0, 5, "$HOME") == 0) {
                    value = home + value.substr(5);
                }
                if (!value.empty() && value[0] == '/') {
                    return normalizePath(value);
                }
            }
            return home.empty() ? std::string() : home + "/" + fallbackUnderHome;
        }

    }

    std::string SpecialFolders::home() {
        std::string home = fromEnvironment("HOME");
        if (home.empty()) {
            if (const passwd* entry = ::getpwuid(::getuid()); entry != nullptr && entry->pw_dir != nullptr) {
                home = entry->pw_dir;
            }
        }
        return home.empty() ? std::string() : normalizePath(home);
    }

    std::string SpecialFolders::desktop() { return userDirectory("DESKTOP", "Desktop"); }
    std::string SpecialFolders::documents() { return userDirectory("DOCUMENTS", "Documents"); }
    std::string SpecialFolders::downloads() { return userDirectory("DOWNLOAD", "Downloads"); }
    std::string SpecialFolders::localAppData() { return xdgDirectory("XDG_DATA_HOME", ".local/share"); }
    std::string SpecialFolders::roamingAppData() { return xdgDirectory("XDG_CONFIG_HOME", ".config"); }
    std::string SpecialFolders::programData() { return "/etc/xdg"; }
    std::string SpecialFolders::programFiles() { return "/usr"; }

    std::string SpecialFolders::temp() {
        const std::string value = fromEnvironment("TMPDIR");
        return normalizePath(!value.empty() && value[0] == '/' ? value : std::string("/tmp"));
    }

    std::string SpecialFolders::createTempFile(const std::string& prefix) {
        const std::string folder = temp();
        std::string name = folder + "/" + prefix.substr(0, 3) + "XXXXXX";
        std::vector<char> path(name.begin(), name.end());
        path.push_back('\0');
        const int fd = ::mkstemp(path.data());   // creates the empty file
        if (fd < 0) {
            return std::string();
        }
        ::close(fd);
        return std::string(path.data());
    }

}
