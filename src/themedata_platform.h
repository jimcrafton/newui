#pragma once
// What shared themedata.cpp needs from the platform: the symbolic part/state names a theme JSON file may use, mapped to the native
// integer ids ThemedViewStyle subclasses ask for. Windows: the <vssym32.h> symbols (src/win32/themedata_win32.cpp). Apple has no
// native theme parts, so its tables are empty (src/generic/themedata_generic.cpp). Internal: not installed with the public headers.
#include <string>
#include <unordered_map>

namespace newui {

    namespace detail {

        const std::unordered_map<std::string, int>& themePartNames();
        const std::unordered_map<std::string, int>& themeStateNames();

    }

}
