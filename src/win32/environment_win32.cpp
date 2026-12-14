#include "newui/utils.h"

#include <cstdlib>

namespace newui {

	std::string environmentVariable(const std::string& name) {
		char* value = nullptr;
		size_t length = 0;
		std::string result;
		if (::_dupenv_s(&value, &length, name.c_str()) == 0 && value != nullptr) {
			result = value;
		}
		std::free(value);
		return result;
	}

}
