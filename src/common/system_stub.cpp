// The parts of system.h that iOS, headless Linux and Wayland cannot answer: a Wayland client sees neither the keyboard while another
// program has it nor where screens lie.
#include "newui/system.h"

namespace newui {

    bool isKeyDown(std::uint32_t) { return false; }
    bool isApplicationActive() { return false; }
    std::vector<Screen> screens() { return {}; }

}
