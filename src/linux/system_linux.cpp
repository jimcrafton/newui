// The Linux half of system.h that needs no display server (the rest: src/common/system_stub.cpp).
#include "newui/system.h"
#include "../system_platform.h"

#include <filesystem>
#include <fstream>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

extern char** environ;

namespace newui {

    std::size_t processMemoryBytes() {
        std::ifstream file("/proc/self/statm");
        std::size_t total = 0, resident = 0;
        return file >> total >> resident ? resident * std::size_t(::sysconf(_SC_PAGESIZE)) : 0;
    }

    unsigned processThreadCount() {
        unsigned threads = 0;
        std::error_code error;
        for (std::filesystem::directory_iterator at("/proc/self/task", error), end; !error && at != end; at.increment(error)) {
            ++threads;
        }
        return threads;
    }

    namespace detail {

        bool openNativeFolder(const std::string& path) {
            std::string program = "xdg-open", folder = path;
            char* const arguments[] = {program.data(), folder.data(), nullptr};
            pid_t child = 0;
            int status = 0;
            // xdg-open hands the folder to the desktop and ends.
            return ::posix_spawnp(&child, "xdg-open", nullptr, nullptr, arguments, environ) == 0 &&
                   ::waitpid(child, &status, 0) == child && WIFEXITED(status) && WEXITSTATUS(status) == 0;
        }

    }

}
