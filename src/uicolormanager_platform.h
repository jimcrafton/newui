#pragma once

// Internal (not installed): what each platform supplies to UIColorManager (src/uicolormanager.cpp).

#include "newui/uicolormanager.h"

namespace newui {
namespace detail {

    // The system's own Light/Dark setting (an override is handled by the caller).
    bool systemIsDarkMode();

    // The color for role when the host hasn't overridden it, already adjusted for UIColorManager::isDarkMode().
    Color platformColorFor(UIColorRole role);

    // The dark mode override changed.
    void darkModeChanged();

}  // namespace detail
}  // namespace newui
