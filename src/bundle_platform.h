#pragma once

// Internal (not installed): what each platform supplies to Bundle (src/bundle.cpp).

#include <string>

namespace newui {
namespace detail {

    // Full path of the running executable, or empty if the system won't say.
    std::string executablePath();

    // The running Application's name: Bundle::appName()'s fallback when Info.json gives none.
    std::string applicationName();

}  // namespace detail
}  // namespace newui
