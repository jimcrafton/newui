// Stand-in for iOS and headless Linux (macOS: src/macos/displaymetrics_macos.mm): every window is at the baseline.
#include "newui/displayunit.h"

namespace newui {

    DisplayMetrics DisplayMetrics::forWindow(NativeWindowHandle) { return forDpi(kBaselineDpi); }

}
