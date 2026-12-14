// Stand-in for iOS and headless Linux until they have native views: screen conversions need the hosting window, so these
// abort rather than return wrong points. (macOS: src/macos/view_macos.mm.)
#include "newui/view.h"
#include "newui/utils.h"

#include <cstdio>
#include <cstdlib>

namespace newui {

    namespace {
        [[noreturn]] void notImplemented(const char* what) {
            std::fprintf(stderr, "newui: %s is not implemented on this platform yet\n", what);
            std::abort();
        }
    }

    Point View::localToScreen(const Point&) const { notImplemented("View::localToScreen"); }
    Point View::screenToLocal(const Point&) const { notImplemented("View::screenToLocal"); }

    std::uint32_t currentKeyModifiers() { return 0; }

}
