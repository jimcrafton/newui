// The Apple half of Bundle: where the executable is. Resources/ and Info.json are looked for beside it, as on
// Windows. TODO(macport): use CFBundle's resource directory once apps are packaged as .app bundles.
#include "../bundle_platform.h"

#include <mach-o/dyld.h>

#include <cstdint>
#include <vector>

namespace newui {
namespace detail {

    std::string executablePath() {
        std::uint32_t size = 0;
        _NSGetExecutablePath(nullptr, &size);   // reports the size needed
        std::vector<char> buffer(size + 1, '\0');
        return _NSGetExecutablePath(buffer.data(), &size) == 0 ? std::string(buffer.data()) : std::string();
    }

    // TODO(macport): Application doesn't exist here yet.
    std::string applicationName() { return std::string(); }

}  // namespace detail
}  // namespace newui
