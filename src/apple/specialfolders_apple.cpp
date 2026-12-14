// Apple halves of SpecialFolders (the others still live in the Windows-only utils.cpp). Only what shared code needs so far.
// Settings decision (docs/macport-handoff.md): user scope in Application Support, machine scope in /Users/Shared.
#include "newui/utils.h"

#include <cstdlib>

namespace newui {

    std::string SpecialFolders::roamingAppData() {
        const char* home = std::getenv("HOME");
        return home != nullptr && *home != '\0' ? std::string(home) + "/Library/Application Support" : std::string();
    }

    std::string SpecialFolders::programData() { return "/Users/Shared"; }

}
