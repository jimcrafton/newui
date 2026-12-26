#include "newui/system.h"

#include "bundle_platform.h"
#include "system_platform.h"

#include <utility>

namespace newui {

    namespace {

        std::function<bool(const std::string&)>& folderOpener() {
            static std::function<bool(const std::string&)> opener;
            return opener;
        }

    }

    std::string executablePath() { return detail::executablePath(); }

    bool openFolder(const std::string& path) {
        return folderOpener() ? folderOpener()(path) : detail::openNativeFolder(path);
    }

    void setFolderOpener(std::function<bool(const std::string&)> opener) { folderOpener() = std::move(opener); }

}
