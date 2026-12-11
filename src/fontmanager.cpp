#include "newui/fontmanager.h"
#include "newui/font.h"
#include "newui/newui.h"
#include "newui/bundle.h"
#include "fontmanager_platform.h"

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <unordered_map>

namespace newui {

namespace {

std::string toLowerAscii(const std::string& s) {
    std::string result = s;
    for (char& c : result) {
        if (c >= 'A' && c <= 'Z') {
            c = char(c - 'A' + 'a');
        }
    }
    return result;
}

// Where a name's font is: installed on the system, registered by the application, or both. A registered one is used.
struct FontEntry {
    std::string systemPath;
    std::string bundledPath;
    unsigned systemFaceIndex = 0;   // which face of a collection file (.ttc) systemPath names

    const std::string& path() const { return bundledPath.empty() ? systemPath : bundledPath; }
    unsigned faceIndex() const { return bundledPath.empty() ? systemFaceIndex : 0; }
};

struct FontIndex {
    std::vector<SystemFontInfo> fonts;
    std::unordered_map<std::string, FontEntry> byLowerName;
};

// Fonts are read memory-mapped: only the tables blend2d touches are paged in, so scanning hundreds of files is cheap.
constexpr BLFileReadFlags kReadFlags = BL_FILE_READ_MMAP_ENABLED;

BLResult loadFace(BLFontFace& face, const std::string& path, unsigned faceIndex) {
    if (faceIndex == 0) {
        return face.create_from_file(path.c_str(), kReadFlags);
    }
    BLFontData data;
    const BLResult result = data.create_from_file(path.c_str(), kReadFlags);
    return result != BL_SUCCESS ? result : face.create_from_data(data, faceIndex);
}

std::vector<std::string>& registeredFiles() {
    static std::vector<std::string> files;
    return files;
}

unsigned& registeredVersion() {
    static unsigned version = 0;
    return version;
}

FontIndex& fontIndex() {
    static FontIndex index = [] {
        FontIndex idx;

        std::vector<detail::SystemFontCandidate> candidates;
        detail::enumerateSystemFonts(candidates);

        for (const detail::SystemFontCandidate& candidate : candidates) {
            // The actual TrueType/OpenType filter: only keep entries
            // blend2d can load. See FontManager::listFonts()'s doc comment.
            BLFontFace face;
            if (loadFace(face, candidate.info.filePath, candidate.info.faceIndex) != BL_SUCCESS) {
                continue;
            }

            const FontEntry entry{ candidate.info.filePath, std::string(), candidate.info.faceIndex };
            idx.byLowerName.emplace(toLowerAscii(candidate.info.name), entry);
            for (const std::string& alias : candidate.aliases) {
                idx.byLowerName.emplace(toLowerAscii(alias), entry);
            }
            if (!candidate.hidden) {
                idx.fonts.push_back(candidate.info);
            }
        }

        return idx;
    }();

    return index;
}

// The entry for a family name - also as "<name> Regular", which is how Windows registers some
// families (Cascadia Mono) whose name DirectWrite knows without it. Null if there is none.
const FontEntry* findFont(const std::string& name) {
    const FontIndex& idx = fontIndex();
    auto it = idx.byLowerName.find(toLowerAscii(name));
    if (it == idx.byLowerName.end()) {
        it = idx.byLowerName.find(toLowerAscii(name + " Regular"));
    }
    return it != idx.byLowerName.end() ? &it->second : nullptr;
}

bool hasFontExtension(const std::filesystem::path& path) {
    std::string ext = toLowerAscii(path.extension().string());
    return ext == ".ttf" || ext == ".otf";
}

}  // namespace

bool FontManager::isInstalled(const std::string& name) {
    const FontEntry* entry = findFont(name);
    return entry != nullptr && !entry->systemPath.empty();
}

bool FontManager::isAvailable(const std::string& name) {
    return findFont(name) != nullptr;
}

const std::vector<std::string>& FontManager::registeredFontFiles() {
    return registeredFiles();
}

unsigned FontManager::registeredFontVersion() {
    return registeredVersion();
}

bool FontManager::addFontFile(const std::string& path) {
    FontIndex& idx = fontIndex();
    BLFontFace face;
    if (face.create_from_file(path.c_str(), kReadFlags) != BL_SUCCESS) {
        return false;
    }

    const std::string family = face.family_name().data();
    const std::string style = face.subfamily_name().data();
    std::string fullName = face.full_name().data();
    if (fullName.empty()) {
        fullName = style.empty() ? family : family + " " + style;
    }

    auto add = [&](const std::string& name) {
        if (!name.empty()) {
            idx.byLowerName[toLowerAscii(name)].bundledPath = path;
        }
    };
    add(fullName);
    if (!family.empty()) {
        if (!style.empty()) {
            add(family + " " + style);
        }
        if (style.empty() || toLowerAscii(style) == "regular") {
            add(family);
        }
    }
    idx.fonts.push_back(SystemFontInfo{ fullName, path, true, 0 });
    registeredFiles().push_back(path);
    ++registeredVersion();
    return true;
}

std::size_t FontManager::addFontDirectory(const std::string& directory) {
    std::error_code ec;
    std::size_t added = 0;
    std::filesystem::recursive_directory_iterator it(directory, std::filesystem::directory_options::skip_permission_denied, ec);
    for (; !ec && it != std::filesystem::recursive_directory_iterator(); it.increment(ec)) {
        if (it->is_regular_file(ec) && hasFontExtension(it->path()) && addFontFile(it->path().string())) {
            ++added;
        }
    }
    return added;
}

Font FontManager::monospaceFont(float size) {
    static const char* const kPreferred[] = { "Cascadia Mono", "Consolas", "Lucida Console", "Menlo", "Monaco", "Courier New" };
    for (const char* name : kPreferred) {
        if (isAvailable(name)) {
            return Font(name, size);
        }
    }
    return Font("Courier New", size);
}

const std::vector<SystemFontInfo>& FontManager::listFonts() {
    return fontIndex().fonts;
}

bool FontManager::createFont(const std::string& nameOrPath, float size, BLFont& outFont) {
    const FontEntry* known = findFont(nameOrPath);
    const std::string& path = known != nullptr ? known->path() : nameOrPath;

    BLFontFace face;
    if (loadFace(face, path, known != nullptr ? known->faceIndex() : 0) != BL_SUCCESS) {
        // Neither a known system font name nor a directly-loadable path -
        // last resort, try it as a Bundle-relative resource
        // (Resources/Fonts/<nameOrPath>).
        std::string bundlePath = Bundle::instance().resourcePath("Fonts/" + nameOrPath);
        if (bundlePath.empty() || face.create_from_file(bundlePath.c_str(), kReadFlags) != BL_SUCCESS) {
            return false;
        }
    }

    BLFont font;
    if (font.create_from_face(face, size) != BL_SUCCESS) {
        return false;
    }

    outFont = font;
    return true;
}

FontManager& FontManager::instance() {
    static FontManager fontManager;
    return fontManager;
}

BLFont* FontManager::getFont(const std::string& name, float size) {
    std::string key = name + std::to_string(size);

    auto it = fontCache_.find(key);
    if (it != fontCache_.end()) {
        return it->second.get();
    }

    auto font = std::make_unique<BLFont>();
    if (!createFont(name, size, *font)) {
        return nullptr;
    }

    BLFont* result = font.get();
    fontCache_.emplace(std::move(key), std::move(font));
    return result;
}

}
