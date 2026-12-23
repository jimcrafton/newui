// Apple halves of SpecialFolders (the others still live in the Windows-only utils.cpp). Only what shared code needs so far.
// Settings decision (docs/macport-handoff.md): user scope in Application Support, machine scope in /Users/Shared.
#include "newui/utils.h"

#include <cstdlib>

#include <unistd.h>

namespace newui {

    std::string SpecialFolders::roamingAppData() {
        const char* home = std::getenv("HOME");
        return home != nullptr && *home != '\0' ? std::string(home) + "/Library/Application Support" : std::string();
    }

    std::string SpecialFolders::programData() { return "/Users/Shared"; }

    // $TMPDIR is a per-user folder ("/var/folders/.../T/"), with a trailing slash that normalizePath() drops.
    std::string SpecialFolders::temp() {
        const char* folder = std::getenv("TMPDIR");
        return normalizePath(folder != nullptr && *folder != '\0' ? folder : "/tmp");
    }

    // The prefix is used up to three characters, as on Windows. mkstemp() makes the (empty) file.
    std::string SpecialFolders::createTempFile(const std::string& prefix) {
        std::string path = temp();
        if (path.empty()) {
            return std::string();
        }
        std::string name = prefix.substr(0, 3);
        for (char& c : name) {
            if (c == '/' || c == '\\') {
                c = '_';
            }
        }
        path += "/" + name + "XXXXXX";
        const int fd = ::mkstemp(path.data());
        if (fd < 0) {
            return std::string();
        }
        ::close(fd);
        return path;
    }

}
