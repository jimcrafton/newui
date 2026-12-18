// The Wayland ClipboardManager (docs/linux-wayland-port-plan.md 7.15), with the contract of the Windows and Mac ones:
// a new set replaces the previous content, "text/plain" is null-terminated UTF-16 bytes at the API, delayed renderers
// run only when somebody asks for their format.
//
// What the app sets is kept here and offered to the desktop through a wl_data_source (wl_data_device.set_selection,
// with the serial of the latest key or button press: the compositor ignores a selection not made from user input).
// While the selection is ours, reads are answered from what was kept, so copy and paste inside the app needs no round
// trip (and works without a compositor, or when the compositor refused the selection: injected test input has no
// serial). The selection is ours from our set until the compositor announces another one; our offers carry a private
// marker type to tell them apart. Another program's selection is read through its wl_data_offer: receive into a pipe,
// read with a timeout.
//
// NEWUI_CLIPBOARD=private keeps the clipboard in the app (no data device): the unit tests set it.
//
// The primary selection (zwp_primary_selection_v1: text selected anywhere, pasted with a middle click) works the same
// way, text only: the text controls set it from their selection. Where the compositor lacks it (WSLg) it stays in the app.
//
// TODO(linuxport): sending blocks until the reader has everything (fine for text; a big image stalls the app while a
// slow reader takes it).
//
// Wire types: "text/plain" is offered as text/plain;charset=utf-8, UTF8_STRING, text/plain, STRING and TEXT (UTF-8; the
// last ones for X programs through Xwayland); application/x-file-list as text/uri-list and GNOME Files'
// x-special/gnome-copied-files (which carries cut or copy); every other mime type as itself. An image is PNG
// (image/png), as on the Mac, also offered as image/bmp (made when asked for) for Windows programs through WSLg.
#include "clipboard_wayland.h"
#include "dragndrop_wayland.h"
#include "wayland.h"
#include "../portal_linux.h"
#include "primary-selection-unstable-v1-client-protocol.h"

#include "newui/clipboardmgr.h"
#include "newui/utils.h"

#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <map>
#include <mutex>
#include <string>

namespace newui {

    namespace {

        const wchar_t* const kFileListMime = L"application/x-file-list";
        const char* const kTextTypes[] = { "text/plain;charset=utf-8", "UTF8_STRING", "text/plain", "STRING", "TEXT" };
        const char* const kUriList = "text/uri-list";
        const char* const kGnomeFiles = "x-special/gnome-copied-files";
        constexpr int kReadTimeoutMs = 2000;   // how long a paste waits for another program to send its data

        // The type our own offers carry (with our pid: another newui app's are another program's).
        const std::string& ownMarker() {
            static const std::string marker = "application/x-newui-selection-" + std::to_string(getpid());
            return marker;
        }

        bool isTextType(const std::string& mime) {
            return std::find_if(std::begin(kTextTypes), std::end(kTextTypes),
                                [&](const char* t) { return mime == t; }) != std::end(kTextTypes);
        }

        // What the app put on the clipboard.
        struct Store {
            std::mutex mutex;
            std::map<std::wstring, std::vector<std::uint8_t>> data;   // by mime type
            std::vector<std::wstring> files;
            ClipboardManager::DropEffect effect = ClipboardManager::DropEffect::Copy;
            ClipboardFormat nextFormat = 0xC000;   // like Windows' registered-format range
        };

        Store& store() {
            static Store s;
            return s;
        }

        void clearContent(Store& s) {
            s.data.clear();
            s.files.clear();
            s.effect = ClipboardManager::DropEffect::Copy;
        }

        // Writes all of data to fd (a pipe another program reads), without SIGPIPE if it stops reading.
        void writeAll(int fd, const std::string& data) {
            sigset_t pipeSignal, old;
            sigemptyset(&pipeSignal);
            sigaddset(&pipeSignal, SIGPIPE);
            pthread_sigmask(SIG_BLOCK, &pipeSignal, &old);
            const int flags = fcntl(fd, F_GETFL);
            if (flags >= 0) {
                fcntl(fd, F_SETFL, flags & ~O_NONBLOCK);
            }
            std::size_t done = 0;
            bool broken = false;
            while (done < data.size()) {
                const ssize_t n = ::write(fd, data.data() + done, data.size() - done);
                if (n < 0) {
                    if (errno == EINTR) {
                        continue;
                    }
                    broken = errno == EPIPE;
                    break;
                }
                done += std::size_t(n);
            }
            if (broken) {
                // Take the SIGPIPE that was raised while blocked, so it isn't delivered once unblocked.
                timespec zero{};
                sigtimedwait(&pipeSignal, nullptr, &zero);
            }
            pthread_sigmask(SIG_SETMASK, &old, nullptr);
        }

        // The Wayland side: our data source while we own the selection, and the offer of whoever else does.
        struct Selection {
            wl_data_device* device = nullptr;
            wl_data_source* source = nullptr;      // ours; null once another program has the selection
            wl_data_offer* offer = nullptr;        // the selection's offer (ours too, while we own it)
            std::vector<std::string> offerTypes;
            std::map<wl_data_offer*, std::vector<std::string>> announced;   // offers whose types are still arriving
            std::map<wl_data_offer*, std::uint32_t> sourceActions;   // a drag's (wl_data_offer.source_actions)
            std::map<wl_data_offer*, std::uint32_t> chosenActions;   // and what the compositor chose (.action)
            wl_data_offer* dragOffer = nullptr;    // the drag over one of our windows (dragndrop_wayland.cpp)
            bool ours = false;                     // the selection is what the app set last
        };

        Selection& selection() {
            static Selection s;
            return s;
        }

        // Reads are answered from the store: without a data device (no compositor), or while the selection is ours.
        bool owning() {
            const Selection& sel = selection();
            return sel.device == nullptr || sel.ours;
        }

        bool offered(const std::string& type) {
            const auto& types = selection().offerTypes;
            return std::find(types.begin(), types.end(), type) != types.end();
        }

        // Reads what receive (an offer's receive request, given the pipe's write end) has another program send.
        template <typename Receive>
        bool readPipe(Receive receive, std::string& out) {
            detail::WaylandConnection* connection = detail::WaylandConnection::existing();
            if (connection == nullptr) {
                return false;
            }
            int fds[2];
            if (pipe2(fds, O_CLOEXEC) != 0) {
                return false;
            }
            receive(fds[1]);
            close(fds[1]);
            wl_display_flush(connection->display);
            std::string data;
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(kReadTimeoutMs);
            bool complete = false;
            for (;;) {
                const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now());
                if (left.count() <= 0) {
                    break;
                }
                pollfd pfd{ fds[0], POLLIN, 0 };
                const int ready = poll(&pfd, 1, int(left.count()));
                if (ready < 0 && errno == EINTR) {
                    continue;
                }
                if (ready <= 0) {
                    break;
                }
                char buffer[65536];
                const ssize_t n = ::read(fds[0], buffer, sizeof(buffer));
                if (n < 0 && errno == EINTR) {
                    continue;
                }
                if (n <= 0) {
                    complete = n == 0;
                    break;
                }
                data.append(buffer, std::size_t(n));
            }
            close(fds[0]);
            if (!complete) {
                return false;
            }
            out = std::move(data);
            return true;
        }

        // Another program's clipboard data for type.
        bool readOffer(const std::string& type, std::string& out) {
            Selection& sel = selection();
            if (sel.offer == nullptr || !offered(type)) {
                return false;
            }
            return readPipe([&](int fd) { wl_data_offer_receive(sel.offer, type.c_str(), fd); }, out);
        }

        // The app's "text/plain" (data or a delayed renderer), as UTF-16 without its terminator.
        bool ownedText(std::u16string& out);

        // The data for a wire type another program asked for; false when we have none.
        bool wireData(const std::string& type, std::string& out) {
            if (isTextType(type)) {
                std::u16string text;
                if (!ownedText(text)) {
                    return false;
                }
                out = utf16ToUtf8(text);
                return true;
            }
            if (type == kUriList || type == kGnomeFiles) {
                std::vector<std::wstring> files;
                ClipboardManager::DropEffect effect;
                {
                    Store& s = store();
                    std::lock_guard<std::mutex> lock(s.mutex);
                    files = s.files;
                    effect = s.effect;
                }
                if (files.empty()) {
                    return false;
                }
                if (type == kGnomeFiles) {
                    out = detail::clipboardGnomeFileList(files, effect == ClipboardManager::DropEffect::Move);
                } else {
                    out.clear();
                    for (const std::wstring& path : files) {
                        out += detail::clipboardFileUri(path) + "\r\n";
                    }
                }
                return true;
            }
            std::vector<std::uint8_t> bytes;
            if (ClipboardManager::getMimeData(utf8ToWide(type), bytes)) {
                out.assign(bytes.begin(), bytes.end());
                return true;
            }
            if (type == "image/bmp" && ClipboardManager::getMimeData(L"image/png", bytes)) {
                BLImage image;
                BLImageCodec codec;
                BLArray<std::uint8_t> bmp;
                if (image.read_from_data(bytes.data(), bytes.size()) == BL_SUCCESS && codec.find_by_name("BMP") == BL_SUCCESS &&
                    image.write_to_data(bmp, codec) == BL_SUCCESS) {
                    out.assign(reinterpret_cast<const char*>(bmp.data()), bmp.size());
                    return true;
                }
            }
            return false;
        }

        void dropSource() {
            Selection& sel = selection();
            if (sel.source != nullptr) {
                wl_data_source_destroy(sel.source);
                sel.source = nullptr;
            }
        }

        struct SourceEvents {
            static void target(void*, wl_data_source*, const char*) {}
            static void send(void*, wl_data_source*, const char* type, std::int32_t fd) {
                std::string data;
                if (type != nullptr && wireData(type, data)) {
                    writeAll(fd, data);
                }
                close(fd);
            }
            // Another program took the selection (its offer follows in wl_data_device.selection), or our set was
            // replaced by our next one.
            static void cancelled(void*, wl_data_source* source) {
                if (selection().source == source) {
                    selection().source = nullptr;
                    selection().ours = false;
                }
                wl_data_source_destroy(source);
            }
            static void dndDropPerformed(void*, wl_data_source*) {}
            static void dndFinished(void*, wl_data_source*) {}
            static void action(void*, wl_data_source*, std::uint32_t) {}
            static const wl_data_source_listener* listener() {
                static const wl_data_source_listener l = { &target, &send, &cancelled, &dndDropPerformed, &dndFinished, &action };
                return &l;
            }
        };

        struct OfferEvents {
            static void offer(void*, wl_data_offer* offer, const char* type) {
                if (type != nullptr) {
                    selection().announced[offer].push_back(type);
                }
            }
            static void sourceActions(void*, wl_data_offer* offer, std::uint32_t actions) {
                selection().sourceActions[offer] = actions;
            }
            static void action(void*, wl_data_offer* offer, std::uint32_t action) { selection().chosenActions[offer] = action; }
            static const wl_data_offer_listener* listener() {
                static const wl_data_offer_listener l = { &offer, &sourceActions, &action };
                return &l;
            }
        };

        void forgetOffer(wl_data_offer*& offer) {
            if (offer != nullptr) {
                selection().announced.erase(offer);
                selection().sourceActions.erase(offer);
                selection().chosenActions.erase(offer);
                wl_data_offer_destroy(offer);
                offer = nullptr;
            }
        }

        struct DeviceEvents {
            static void dataOffer(void*, wl_data_device*, wl_data_offer* offer) {
                selection().announced[offer];
                wl_data_offer_add_listener(offer, OfferEvents::listener(), nullptr);
            }
            // A drag came over one of our surfaces (offer: null for a drag carrying no data).
            static void enter(void*, wl_data_device*, std::uint32_t serial, wl_surface* surface, wl_fixed_t x, wl_fixed_t y,
                              wl_data_offer* offer) {
                Selection& sel = selection();
                detail::dragLeft();
                if (sel.dragOffer != offer) {
                    forgetOffer(sel.dragOffer);
                }
                sel.dragOffer = offer;
                detail::dragEntered(serial, surface, wl_fixed_to_double(x), wl_fixed_to_double(y), offer);
            }
            static void leave(void*, wl_data_device*) {
                detail::dragLeft();
                forgetOffer(selection().dragOffer);
            }
            static void motion(void*, wl_data_device*, std::uint32_t, wl_fixed_t x, wl_fixed_t y) {
                detail::dragMoved(wl_fixed_to_double(x), wl_fixed_to_double(y));
            }
            // The offer is done with once the drop is delivered (and wl_data_offer.finish sent): a leave may follow.
            static void drop(void*, wl_data_device*) {
                detail::dragDropped();
                forgetOffer(selection().dragOffer);
            }
            // The selection changed (or we gained the keyboard): offer is its data (null: the clipboard is empty).
            static void selectionChanged(void*, wl_data_device*, wl_data_offer* offer) {
                Selection& sel = selection();
                if (sel.offer != offer) {
                    forgetOffer(sel.offer);
                }
                sel.offer = offer;
                sel.offerTypes.clear();
                if (offer != nullptr) {
                    auto it = sel.announced.find(offer);
                    if (it != sel.announced.end()) {
                        sel.offerTypes = it->second;
                    }
                    sel.ours = offered(ownMarker());
                } else if (sel.source == nullptr) {
                    sel.ours = false;   // emptied (null with our source still alive: a set the compositor refused)
                }
            }
            static const wl_data_device_listener* listener() {
                static const wl_data_device_listener l = { &dataOffer, &enter, &leave, &motion, &drop, &selectionChanged };
                return &l;
            }
        };

        // A set of the app's (its mime types; files: a file list): ours from now on, and offered to the desktop as the
        // selection. Without a data device it stays in the app.
        void claimSelection(const std::vector<std::wstring>& mimes, bool files) {
            Selection& sel = selection();
            sel.ours = true;
            detail::WaylandConnection* connection = detail::WaylandConnection::existing();
            if (sel.device == nullptr || connection == nullptr) {
                return;
            }
            dropSource();
            sel.source = wl_data_device_manager_create_data_source(connection->dataDeviceManager);
            wl_data_source_add_listener(sel.source, SourceEvents::listener(), nullptr);
            wl_data_source_offer(sel.source, ownMarker().c_str());
            for (const std::string& type : detail::clipboardWireTypes(mimes, files)) {
                wl_data_source_offer(sel.source, type.c_str());
            }
            wl_data_device_set_selection(sel.device, sel.source, connection->lastInputSerial);
            wl_display_flush(connection->display);
        }

        bool ownedText(std::u16string& out) {
            std::vector<std::uint8_t> bytes;
            {
                Store& s = store();
                std::lock_guard<std::mutex> lock(s.mutex);
                auto it = s.data.find(L"text/plain");
                if (it != s.data.end()) {
                    bytes = it->second;
                }
            }
            if (bytes.empty()) {
                const ClipboardFormat format = ClipboardManager::getOrRegisterFormat(L"text/plain");
                if (!ClipboardManager::getCustomData(format, bytes)) {
                    return false;
                }
            }
            if (bytes.size() < sizeof(char16_t)) {
                return false;
            }
            const auto* chars = reinterpret_cast<const char16_t*>(bytes.data());
            std::size_t n = bytes.size() / sizeof(char16_t);
            while (n > 0 && chars[n - 1] == u'\0') {
                --n;   // the terminator
            }
            out.assign(chars, n);
            return true;
        }

        // The primary selection: the text the app selected last, offered while ours; else whoever's offer.
        struct Primary {
            zwp_primary_selection_device_v1* device = nullptr;
            zwp_primary_selection_source_v1* source = nullptr;
            zwp_primary_selection_offer_v1* offer = nullptr;
            std::vector<std::string> offerTypes;
            std::map<zwp_primary_selection_offer_v1*, std::vector<std::string>> announced;
            bool ours = false;
            std::u16string text;
        };

        Primary& primary() {
            static Primary p;
            return p;
        }

        struct PrimarySourceEvents {
            static void send(void*, zwp_primary_selection_source_v1*, const char* type, std::int32_t fd) {
                if (type != nullptr && isTextType(type)) {
                    writeAll(fd, utf16ToUtf8(primary().text));
                }
                close(fd);
            }
            static void cancelled(void*, zwp_primary_selection_source_v1* source) {
                Primary& p = primary();
                if (p.source == source) {
                    p.source = nullptr;
                    p.ours = false;
                }
                zwp_primary_selection_source_v1_destroy(source);
            }
            static const zwp_primary_selection_source_v1_listener* listener() {
                static const zwp_primary_selection_source_v1_listener l = { &send, &cancelled };
                return &l;
            }
        };

        struct PrimaryOfferEvents {
            static void offer(void*, zwp_primary_selection_offer_v1* offer, const char* type) {
                if (type != nullptr) {
                    primary().announced[offer].push_back(type);
                }
            }
            static const zwp_primary_selection_offer_v1_listener* listener() {
                static const zwp_primary_selection_offer_v1_listener l = { &offer };
                return &l;
            }
        };

        struct PrimaryDeviceEvents {
            static void dataOffer(void*, zwp_primary_selection_device_v1*, zwp_primary_selection_offer_v1* offer) {
                primary().announced[offer];
                zwp_primary_selection_offer_v1_add_listener(offer, PrimaryOfferEvents::listener(), nullptr);
            }
            static void selectionChanged(void*, zwp_primary_selection_device_v1*, zwp_primary_selection_offer_v1* offer) {
                Primary& p = primary();
                if (p.offer != nullptr && p.offer != offer) {
                    p.announced.erase(p.offer);
                    zwp_primary_selection_offer_v1_destroy(p.offer);
                }
                p.offer = offer;
                p.offerTypes.clear();
                if (offer != nullptr) {
                    auto it = p.announced.find(offer);
                    if (it != p.announced.end()) {
                        p.offerTypes = it->second;
                        p.announced.erase(it);
                    }
                    p.ours = std::find(p.offerTypes.begin(), p.offerTypes.end(), ownMarker()) != p.offerTypes.end();
                } else if (p.source == nullptr) {
                    p.ours = false;
                }
            }
            static const zwp_primary_selection_device_v1_listener* listener() {
                static const zwp_primary_selection_device_v1_listener l = { &dataOffer, &selectionChanged };
                return &l;
            }
        };

    }

    namespace detail {

        std::string clipboardFileUri(const std::wstring& path) {
            static const char hex[] = "0123456789ABCDEF";
            std::string uri = "file://";
            for (unsigned char c : wideToUtf8(path)) {
                if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '/' || c == '-' ||
                    c == '_' || c == '.' || c == '~') {
                    uri += char(c);
                } else {
                    uri += '%';
                    uri += hex[c >> 4];
                    uri += hex[c & 15];
                }
            }
            return uri;
        }

        std::vector<std::wstring> clipboardPathsFromUriList(const std::string& list) {
            std::vector<std::wstring> paths;
            std::size_t start = 0;
            while (start < list.size()) {
                std::size_t end = list.find('\n', start);
                if (end == std::string::npos) {
                    end = list.size();
                }
                std::string line = list.substr(start, end - start);
                start = end + 1;
                while (!line.empty() && (line.back() == '\r' || line.back() == '\0')) {
                    line.pop_back();
                }
                if (line.empty() || line[0] == '#') {
                    continue;
                }
                const std::string path = pathFromFileUri(line);
                if (!path.empty()) {
                    paths.push_back(utf8ToWide(path));
                }
            }
            return paths;
        }

        std::vector<std::string> clipboardWireTypes(const std::vector<std::wstring>& mimes, bool files) {
            std::vector<std::string> types;
            for (const std::wstring& mime : mimes) {
                if (mime == L"text/plain") {
                    types.insert(types.end(), std::begin(kTextTypes), std::end(kTextTypes));
                } else if (mime != kFileListMime) {
                    types.push_back(wideToUtf8(mime));
                    if (mime == L"image/png" && std::find(mimes.begin(), mimes.end(), L"image/bmp") == mimes.end()) {
                        types.push_back("image/bmp");
                    }
                }
            }
            if (files) {
                types.push_back(kUriList);
                types.push_back(kGnomeFiles);
            }
            return types;
        }

        std::string clipboardGnomeFileList(const std::vector<std::wstring>& paths, bool cut) {
            std::string out = cut ? "cut" : "copy";
            for (const std::wstring& path : paths) {
                out += "\n" + clipboardFileUri(path);
            }
            return out;
        }

        std::vector<std::wstring> clipboardPathsFromGnomeFileList(const std::string& list, bool* cut) {
            const std::size_t firstLine = list.find('\n');
            const std::string action = list.substr(0, firstLine);
            if (action != "cut" && action != "copy") {
                return {};
            }
            if (cut != nullptr) {
                *cut = action == "cut";
            }
            return firstLine == std::string::npos ? std::vector<std::wstring>() : clipboardPathsFromUriList(list.substr(firstLine + 1));
        }

        // The connection is up: the seat's data device, so the selection is followed from the start. Not with
        // NEWUI_CLIPBOARD=private: the clipboard stays in the app (the tests, so running them leaves the user's alone).
        wl_data_device* clipboardDataDevice() { return selection().device; }

        std::vector<std::string> dataOfferTypes(wl_data_offer* offer) {
            const auto& announced = selection().announced;
            auto it = announced.find(offer);
            return it != announced.end() ? it->second : std::vector<std::string>();
        }

        std::uint32_t dataOfferSourceActions(wl_data_offer* offer) {
            const auto& actions = selection().sourceActions;
            auto it = actions.find(offer);
            // Before version 3 there are no actions: everything is a copy.
            return it != actions.end() ? it->second : wl_proxy_get_version(reinterpret_cast<wl_proxy*>(offer)) < 3
                ? std::uint32_t(WL_DATA_DEVICE_MANAGER_DND_ACTION_COPY) : 0u;
        }

        std::uint32_t dataOfferChosenAction(wl_data_offer* offer) {
            const auto& actions = selection().chosenActions;
            auto it = actions.find(offer);
            return it != actions.end() ? it->second : 0u;
        }

        bool readDataOffer(wl_data_offer* offer, const std::string& type, std::string& out) {
            return offer != nullptr && readPipe([&](int fd) { wl_data_offer_receive(offer, type.c_str(), fd); }, out);
        }

        void writeDataAll(int fd, const std::string& data) { writeAll(fd, data); }

        void startClipboard(WaylandConnection& connection) {
            if (environmentVariable("NEWUI_CLIPBOARD") == "private") {
                return;
            }
            Selection& sel = selection();
            if (sel.device == nullptr && connection.dataDeviceManager != nullptr && connection.seat != nullptr) {
                sel.device = wl_data_device_manager_get_data_device(connection.dataDeviceManager, connection.seat);
                wl_data_device_add_listener(sel.device, DeviceEvents::listener(), nullptr);
            }
            Primary& p = primary();
            if (p.device == nullptr && connection.primarySelection != nullptr && connection.seat != nullptr) {
                p.device = zwp_primary_selection_device_manager_v1_get_device(connection.primarySelection, connection.seat);
                zwp_primary_selection_device_v1_add_listener(p.device, PrimaryDeviceEvents::listener(), nullptr);
            }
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

    std::vector<std::uint8_t> ClipboardManager::textMimeData(const std::u16string& text) {
        const auto* bytes = reinterpret_cast<const std::uint8_t*>(text.c_str());
        return std::vector<std::uint8_t>(bytes, bytes + (text.size() + 1) * sizeof(char16_t));
    }

    bool ClipboardManager::setText(const std::u16string& text, View* owner) {
        return setMimeData(L"text/plain", textMimeData(text), owner);
    }

    bool ClipboardManager::getText(std::u16string& outText) {
        if (owning()) {
            return ownedText(outText);
        }
        for (const char* type : kTextTypes) {
            std::string utf8;
            if (readOffer(type, utf8)) {
                while (!utf8.empty() && utf8.back() == '\0') {
                    utf8.pop_back();
                }
                outText = utf8ToUtf16(utf8);
                return true;
            }
        }
        return false;
    }

    bool ClipboardManager::setMimeData(const std::wstring& mimeType, const std::vector<std::uint8_t>& data, View* owner) {
        return setMimeDataSet({ { mimeType, data } }, owner);
    }

    bool ClipboardManager::setMimeDataSet(const std::vector<MimeData>& items, View*) {
        if (items.empty()) {
            return false;
        }
        for (const auto& item : items) {
            if (getOrRegisterFormat(item.first) == 0) {
                return false;
            }
        }
        {
            Store& s = store();
            std::lock_guard<std::mutex> lock(s.mutex);
            clearContent(s);
            instance().delayedRenderers_.clear();   // a new set replaces everything, promises included
            for (const auto& item : items) {
                s.data[item.first] = item.second;
            }
        }
        std::vector<std::wstring> mimes;
        for (const auto& item : items) {
            mimes.push_back(item.first);
        }
        claimSelection(mimes, false);
        return true;
    }

    bool ClipboardManager::getMimeData(const std::wstring& mimeType, std::vector<std::uint8_t>& outData) {
        const ClipboardFormat format = getOrRegisterFormat(mimeType);
        if (format == 0) {
            return false;
        }
        if (!owning()) {
            if (mimeType == L"text/plain") {
                std::u16string text;
                if (!getText(text)) {
                    return false;
                }
                outData = textMimeData(text);
                return true;
            }
            std::string data;
            if (!readOffer(wideToUtf8(mimeType), data)) {
                return false;
            }
            outData.assign(data.begin(), data.end());
            return true;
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
        std::vector<std::wstring> out;
        const auto add = [&out](const std::wstring& mime) {
            if (std::find(out.begin(), out.end(), mime) == out.end()) {
                out.push_back(mime);
            }
        };
        if (!owning()) {
            for (const std::string& type : selection().offerTypes) {
                if (type.compare(0, 30, "application/x-newui-selection-") == 0) {
                    continue;   // another newui app's marker
                }
                if (isTextType(type)) {
                    add(L"text/plain");
                } else if (type == kUriList || type == kGnomeFiles) {
                    add(kFileListMime);
                } else {
                    add(utf8ToWide(type));
                }
            }
            return out;
        }
        ClipboardManager& m = instance();
        Store& s = store();
        std::lock_guard<std::mutex> lock(s.mutex);
        for (const auto& entry : s.data) {
            add(entry.first);
        }
        if (!s.files.empty()) {
            add(kFileListMime);
        }
        for (const auto& entry : m.delayedRenderers_) {
            auto name = m.formatToMime_.find(entry.first);
            if (name != m.formatToMime_.end()) {
                add(name->second);
            }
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

    // Data made only when asked for: by this app (getMimeData) or by another program (wl_data_source.send).
    bool ClipboardManager::setDelayedRenderer(ClipboardFormat format, DelayedRenderer renderer, View*) {
        if (!renderer || formatName(format).empty()) {
            return false;
        }
        {
            ClipboardManager& m = instance();
            Store& s = store();
            std::lock_guard<std::mutex> lock(s.mutex);
            clearContent(s);
            m.delayedRenderers_.clear();
            m.delayedRenderers_[format] = std::move(renderer);
        }
        claimSelection({ formatName(format) }, false);
        return true;
    }

    void ClipboardManager::clearDelayedRenderer(ClipboardFormat format) {
        ClipboardManager& m = instance();
        std::lock_guard<std::mutex> lock(store().mutex);
        m.delayedRenderers_.erase(format);
    }

    // Windows' WM_RENDERFORMAT/WM_RENDERALLFORMATS: nothing to do here, a renderer runs when its data is asked for.
    void ClipboardManager::handleRenderFormat(ClipboardFormat) {}
    void ClipboardManager::handleRenderAllFormats(NativeWindowHandle) {}

    bool ClipboardManager::setFileList(const std::vector<std::wstring>& paths, DropEffect effect, View*) {
        if (paths.empty()) {
            return false;
        }
        {
            Store& s = store();
            std::lock_guard<std::mutex> lock(s.mutex);
            clearContent(s);
            instance().delayedRenderers_.clear();
            s.files = paths;
            s.effect = effect;
        }
        claimSelection({}, true);
        return true;
    }

    bool ClipboardManager::getFileList(std::vector<std::wstring>& outPaths) {
        if (owning()) {
            Store& s = store();
            std::lock_guard<std::mutex> lock(s.mutex);
            if (s.files.empty()) {
                return false;
            }
            outPaths = s.files;
            return true;
        }
        std::string list;
        std::vector<std::wstring> paths;
        if (readOffer(kGnomeFiles, list)) {
            paths = detail::clipboardPathsFromGnomeFileList(list, nullptr);
        }
        if (paths.empty() && readOffer(kUriList, list)) {
            paths = detail::clipboardPathsFromUriList(list);
        }
        if (paths.empty()) {
            return false;
        }
        outPaths = std::move(paths);
        return true;
    }

    ClipboardManager::DropEffect ClipboardManager::getPreferredDropEffect() {
        if (owning()) {
            Store& s = store();
            std::lock_guard<std::mutex> lock(s.mutex);
            return s.files.empty() ? DropEffect::None : s.effect;
        }
        std::string list;
        bool cut = false;
        if (readOffer(kGnomeFiles, list) && !detail::clipboardPathsFromGnomeFileList(list, &cut).empty()) {
            return cut ? DropEffect::Move : DropEffect::Copy;
        }
        return offered(kUriList) ? DropEffect::Copy : DropEffect::None;
    }

    bool ClipboardManager::setImage(const BLImage& image, View* owner) {
        if (image.is_empty()) {
            return false;
        }
        BLImageCodec codec;
        BLArray<std::uint8_t> png;
        if (codec.find_by_name("PNG") != BL_SUCCESS || image.write_to_data(png, codec) != BL_SUCCESS) {
            return false;
        }
        return setMimeData(L"image/png", std::vector<std::uint8_t>(png.data(), png.data() + png.size()), owner);
    }

    // PNG, else any other image type Blend2D reads (JPEG, BMP, QOI) that the clipboard holds.
    bool ClipboardManager::getImage(BLImage& outImage) {
        std::vector<std::wstring> candidates = { L"image/png" };
        for (const std::wstring& mime : getAvailableMimeTypes()) {
            if (mime.compare(0, 6, L"image/") == 0 && mime != L"image/png") {
                candidates.push_back(mime);
            }
        }
        for (const std::wstring& mime : candidates) {
            std::vector<std::uint8_t> bytes;
            BLImage decoded;
            if (getMimeData(mime, bytes) && !bytes.empty() && decoded.read_from_data(bytes.data(), bytes.size()) == BL_SUCCESS) {
                outImage = decoded;
                return true;
            }
        }
        return false;
    }

    // While the primary selection is ours only the text changes: the source made once serves whatever is current.
    bool ClipboardManager::hasPrimarySelection() {
        return true;
    }

    void ClipboardManager::setPrimaryText(const std::u16string& text, View*) {
        Primary& p = primary();
        p.text = text;
        detail::WaylandConnection* connection = detail::WaylandConnection::existing();
        if (p.ours && (p.source != nullptr || p.device == nullptr)) {
            return;
        }
        p.ours = true;
        if (p.device == nullptr || connection == nullptr) {
            return;
        }
        if (p.source != nullptr) {
            zwp_primary_selection_source_v1_destroy(p.source);
        }
        p.source = zwp_primary_selection_device_manager_v1_create_source(connection->primarySelection);
        zwp_primary_selection_source_v1_add_listener(p.source, PrimarySourceEvents::listener(), nullptr);
        zwp_primary_selection_source_v1_offer(p.source, ownMarker().c_str());
        for (const char* type : kTextTypes) {
            zwp_primary_selection_source_v1_offer(p.source, type);
        }
        zwp_primary_selection_device_v1_set_selection(p.device, p.source, connection->lastInputSerial);
        wl_display_flush(connection->display);
    }

    bool ClipboardManager::getPrimaryText(std::u16string& outText) {
        Primary& p = primary();
        if (p.device == nullptr || p.ours) {
            if (!p.ours) {
                return false;
            }
            outText = p.text;
            return true;
        }
        if (p.offer == nullptr) {
            return false;
        }
        for (const char* type : kTextTypes) {
            if (std::find(p.offerTypes.begin(), p.offerTypes.end(), type) == p.offerTypes.end()) {
                continue;
            }
            std::string utf8;
            if (readPipe([&](int fd) { zwp_primary_selection_offer_v1_receive(p.offer, type, fd); }, utf8)) {
                while (!utf8.empty() && utf8.back() == '\0') {
                    utf8.pop_back();
                }
                outText = utf8ToUtf16(utf8);
                return true;
            }
        }
        return false;
    }

}
