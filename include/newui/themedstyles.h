#pragma once

// The Themed*/Fluent* style family controls.h exposes: uxtheme-backed on Windows, plain state holders elsewhere.
#if defined(_WIN32)
#include "newui/win32/themedstyles.h"
#else
#include "newui/apple/themedstyles.h"
#endif
