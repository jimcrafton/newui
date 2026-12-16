// The fonts libnewui carries on Linux: Selawik, the UI font (3rdparty/selawik/README.md). The files are compiled in with
// .incbin and handed to FontManager as sealed memory files, /proc/self/fd/N, so the path-based loading every other font
// goes through (Blend2D maps the file) works unchanged, and no app has to ship or find them.
#include "../fontmanager_platform.h"

#include <sys/mman.h>
#include <fcntl.h>
#include <unistd.h>

#include <cstddef>
#include <string>
#include <vector>

// NEWUI_SELAWIK_DIR: the absolute path of 3rdparty/selawik (CMakeLists.txt).
#define NEWUI_INCBIN(symbol, file)                                                                                    \
    __asm__(".section .rodata\n"                                                                                      \
            ".balign 16\n"                                                                                            \
            ".global " #symbol "\n"                                                                                   \
            ".hidden " #symbol "\n"                                                                                   \
            #symbol ":\n"                                                                                             \
            ".incbin \"" NEWUI_SELAWIK_DIR "/" file "\"\n"                                                            \
            ".global " #symbol "_end\n"                                                                               \
            ".hidden " #symbol "_end\n"                                                                               \
            #symbol "_end:\n"                                                                                         \
            ".previous\n");                                                                                           \
    extern "C" const unsigned char symbol[];                                                                          \
    extern "C" const unsigned char symbol##_end[];

NEWUI_INCBIN(newui_selawik_regular, "selawk.ttf")
NEWUI_INCBIN(newui_selawik_semilight, "selawksl.ttf")
NEWUI_INCBIN(newui_selawik_light, "selawkl.ttf")
NEWUI_INCBIN(newui_selawik_semibold, "selawksb.ttf")
NEWUI_INCBIN(newui_selawik_bold, "selawkb.ttf")

namespace newui {

namespace detail {

    namespace {

        struct BundledFont {
            const unsigned char* begin;
            const unsigned char* end;
            const char* name;    // what FontManager resolves it by
            const char* alias;   // another name it answers to, or null
        };

        // A sealed in-memory file holding [begin, end); its /proc/self/fd path, or empty. The fd stays open for the life
        // of the process: the path is how the face is found and loaded.
        std::string memoryFile(const char* name, const unsigned char* begin, const unsigned char* end) {
            const int fd = memfd_create(name, MFD_CLOEXEC | MFD_ALLOW_SEALING);
            if (fd < 0) {
                return std::string();
            }
            std::size_t done = 0;
            const std::size_t size = static_cast<std::size_t>(end - begin);
            while (done < size) {
                const ssize_t n = ::write(fd, begin + done, size - done);
                if (n <= 0) {
                    ::close(fd);
                    return std::string();
                }
                done += static_cast<std::size_t>(n);
            }
            fcntl(fd, F_ADD_SEALS, F_SEAL_SHRINK | F_SEAL_GROW | F_SEAL_WRITE | F_SEAL_SEAL);
            return "/proc/self/fd/" + std::to_string(fd);
        }

    }

    // Ahead of the installed fonts (fontmanager_linux.cpp), so "Selawik" is this copy even where one is installed.
    void enumerateBundledFonts(std::vector<SystemFontCandidate>& candidates) {
        static const BundledFont fonts[] = {
            { newui_selawik_regular, newui_selawik_regular_end, "Selawik", "Selawik Regular" },
            { newui_selawik_semilight, newui_selawik_semilight_end, "Selawik Semilight", nullptr },
            { newui_selawik_light, newui_selawik_light_end, "Selawik Light", nullptr },
            { newui_selawik_semibold, newui_selawik_semibold_end, "Selawik Semibold", nullptr },
            { newui_selawik_bold, newui_selawik_bold_end, "Selawik Bold", nullptr },
        };
        // Made once: listFonts() and name lookups share the index, but a second enumeration must not leak fds.
        static const std::vector<std::string> paths = [] {
            std::vector<std::string> result;
            for (const BundledFont& font : fonts) {
                result.push_back(memoryFile(font.name, font.begin, font.end));
            }
            return result;
        }();
        for (std::size_t i = 0; i < paths.size(); ++i) {
            if (paths[i].empty()) {
                continue;
            }
            SystemFontCandidate candidate;
            candidate.info.name = fonts[i].name;
            candidate.info.filePath = paths[i];
            candidate.info.bundled = true;
            if (fonts[i].alias != nullptr) {
                candidate.aliases.push_back(fonts[i].alias);
            }
            candidates.push_back(std::move(candidate));
        }
    }

}  // namespace detail

}  // namespace newui
