#pragma once

// Internal (not installed): what each platform supplies to Bundle (src/bundle.cpp).

#include <string>

namespace newui {
namespace detail {

    // Full path of the running executable, or empty if the system won't say.
    std::string executablePath();

    // Where an application rooted at executableDir keeps its resources. packaged: it is inside an Apple .app bundle,
    // whose metadata is Info.plist and whose contents are read-only (writing would break the code signature).
    struct BundleLayout {
        std::string resourcesDir;
        bool packaged = false;
    };
    BundleLayout bundleLayout(const std::string& executableDir);

    // Info.plist's name, version and company (empty when absent). Only for a packaged layout.
    void readPackageInfo(const std::string& executableDir, std::string& name, std::string& version, std::string& company);

    // A packaged app's copy of relativePath in the user's language (a .lproj folder), or empty.
    std::string localizedResourcePath(const std::string& executableDir, const std::string& relativePath);

    // The running Application's name: Bundle::appName()'s fallback when the metadata gives none.
    std::string applicationName();

}  // namespace detail
}  // namespace newui
