// TODO(macport): take the scale from the window's backingScaleFactor. Until then every window is at the baseline.
#include "newui/displayunit.h"

namespace newui {

    DisplayMetrics DisplayMetrics::forWindow(NativeWindowHandle) { return forDpi(kBaselineDpi); }

}
