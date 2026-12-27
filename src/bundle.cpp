#include "newui/bundle.h"
#include "newui/animation.h"
#include "newui/dialogs.h"
#include "newui/fontmanager.h"
#include "newui/frame.h"
#include "newui/reflectionio.h"
#include "newui/rootview.h"
#include "newui/rootviewproxy.h"
#include "newui/svgimage.h"
#include "newui/utils.h"
#include "newui/view.h"
#include "newui/viewpath.h"
#include "newui/viewstyle.h"
#include "bundle_platform.h"

#include <json5/json5.hpp>
#include <json5/json5_input.hpp>
#include <json5/json5_output.hpp>

#include <algorithm>
#include <any>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <set>
#include <sstream>
#include <typeindex>
#include <vector>

namespace {

    std::string directoryOf(const std::string& path) {
        size_t pos = path.find_last_of("\\/");
        return pos == std::string::npos ? std::string() : path.substr(0, pos);
    }

    bool fileExists(const std::string& path) {
        std::error_code ec;
        return std::filesystem::exists(std::filesystem::u8path(path), ec) && !std::filesystem::is_directory(std::filesystem::u8path(path), ec);
    }

}

namespace newui {

    Bundle::Bundle() {
        setExecutableDirOverride(std::string());
    }

    void Bundle::setExecutableDirOverride(const std::string& dir) {
        executableDir_ = dir.empty() ? directoryOf(detail::executablePath()) : dir;
        const detail::BundleLayout layout = detail::bundleLayout(executableDir_);
        resourcesDir_ = layout.resourcesDir;
        packaged_ = layout.packaged;
        infoLoaded_ = false;  // the metadata now resolves against the new root too
        imageCache_.clear();
    }

    Bundle& Bundle::instance() {
        static Bundle bundle;
        return bundle;
    }

    std::string Bundle::resourcePath(const std::string& relativePath) const {
        std::string path = resourcesDir_ + "/" + relativePath;
        if (fileExists(path)) {
            return path;
        }
        return packaged_ ? detail::localizedResourcePath(executableDir_, relativePath) : std::string();
    }

    std::size_t Bundle::loadFonts(const std::string& relativeDir) const {
        const std::string directory = resourcesDir_ + "/" + relativeDir;
        std::error_code ec;
        if (!std::filesystem::is_directory(directory, ec)) {
            return 0;
        }
        return FontManager::addFontDirectory(directory);
    }

    bool Bundle::loadImage(const std::string& relativePath, BLImage& outImage) const {
        return loadImage(relativePath, outImage, kDefaultSvgRasterSize, kDefaultSvgRasterSize);
    }

    bool Bundle::loadImage(const std::string& relativePath, BLImage& outImage, int width, int height) const {
        std::string path = resourcePath(relativePath);
        if (path.empty()) {
            return false;
        }

        const size_t extLen = std::strlen(".svg");
        // ASCII case-insensitive suffix match (portable - no _stricmp).
        const bool isSvg = path.size() >= extLen && std::equal(path.end() - extLen, path.end(), ".svg", [](char a, char b) {
            return std::tolower(static_cast<unsigned char>(a)) == std::tolower(static_cast<unsigned char>(b));
        });
        if (isSvg) {
            return renderSvgFile(path, width, height, outImage);
        }

        return outImage.read_from_file(path.c_str()) == BL_SUCCESS;
    }

    bool Bundle::loadCachedImage(const std::string& relativePath, BLImage& outImage, int width, int height) const {
        std::string key = relativePath + "@" + std::to_string(width) + "x" + std::to_string(height);

        auto it = imageCache_.find(key);
        if (it != imageCache_.end()) {
            outImage = it->second;
            return true;
        }

        BLImage image;
        if (!loadImage(relativePath, image, width, height)) {
            return false;
        }

        imageCache_.emplace(std::move(key), image);
        outImage = std::move(image);
        return true;
    }

    bool Bundle::loadCachedImage(const std::string& relativePath, BLImage& outImage, int width, int height, BLRgba32 currentColor) const {
        static const std::string kWord = "currentColor";
        char color[8];
        std::snprintf(color, sizeof(color), "#%02x%02x%02x", currentColor.r(), currentColor.g(), currentColor.b());
        const std::string key = relativePath + "@" + std::to_string(width) + "x" + std::to_string(height) + color;
        const auto found = imageCache_.find(key);
        if (found != imageCache_.end()) {
            outImage = found->second;
            return true;
        }

        const std::string extension = relativePath.size() >= 4 ? relativePath.substr(relativePath.size() - 4) : std::string();
        std::string text = extension == ".svg" || extension == ".SVG" ? loadTextFile(relativePath) : std::string();
        std::size_t at = text.find(kWord);
        if (at == std::string::npos) {
            return loadCachedImage(relativePath, outImage, width, height);   // its own colors
        }
        for (; at != std::string::npos; at = text.find(kWord, at)) {
            text.replace(at, kWord.size(), color);
        }
        BLImage image;
        if (!renderSvgText(text, width, height, image)) {
            return false;
        }
        imageCache_.emplace(key, image);
        outImage = std::move(image);
        return true;
    }

    std::string Bundle::loadTextFile(const std::string& relativePath) const {
        std::string path = resourcePath(relativePath);
        if (path.empty()) {
            return std::string();
        }

        std::ifstream file(std::filesystem::u8path(path), std::ios::binary);
        if (!file) {
            return std::string();
        }

        std::ostringstream contents;
        contents << file.rdbuf();
        return contents.str();
    }

    // Shared by loadFrame()/loadRootView()/loadView() below - loads
    // "<name>.newui" (resolved via loadTextFile(), so relativePath is
    // exactly a Bundle-relative name, no extension) and parses it into
    // outReader.doc. Returns false (outReader.doc left however
    // json5::from_string() leaves a failed parse) if the file doesn't
    // resolve or isn't valid JSON5.
    bool Bundle::parseNewuiFile(const std::string& name, reflection::ObjectReader& outReader) const {
        std::string text = loadTextFile(name + ".newui");
        if (text.empty()) {
            return false;
        }
        return !json5::from_string(text, outReader.doc);
    }

    View* Bundle::loadView(const std::string& name) const {
        if (name.empty()) {
            return nullptr;
        }

        reflection::ObjectReader reader;
        if (!parseNewuiFile(name, reader)) {
            return nullptr;
        }

        return reader.readNew<View>();
    }

    bool Bundle::writeTextFile(const std::string& relativePath, const std::string& contents) const {
        if (packaged_) {
            return false;
        }

        std::error_code ec;
        std::filesystem::create_directory(std::filesystem::u8path(resourcesDir_), ec);  // idempotent - already-exists is fine, checked next via the actual write

        std::ofstream file(std::filesystem::u8path(resourcesDir_ + "/" + relativePath), std::ios::binary | std::ios::trunc);
        if (!file) {
            return false;
        }
        file << contents;
        return bool(file);
    }

    bool Bundle::writeView(View& view, const std::string& name, bool writeDefaults) const {
        if (name.empty()) {
            return false;
        }

        const reflection::Class* clazz = reflection::classinfo(typeid(view));
        if (clazz == nullptr) {
            return false;
        }

        reflection::ObjectWriter writer;
        writer.setWriteDefaults(writeDefaults);
        writer.plan(clazz, &view);
        clazz->write(&view, &writer, std::string());

        return writeTextFile(name + ".newui", json5::to_string(writer.doc));
    }

    void Bundle::ensureInfoLoaded() const {
        if (infoLoaded_) {
            return;
        }
        infoLoaded_ = true;
        appName_.clear();
        appVersion_.clear();
        company_.clear();
        identifier_.clear();

        if (packaged_) {
            detail::readPackageInfo(executableDir_, appName_, appVersion_, company_);
            return;
        }

        json5::document doc;
        std::ifstream file(std::filesystem::u8path(executableDir_ + "/Info.json"), std::ios::binary);
        std::ostringstream info;
        info << file.rdbuf();
        if (!file || json5::from_string(info.str(), doc)) {
            return;  // missing or unparseable - appName_/appVersion_ stay ""
        }

        appName_ = doc["name"].get_c_str("");
        appVersion_ = doc["version"].get_c_str("");
        company_ = doc["company"].get_c_str("");
        identifier_ = doc["identifier"].get_c_str("");
    }

    const std::string& Bundle::appIdentifier() const {
        ensureInfoLoaded();
        return identifier_;
    }

    const std::string& Bundle::company() const {
        ensureInfoLoaded();
        return company_;
    }

    const std::string& Bundle::appName() const {
        ensureInfoLoaded();
        if (!appName_.empty()) {
            return appName_;
        }
        // detail::applicationName() (Application::getName()) returns by value, and appName_ must stay
        // untouched (it's the "did Info.json provide one" signal) - so the
        // live fallback goes into its own scratch member instead, purely
        // to give this by-reference return something to point at that
        // outlives the call.
        resolvedAppName_ = detail::applicationName();
        return resolvedAppName_;
    }

    const std::string& Bundle::appVersion() const {
        ensureInfoLoaded();
        return appVersion_;
    }

}
