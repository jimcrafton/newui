#include "../imagedecode_platform.h"

namespace newui::detail {

    bool decodeImageNative(const void*, std::size_t, BLImage&, int&) { return false; }

}
