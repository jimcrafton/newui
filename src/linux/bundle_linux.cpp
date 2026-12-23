// The Linux half of Bundle: laid out like a Windows program, Resources/ and Info.json next to the executable
// (docs/linux-wayland-port-plan.md 7.17).
#include "../bundle_platform.h"
#include "newui/application.h"

#include <unistd.h>

#include <vector>

namespace newui {
namespace detail {

    // /proc/self/exe is a symlink to the running program; readlink doesn't say how long it is, so grow and retry.
    std::string executablePath() {
        std::vector<char> buffer(256);
        for (;;) {
            const ssize_t length = ::readlink("/proc/self/exe", buffer.data(), buffer.size());
            if (length < 0) {
                return std::string();
            }
            if (static_cast<std::size_t>(length) < buffer.size()) {
                return std::string(buffer.data(), static_cast<std::size_t>(length));
            }
            if (buffer.size() > 65536) {
                return std::string();
            }
            buffer.resize(buffer.size() * 2);
        }
    }

    BundleLayout bundleLayout(const std::string& executableDir) {
        return { executableDir + "/Resources", false };
    }

    void readPackageInfo(const std::string&, std::string&, std::string&, std::string&) {}

    std::string localizedResourcePath(const std::string&, const std::string&) { return std::string(); }

    std::string applicationName() {
        return Application::instance().getName();
    }

}  // namespace detail
}  // namespace newui
