// The Windows half of FontManager: installed fonts from the registry, and the system's UI fonts.
#include "newui/fontmanager.h"
#include "newui/font.h"
#include "newui/win32/winheaders.h"
#include "../fontmanager_platform.h"
#include "newui/utils.h"

#include <cstring>

namespace newui {

namespace {

bool isAbsolutePath(const std::string& path) {
    return (path.size() >= 2 && path[1] == ':')
        || (path.size() >= 2 && path[0] == '\\' && path[1] == '\\');
}

std::string getFontsDirectory() {
    wchar_t windowsDir[MAX_PATH] = {};
    UINT len = ::GetWindowsDirectoryW(windowsDir, MAX_PATH);
    std::string dir = (len > 0 && len < MAX_PATH) ? wideToUtf8(windowsDir) : "C:\\Windows";
    return dir + "\\Fonts";
}

// A collection file (.ttc) is one registry entry named after all its fonts ("Cambria & Cambria Math"): adds each by its own name.
// False when the file is no collection of several.
bool addCollectionFaces(const std::string& entryName, const std::string& path, std::vector<detail::SystemFontCandidate>& candidates) {
    BLFontData data;
    if (entryName.find(" & ") == std::string::npos || data.create_from_file(path.c_str(), BL_FILE_READ_MMAP_ENABLED) != BL_SUCCESS || data.face_count() < 2) {
        return false;
    }
    bool added = false;
    for (std::uint32_t index = 0; index < data.face_count(); ++index) {
        BLFontFace face;
        if (face.create_from_data(data, index) != BL_SUCCESS) {
            continue;
        }
        const std::string family = face.family_name().data();
        const std::string style = face.subfamily_name().data();
        std::string name = face.full_name().data();
        if (name.empty()) {
            name = family;
        }
        if (name.empty()) {
            continue;
        }
        detail::SystemFontCandidate candidate{ SystemFontInfo{ name, path }, {}, false };
        candidate.info.faceIndex = index;
        if (!added) {
            candidate.aliases.push_back(entryName);
        }
        if (style.empty() || style == "Regular") {
            candidate.aliases.push_back(family);
        } else {
            candidate.aliases.push_back(family + " " + style);
        }
        candidates.push_back(candidate);
        added = true;
    }
    return added;
}

// Reads name/filename pairs out of the Windows font registry key under
// rootKey (HKEY_LOCAL_MACHINE for system-wide fonts, HKEY_CURRENT_USER for
// per-user ones), resolving each filename against fontsDir if it isn't
// already an absolute path, and appends the results to candidates. This
// only reads the registry - it doesn't verify the files are actually
// loadable fonts; that happens later, once, via BLFontFace.
void enumerateRegistryFonts(HKEY rootKey, const std::string& fontsDir, std::vector<detail::SystemFontCandidate>& candidates) {
    HKEY fontsKey;
    if (::RegOpenKeyExW(rootKey, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Fonts", 0, KEY_READ, &fontsKey) != ERROR_SUCCESS) {
        return;
    }

    DWORD index = 0;
    wchar_t valueName[512];
    wchar_t valueData[MAX_PATH * 2];

    for (;;) {
        DWORD valueNameSize = DWORD(std::size(valueName));
        DWORD valueDataSize = sizeof(valueData);
        DWORD type = 0;

        LONG result = ::RegEnumValueW(fontsKey, index, valueName, &valueNameSize, nullptr, &type, reinterpret_cast<BYTE*>(valueData), &valueDataSize);
        if (result == ERROR_NO_MORE_ITEMS) {
            break;
        }
        ++index;

        if (result != ERROR_SUCCESS || type != REG_SZ || valueDataSize == 0) {
            continue;
        }

        std::string displayName = wideToUtf8(std::wstring(valueName, wcsnlen(valueName, valueNameSize)));
        std::string fileName = wideToUtf8(std::wstring(valueData, wcsnlen(valueData, valueDataSize / sizeof(wchar_t))));
        if (displayName.empty() || fileName.empty()) {
            continue;
        }

        // Registry display names look like "Segoe UI (TrueType)" or
        // "Cambria & Cambria Math (TrueType)" - strip the trailing
        // " (...)" to get the proper name.
        size_t parenPos = displayName.rfind(" (");
        std::string properName = (parenPos != std::string::npos) ? displayName.substr(0, parenPos) : displayName;

        std::string fullPath = isAbsolutePath(fileName) ? fileName : (fontsDir + "\\" + fileName);

        if (!addCollectionFaces(properName, fullPath, candidates)) {
            candidates.push_back(detail::SystemFontCandidate{ SystemFontInfo{properName, fullPath}, {}, false });
        }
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
    NONCLIENTMETRICSW ncm = {};
    ncm.cbSize = sizeof(ncm);
    if (!::SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0)) {
        return Font();
    }

    const LOGFONTW* logFont;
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

    Font font(wideToUtf8(logFont->lfFaceName), size);
    font.setBold(logFont->lfWeight >= FW_BOLD);
    font.setItalic(logFont->lfItalic != 0);
    font.setStrikeThrough(logFont->lfStrikeOut != 0);
    font.setUnderlined(logFont->lfUnderline != 0);
    return font;
}

}
