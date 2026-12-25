// The Windows half of Bundle: where the executable is, and the application's name.
#include "../bundle_platform.h"
#include "newui/application.h"
#include "newui/win32/winheaders.h"
#include "newui/utils.h"

#include <vector>

namespace newui {
namespace detail {

    // GetModuleFileNameW's buffer-too-small signal is "returned length ==
    // buffer size" (and, since Vista, ERROR_INSUFFICIENT_BUFFER) - grow
    // and retry rather than guessing a size upfront.
    std::string executablePath() {
        std::vector<wchar_t> buffer(MAX_PATH);

        for (;;) {
            DWORD len = ::GetModuleFileNameW(nullptr, buffer.data(), DWORD(buffer.size()));
            if (len == 0) {
                return std::string();
            }
            if (len < buffer.size()) {
                return wideToUtf8(std::wstring(buffer.data(), len));
            }
            if (buffer.size() > 32768) {
                return std::string();  // pathological - bail rather than growing forever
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
