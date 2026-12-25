#include "newui/utils.h"

#include <cstdlib>

namespace newui {

	std::string environmentVariable(const std::string& name) {
		wchar_t* value = nullptr;
		size_t length = 0;
		std::string result;
		if (::_wdupenv_s(&value, &length, utf8ToWide(name).c_str()) == 0 && value != nullptr) {
			result = wideToUtf8(value);
		}
		std::free(value);
		return result;
	}

}
