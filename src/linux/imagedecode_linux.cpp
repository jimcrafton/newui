#include "../imagedecode_platform.h"

namespace newui::detail {

    bool decodeImageNative(const void*, std::size_t, BLImage&, int&) { return false; }
    bool decodeInksNative(const void*, std::size_t, std::vector<std::uint8_t>&, int&, int&) { return false; }

}
