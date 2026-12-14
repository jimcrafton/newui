// themedata_platform.h off Windows: no native theme parts, so nothing to name.
#include "../themedata_platform.h"

namespace newui {

    namespace detail {

        const std::unordered_map<std::string, int>& themePartNames() {
            static const std::unordered_map<std::string, int> none;
            return none;
        }

        const std::unordered_map<std::string, int>& themeStateNames() {
            static const std::unordered_map<std::string, int> none;
            return none;
        }

    }

}
