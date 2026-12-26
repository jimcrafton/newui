#pragma once

// Internal (not installed): what each platform supplies to FontManager (src/fontmanager.cpp).

#include "newui/fontmanager.h"

#include <string>
#include <vector>

namespace newui {
namespace detail {

    struct SystemFontCandidate {
        SystemFontInfo info;
        std::vector<std::string> aliases;   // other names that resolve to the same face
        bool hidden = false;                // resolvable by name, but left out of listFonts()
    };

    // One face of a font file, memory-mapped.
    BLResult loadFontFile(BLFontFace& face, const std::string& path, unsigned faceIndex);

    // Every installed font the platform knows of. Unloadable entries are filtered out by the caller.
    void enumerateSystemFonts(std::vector<SystemFontCandidate>& candidates);

}  // namespace detail
}  // namespace newui
