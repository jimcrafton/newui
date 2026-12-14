#pragma once

// The Themed*/Fluent* style family controls.h exposes: uxtheme-backed on Windows, plain state holders elsewhere
// (drawn by src/apple/themedstyles_apple.cpp on Apple platforms).
#if defined(_WIN32)
#include "newui/win32/themedstyles.h"
#else
#include "newui/generic/themedstyles.h"
#endif
