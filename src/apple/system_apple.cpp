// The half of system.h macOS and iOS share. The Mac's windows, keys and screens: src/macos/system_macos.mm; iOS: src/common/system_stub.cpp.
#include "newui/system.h"
#include "../system_platform.h"

#include <TargetConditionals.h>
#include <mach/mach.h>

namespace newui {

    std::size_t processMemoryBytes() {
        mach_task_basic_info info = {};
        mach_msg_type_number_t count = MACH_TASK_BASIC_INFO_COUNT;
        const kern_return_t result = ::task_info(mach_task_self(), MACH_TASK_BASIC_INFO, reinterpret_cast<task_info_t>(&info), &count);
        return result == KERN_SUCCESS ? std::size_t(info.resident_size) : 0;
    }

    unsigned processThreadCount() {
        thread_act_array_t threads = nullptr;
        mach_msg_type_number_t count = 0;
        if (::task_threads(mach_task_self(), &threads, &count) != KERN_SUCCESS) {
            return 0;
        }
        for (mach_msg_type_number_t i = 0; i < count; ++i) {
            ::mach_port_deallocate(mach_task_self(), threads[i]);
        }
        ::vm_deallocate(mach_task_self(), reinterpret_cast<vm_address_t>(threads), count * sizeof(thread_act_t));
        return count;
    }

#if TARGET_OS_IPHONE
    namespace detail {
        bool openNativeFolder(const std::string&) { return false; }
    }
#endif

}
