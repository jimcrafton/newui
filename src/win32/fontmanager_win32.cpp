// The Windows half of FontManager: installed fonts from the registry, and the system's UI fonts.
#include "newui/fontmanager.h"
#include "newui/font.h"
#include "newui/win32/winheaders.h"
#include "../fontmanager_platform.h"

#include <cstring>

namespace newui {

namespace {

bool isAbsolutePath(const std::string& path) {
    return (path.size() >= 2 && path[1] == ':')
        || (path.size() >= 2 && path[0] == '\\' && path[1] == '\\');
}

std::string getFontsDirectory() {
    char windowsDir[MAX_PATH] = {};
    UINT len = ::GetWindowsDirectoryA(windowsDir, MAX_PATH);
    std::string dir = (len > 0 && len < MAX_PATH) ? std::string(windowsDir) : "C:\\Windows";
    return dir + "\\Fonts";
}

// Reads name/filename pairs out of the Windows font registry key under
// rootKey (HKEY_LOCAL_MACHINE for system-wide fonts, HKEY_CURRENT_USER for
// per-user ones), resolving each filename against fontsDir if it isn't
// already an absolute path, and appends the results to candidates. This
// only reads the registry - it doesn't verify the files are actually
// loadable fonts; that happens later, once, via BLFontFace.
void enumerateRegistryFonts(HKEY rootKey, const std::string& fontsDir, std::vector<detail::SystemFontCandidate>& candidates) {
    HKEY fontsKey;
    if (::RegOpenKeyExA(rootKey, "SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Fonts", 0, KEY_READ, &fontsKey) != ERROR_SUCCESS) {
        return;
    }

    DWORD index = 0;
    char valueName[512];
    BYTE valueData[MAX_PATH * 2];

    for (;;) {
        DWORD valueNameSize = sizeof(valueName);
        DWORD valueDataSize = sizeof(valueData);
        DWORD type = 0;

        LONG result = ::RegEnumValueA(fontsKey, index, valueName, &valueNameSize, nullptr, &type, valueData, &valueDataSize);
        if (result == ERROR_NO_MORE_ITEMS) {
            break;
        }
        ++index;

        if (result != ERROR_SUCCESS || type != REG_SZ || valueDataSize == 0) {
            continue;
        }

        std::string displayName(valueName, strnlen(valueName, valueNameSize));
        std::string fileName(reinterpret_cast<char*>(valueData), strnlen(reinterpret_cast<char*>(valueData), valueDataSize));
        if (displayName.empty() || fileName.empty()) {
            continue;
        }

        // Registry display names look like "Segoe UI (TrueType)" or
        // "Cambria & Cambria Math (TrueType)" - strip the trailing
        // " (...)" to get the proper name.
        size_t parenPos = displayName.rfind(" (");
        std::string properName = (parenPos != std::string::npos) ? displayName.substr(0, parenPos) : displayName;

        std::string fullPath = isAbsolutePath(fileName) ? fileName : (fontsDir + "\\" + fileName);

        candidates.push_back(detail::SystemFontCandidate{ SystemFontInfo{properName, fullPath}, {}, false });
    }

    ::RegCloseKey(fontsKey);
}

}  // namespace

namespace detail {

void enumerateSystemFonts(std::vector<SystemFontCandidate>& candidates) {
    const std::string fontsDir = getFontsDirectory();
    enumerateRegistryFonts(HKEY_LOCAL_MACHINE, fontsDir, candidates);
    enumerateRegistryFonts(HKEY_CURRENT_USER, fontsDir, candidates);
}

}  // namespace detail

Font FontManager::getSystemFont(SystemUIFont which) {
    NONCLIENTMETRICSA ncm = {};
    ncm.cbSize = sizeof(ncm);
    if (!::SystemParametersInfoA(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0)) {
        return Font();
    }

    const LOGFONTA* logFont;
    switch (which) {
        case SystemUIFont::Caption:      logFont = &ncm.lfCaptionFont; break;
        case SystemUIFont::SmallCaption: logFont = &ncm.lfSmCaptionFont; break;
        case SystemUIFont::Menu:         logFont = &ncm.lfMenuFont; break;
        case SystemUIFont::Status:       logFont = &ncm.lfStatusFont; break;
        case SystemUIFont::Message:      default: logFont = &ncm.lfMessageFont; break;
    }

    // lfHeight is negative for a character height (the common case) or
    // positive for a cell height including internal leading; either way,
    // its magnitude is the pixel size blend2d's BLFont::create_from_face()
    // expects.
    float size = float(logFont->lfHeight < 0 ? -logFont->lfHeight : logFont->lfHeight);

    Font font(logFont->lfFaceName, size);
    font.setBold(logFont->lfWeight >= FW_BOLD);
    font.setItalic(logFont->lfItalic != 0);
    font.setStrikeThrough(logFont->lfStrikeOut != 0);
    font.setUnderlined(logFont->lfUnderline != 0);
    return font;
}

}
