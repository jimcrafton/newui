// ClipboardManager on iOS and headless Linux: an in-process clipboard (copy/paste works inside the app, and the contract matches the Windows
// one - a new set replaces the previous content, "text/plain" is null-terminated UTF-16 bytes).
// macOS has the real pasteboard (src/macos/clipboardmgr_macos.mm); iOS still needs UIPasteboard, Linux the Wayland data device.
#include "newui/clipboardmgr.h"
#include "newui/dibimage.h"

#include <map>
#include <mutex>

namespace newui {

    namespace {
        struct Store {
            std::mutex mutex;
            std::map<std::wstring, std::vector<std::uint8_t>> data;   // by mime type
            std::vector<std::wstring> files;
            ClipboardManager::DropEffect effect = ClipboardManager::DropEffect::Copy;
            BLImage image;
            ClipboardFormat nextFormat = 0xC000;   // like Windows' registered-format range
        };
        Store& store() {
            static Store s;
            return s;
        }
        void clearContent(Store& s) {
            s.data.clear();
            s.files.clear();
            s.image.reset();
            s.effect = ClipboardManager::DropEffect::Copy;
        }
    }

    ClipboardManager::ClipboardManager() = default;

    ClipboardManager& ClipboardManager::instance() {
        static ClipboardManager manager;
        return manager;
    }

    void ClipboardManager::registerStandardMappings() {}

    ClipboardFormat ClipboardManager::registerCustomFormat(const std::wstring& formatName) {
        return getOrRegisterFormat(formatName);
    }

    ClipboardFormat ClipboardManager::getOrRegisterFormat(const std::wstring& mimeType) {
        if (mimeType.empty()) {
            return 0;
        }
        ClipboardManager& m = instance();
        Store& s = store();
        std::lock_guard<std::mutex> lock(s.mutex);
        auto it = m.mimeToFormat_.find(mimeType);
        if (it != m.mimeToFormat_.end()) {
            return it->second;
        }
        const ClipboardFormat id = s.nextFormat++;
        m.mimeToFormat_[mimeType] = id;
        m.formatToMime_[id] = mimeType;
        return id;
    }

    std::wstring ClipboardManager::formatName(ClipboardFormat formatId) {
        ClipboardManager& m = instance();
        std::lock_guard<std::mutex> lock(store().mutex);
        auto it = m.formatToMime_.find(formatId);
        return it == m.formatToMime_.end() ? std::wstring() : it->second;
    }

    // No primary selection on this platform (clipboardmgr.h).
    bool ClipboardManager::hasPrimarySelection() { return false; }
    void ClipboardManager::setPrimaryText(const std::u16string&, View*) {}
    bool ClipboardManager::getPrimaryText(std::u16string&) { return false; }

    std::vector<std::uint8_t> ClipboardManager::textMimeData(const std::u16string& text) {
        const auto* bytes = reinterpret_cast<const std::uint8_t*>(text.c_str());
        return std::vector<std::uint8_t>(bytes, bytes + (text.size() + 1) * sizeof(char16_t));
    }

    bool ClipboardManager::setText(const std::u16string& text, View*) {
        return setMimeData(L"text/plain", textMimeData(text));
    }

    bool ClipboardManager::getText(std::u16string& outText) {
        std::vector<std::uint8_t> bytes;
        if (!getMimeData(L"text/plain", bytes) || bytes.size() < sizeof(char16_t)) {
            return false;
        }
        const auto* chars = reinterpret_cast<const char16_t*>(bytes.data());
        std::size_t n = bytes.size() / sizeof(char16_t);
        while (n > 0 && chars[n - 1] == u'\0') { --n; }   // the terminator
        outText.assign(chars, n);
        return true;
    }

    bool ClipboardManager::setMimeData(const std::wstring& mimeType, const std::vector<std::uint8_t>& data, View*) {
        if (getOrRegisterFormat(mimeType) == 0) {
            return false;
        }
        Store& s = store();
        std::lock_guard<std::mutex> lock(s.mutex);
        clearContent(s);
        s.data[mimeType] = data;
        return true;
    }

    bool ClipboardManager::setMimeDataSet(const std::vector<MimeData>& items, View*) {
        for (const auto& item : items) {
            if (getOrRegisterFormat(item.first) == 0) {
                return false;
            }
        }
        Store& s = store();
        std::lock_guard<std::mutex> lock(s.mutex);
        clearContent(s);
        for (const auto& item : items) {
            s.data[item.first] = item.second;
        }
        return true;
    }

    bool ClipboardManager::getMimeData(const std::wstring& mimeType, std::vector<std::uint8_t>& outData) {
        const ClipboardFormat format = getOrRegisterFormat(mimeType);
        if (format == 0) {
            return false;
        }
        DelayedRenderer renderer;
        {
            ClipboardManager& m = instance();
            Store& s = store();
            std::lock_guard<std::mutex> lock(s.mutex);
            auto it = s.data.find(mimeType);
            if (it != s.data.end()) {
                outData = it->second;
                return true;
            }
            auto r = m.delayedRenderers_.find(format);
            if (r == m.delayedRenderers_.end()) {
                return false;
            }
            renderer = r->second;
        }
        outData = renderer();   // outside the lock: it may call back into the clipboard
        return true;
    }

    std::vector<std::wstring> ClipboardManager::getAvailableMimeTypes() {
        ClipboardManager& m = instance();
        Store& s = store();
        std::lock_guard<std::mutex> lock(s.mutex);
        std::vector<std::wstring> out;
        for (const auto& entry : s.data) { out.push_back(entry.first); }
        for (const auto& entry : m.delayedRenderers_) {
            auto name = m.formatToMime_.find(entry.first);
            if (name != m.formatToMime_.end() && s.data.find(name->second) == s.data.end()) { out.push_back(name->second); }
        }
        return out;
    }

    bool ClipboardManager::setCustomData(ClipboardFormat format, const std::vector<std::uint8_t>& data, View* owner) {
        const std::wstring name = formatName(format);
        return !name.empty() && setMimeData(name, data, owner);
    }

    bool ClipboardManager::getCustomData(ClipboardFormat format, std::vector<std::uint8_t>& outData) {
        const std::wstring name = formatName(format);
        return !name.empty() && getMimeData(name, outData);
    }

    bool ClipboardManager::setDelayedRenderer(ClipboardFormat format, DelayedRenderer renderer, View*) {
        if (!renderer || formatName(format).empty()) {
            return false;
        }
        ClipboardManager& m = instance();
        Store& s = store();
        std::lock_guard<std::mutex> lock(s.mutex);
        clearContent(s);
        m.delayedRenderers_[format] = std::move(renderer);
        return true;
    }

    void ClipboardManager::clearDelayedRenderer(ClipboardFormat format) {
        ClipboardManager& m = instance();
        std::lock_guard<std::mutex> lock(store().mutex);
        m.delayedRenderers_.erase(format);
    }

    void ClipboardManager::handleRenderFormat(ClipboardFormat) {}
    void ClipboardManager::handleRenderAllFormats(NativeWindowHandle) {}

    bool ClipboardManager::setFileList(const std::vector<std::wstring>& paths, DropEffect effect, View*) {
        Store& s = store();
        std::lock_guard<std::mutex> lock(s.mutex);
        clearContent(s);
        s.files = paths;
        s.effect = effect;
        return true;
    }

    bool ClipboardManager::getFileList(std::vector<std::wstring>& outPaths) {
        Store& s = store();
        std::lock_guard<std::mutex> lock(s.mutex);
        if (s.files.empty()) {
            return false;
        }
        outPaths = s.files;
        return true;
    }

    ClipboardManager::DropEffect ClipboardManager::getPreferredDropEffect() {
        Store& s = store();
        std::lock_guard<std::mutex> lock(s.mutex);
        return s.files.empty() ? DropEffect::None : s.effect;
    }

    bool ClipboardManager::setImage(const BLImage& image, View*) {
        if (image.is_empty()) {
            return false;
        }
        Store& s = store();
        std::lock_guard<std::mutex> lock(s.mutex);
        clearContent(s);
        s.image = image;
        return true;
    }

    bool ClipboardManager::getImage(BLImage& outImage) {
        Store& s = store();
        std::lock_guard<std::mutex> lock(s.mutex);
        if (s.image.is_empty()) {
            return false;
        }
        outImage = s.image;
        return true;
    }

}
