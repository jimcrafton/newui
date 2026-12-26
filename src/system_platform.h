#pragma once
// What system.cpp asks each platform for (src/win32, src/macos, src/linux, src/apple for iOS). The rest of system.h is implemented there
// directly, or in src/common/system_stub.cpp. Internal: not installed with the public headers.
#include <string>

namespace newui {

    namespace detail {

        bool openNativeFolder(const std::string& path);

    }

}
