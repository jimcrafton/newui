// The Apple half of Bundle. A program inside a .app (Contents/MacOS/<exe> on macOS, <app>/<exe> on iOS) gets its resources
// and metadata from CFBundle; anything else (tests, command-line builds) is laid out like a Windows program.
#include "../bundle_platform.h"

#include "newui/application.h"

#include <CoreFoundation/CoreFoundation.h>
#include <TargetConditionals.h>
#include <mach-o/dyld.h>

#include <cstdint>
#include <filesystem>
#include <vector>

namespace newui {
namespace detail {

    namespace {

        template<typename T>
        struct Owned {
            T ref;
            explicit Owned(T r) : ref(r) {}
            ~Owned() { if (ref != nullptr) CFRelease(ref); }
            Owned(const Owned&) = delete;
            Owned& operator=(const Owned&) = delete;
        };

        CFStringRef cfString(const std::string& s) {
            return CFStringCreateWithCString(kCFAllocatorDefault, s.c_str(), kCFStringEncodingUTF8);
        }

        std::string toString(CFStringRef s) {
            if (s == nullptr) {
                return std::string();
            }
            std::vector<char> buffer(CFStringGetMaximumSizeForEncoding(CFStringGetLength(s), kCFStringEncodingUTF8) + 1, '\0');
            return CFStringGetCString(s, buffer.data(), CFIndex(buffer.size()), kCFStringEncodingUTF8)
                ? std::string(buffer.data()) : std::string();
        }

        std::string pathOf(CFURLRef url) {
            UInt8 buffer[4096] = {};
            return url != nullptr && CFURLGetFileSystemRepresentation(url, true, buffer, sizeof(buffer))
                ? std::string(reinterpret_cast<const char*>(buffer)) : std::string();
        }

        // The .app directory around executableDir, or empty.
        std::filesystem::path appDirectory(const std::string& executableDir) {
            std::filesystem::path dir(executableDir);
#if TARGET_OS_IPHONE
            return dir.extension() == ".app" ? dir : std::filesystem::path();
#else
            if (dir.filename() != "MacOS" || dir.parent_path().filename() != "Contents") {
                return {};
            }
            const std::filesystem::path app = dir.parent_path().parent_path();
            return app.extension() == ".app" ? app : std::filesystem::path();
#endif
        }

        CFBundleRef createBundle(const std::string& executableDir) {
            const std::string app = appDirectory(executableDir).string();
            if (app.empty()) {
                return nullptr;
            }
            Owned<CFURLRef> url(CFURLCreateFromFileSystemRepresentation(kCFAllocatorDefault,
                reinterpret_cast<const UInt8*>(app.c_str()), CFIndex(app.size()), true));
            return url.ref != nullptr ? CFBundleCreate(kCFAllocatorDefault, url.ref) : nullptr;
        }

        std::string infoString(CFBundleRef bundle, CFStringRef key) {
            CFTypeRef value = CFBundleGetValueForInfoDictionaryKey(bundle, key);   // localized, if InfoPlist.strings says so
            return value != nullptr && CFGetTypeID(value) == CFStringGetTypeID()
                ? toString(static_cast<CFStringRef>(value)) : std::string();
        }

    }

    std::string executablePath() {
        std::uint32_t size = 0;
        _NSGetExecutablePath(nullptr, &size);   // reports the size needed
        std::vector<char> buffer(size + 1, '\0');
        if (_NSGetExecutablePath(buffer.data(), &size) != 0) {
            return std::string();
        }
        // It can contain "./" or a symlink, which would hide the bundle layout.
        std::error_code ec;
        const std::filesystem::path real = std::filesystem::canonical(buffer.data(), ec);
        return ec ? std::string(buffer.data()) : real.string();
    }

    BundleLayout bundleLayout(const std::string& executableDir) {
        Owned<CFBundleRef> bundle(createBundle(executableDir));
        if (bundle.ref == nullptr) {
            return { executableDir + "/Resources", false };
        }
        const std::filesystem::path app = appDirectory(executableDir);
#if TARGET_OS_IPHONE
        return { app.string(), true };
#else
        return { (app / "Contents" / "Resources").string(), true };
#endif
    }

    void readPackageInfo(const std::string& executableDir, std::string& name, std::string& version, std::string& company) {
        Owned<CFBundleRef> bundle(createBundle(executableDir));
        if (bundle.ref == nullptr) {
            return;
        }
        name = infoString(bundle.ref, CFSTR("CFBundleDisplayName"));
        if (name.empty()) {
            name = infoString(bundle.ref, kCFBundleNameKey);
        }
        version = infoString(bundle.ref, CFSTR("CFBundleShortVersionString"));
        company = infoString(bundle.ref, CFSTR("NewuiCompanyName"));
    }

    std::string localizedResourcePath(const std::string& executableDir, const std::string& relativePath) {
        Owned<CFBundleRef> bundle(createBundle(executableDir));
        if (bundle.ref == nullptr) {
            return std::string();
        }
        const std::filesystem::path path(relativePath);
        Owned<CFStringRef> file(cfString(path.filename().string()));
        Owned<CFStringRef> folder(path.has_parent_path() ? cfString(path.parent_path().string()) : nullptr);
        Owned<CFURLRef> url(CFBundleCopyResourceURL(bundle.ref, file.ref, nullptr, folder.ref));
        return pathOf(url.ref);
    }

    std::string applicationName() { return Application::instance().getName(); }

}  // namespace detail
}  // namespace newui
