// environmentVariable() off Windows: the C library's getenv.
#include "newui/utils.h"

#include <cstdlib>

namespace newui {

    std::string environmentVariable(const std::string& name) {
        const char* value = std::getenv(name.c_str());
        return value != nullptr ? std::string(value) : std::string();
    }

}
