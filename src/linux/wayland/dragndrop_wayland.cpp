// Drag and drop on Wayland (docs/linux-wayland-port-plan.md 7.15).
//
// Incoming: the seat's data device (clipboard_wayland.cpp) passes on a drag's enter, motions, leave and drop over our
// surfaces. What the drag offers becomes the shared DropOffer (drop_routing.h), so the same View takes it as on Windows
// and the Mac, and the offer is accepted (wl_data_offer.accept, set_actions copy) only where a View would take it. Text is
// read when the drag comes in (hover handlers get it), files and images at the drop.
//
// Outgoing: startNativeDrag() makes a wl_data_source with the text types or text/uri-list, allowing a copy only (as on
// Windows and the Mac), and starts the drag with the latest press's serial and an icon: the text's first line, or the
// file names. Wayland has no file promises, so virtual files are written to a temporary folder first and offered as file
// URIs; the folders go when the app exits. done gets the compositor's answer: dnd_finished (with the action the target
// took) or cancelled.
//
// Our own drags carry a private marker type: over our own windows they are read in the app (reading through a pipe would
// wait for our own data source, which can't answer while we wait). A drag started by injected input (automation) has no
// serial the compositor would take, so it runs in the app: the injected moves, release and Escape drive it.
//
// TODO(linuxport): sending blocks until the reader has everything, as for the clipboard.
#include "dragndrop_wayland.h"
#include "clipboard_wayland.h"
#include "wayland.h"
#include "../../drop_routing.h"
#include "../../rootview_platform.h"

#include "newui/font.h"
#include "newui/fontmanager.h"
#include "newui/rootview.h"
#include "newui/uicolormanager.h"
#include "newui/utils.h"

#include <sys/mman.h>
#include <unistd.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>

namespace newui {

    namespace {

        const char* const kTextTypes[] = { "text/plain;charset=utf-8", "UTF8_STRING", "text/plain", "STRING", "TEXT" };
        const char* const kImageTypes[] = { "image/png", "image/jpeg", "image/bmp" };   // what Blend2D reads
        const char* const kUriList = "text/uri-list";
        constexpr std::uint32_t kCopy = WL_DATA_DEVICE_MANAGER_DND_ACTION_COPY;

        // The type our own drags carry (with our pid: another newui app's are another program's).
        const std::string& dragMarker() {
            static const std::string marker = "application/x-newui-drag-" + std::to_string(getpid());
            return marker;
        }

        bool contains(const std::vector<std::string>& types, const std::string& type) {
            return std::find(types.begin(), types.end(), type) != types.end();
        }

        RootView* rootOf(detail::WaylandWindow* window) {
            return window != nullptr && window->view() != nullptr ? window->view()->owner : nullptr;
        }

        // A drag over a window whose toplevel a modal dialog has disabled goes nowhere.
        bool takesDrops(detail::WaylandWindow* window) {
            return rootOf(window) != nullptr && window->toplevel()->isEnabled();
        }

        // Folders of virtual files written for outgoing drags; removed when the app exits (a target may still be copying
        // from one after the drag has ended).
        struct TempFolders {
            std::vector<std::string> paths;
            ~TempFolders() {
                for (const std::string& path : paths) {
                    std::error_code ec;
                    std::filesystem::remove_all(path, ec);
                }
            }
        };

        TempFolders& tempFolders() {
            static TempFolders folders;
            return folders;
        }

        bool writeVirtualFiles(const std::vector<VirtualFile>& files, std::vector<std::wstring>& paths) {
            std::error_code ec;
            std::filesystem::path base = std::filesystem::temp_directory_path(ec);
            if (ec) {
                base = "/tmp";
            }
            std::string folder = (base / "newui-drag-XXXXXX").string();
            if (mkdtemp(folder.data()) == nullptr) {
                return false;
            }
            tempFolders().paths.push_back(folder);
            for (const VirtualFile& file : files) {
                const std::string name = wideToUtf8(detail::dragFileName(file.fileName));
                std::filesystem::path path = std::filesystem::path(folder) / name;
                // Two files of one name: the later ones get a number, as a file manager would.
                for (int n = 2; std::filesystem::exists(path, ec); ++n) {
                    const std::filesystem::path stem = std::filesystem::path(name).stem();
                    const std::filesystem::path ext = std::filesystem::path(name).extension();
                    path = std::filesystem::path(folder) / (stem.string() + " (" + std::to_string(n) + ")" + ext.string());
                }
                std::ofstream out(path, std::ios::binary);
                out.write(reinterpret_cast<const char*>(file.contents.data()), std::streamsize(file.contents.size()));
                if (!out) {
                    return false;
                }
                paths.push_back(utf8ToWide(path.string()));
            }
            return !paths.empty();
        }

        // The drag we started, while it lasts.
        struct Outgoing {
            bool active = false;
            bool inApp = false;   // started by injected input: dragInApp*()
            wl_data_source* source = nullptr;
            bool providingFiles = false;
            std::u16string text;
            std::vector<std::wstring> files;
            std::function<void(DropEffect)> done;
            std::uint32_t action = 0;   // wl_data_source.action: what the target will do
            // The icon under the pointer.
            wl_surface* icon = nullptr;
            wl_buffer* iconBuffer = nullptr;
            void* iconData = nullptr;
            std::size_t iconBytes = 0;
            // An in-app drag: where it is (surface coordinates of window) and whether a drop there is taken.
            detail::WaylandWindow* window = nullptr;
            double x = 0, y = 0;
            View* hoverView = nullptr;
            bool accepted = false;
        };

        Outgoing& outgoing() {
            static Outgoing o;
            return o;
        }

        // What our own drag offers a target.
        detail::DropOffer ownOffer() {
            const Outgoing& out = outgoing();
            detail::DropOffer offer;
            offer.files = out.providingFiles;
            offer.text = out.providingFiles ? nullptr : &out.text;
            return offer;
        }

        detail::DropPayload ownPayload() {
            detail::DropPayload payload;
            payload.files = [](std::vector<std::wstring>& paths) {
                paths = outgoing().files;
                return !paths.empty();
            };
            payload.image = [](BLImage&) { return false; };
            return payload;
        }

        // Ends our drag (its icon and source go) and tells the app how it went.
        void endOutgoing(DropEffect effect) {
            Outgoing& out = outgoing();
            std::function<void(DropEffect)> done = std::move(out.done);
            detail::endDropHover(out.hoverView);
            if (out.icon != nullptr) {
                wl_surface_destroy(out.icon);
            }
            if (out.iconBuffer != nullptr) {
                wl_buffer_destroy(out.iconBuffer);
            }
            if (out.iconData != nullptr) {
                munmap(out.iconData, out.iconBytes);
            }
            if (out.source != nullptr) {
                wl_data_source_destroy(out.source);
            }
            out = Outgoing{};
            if (done) {
                done(effect);
            }
        }

        struct SourceEvents {
            static void target(void*, wl_data_source*, const char*) {}
            static void send(void*, wl_data_source* source, const char* type, std::int32_t fd) {
                const Outgoing& out = outgoing();
                std::string data;
                if (source == out.source && type != nullptr) {
                    const std::string wanted = type;
                    if (out.providingFiles && wanted == kUriList) {
                        for (const std::wstring& path : out.files) {
                            data += detail::clipboardFileUri(path) + "\r\n";
                        }
                    } else if (!out.providingFiles && std::find(std::begin(kTextTypes), std::end(kTextTypes), wanted) !=
                                                          std::end(kTextTypes)) {
                        data = utf16ToUtf8(out.text);
                    }
                }
                detail::writeDataAll(fd, data);
                close(fd);
            }
            // Refused (dropped where nothing takes it, or Escape), or the target didn't finish.
            static void cancelled(void*, wl_data_source* source) {
                if (source == outgoing().source) {
                    endOutgoing(DropEffect::None);
                } else {
                    wl_data_source_destroy(source);
                }
            }
            static void dropPerformed(void*, wl_data_source*) {}
            static void finished(void*, wl_data_source* source) {
                if (source == outgoing().source) {
                    endOutgoing(detail::dragEffect(outgoing().action));
                } else {
                    wl_data_source_destroy(source);
                }
            }
            static void action(void*, wl_data_source* source, std::uint32_t action) {
                if (source == outgoing().source) {
                    outgoing().action = action;
                }
            }
            static const wl_data_source_listener* listener() {
                static const wl_data_source_listener l = { &target, &send, &cancelled, &dropPerformed, &finished, &action };
                return &l;
            }
        };

        // What the drag icon says: the text's first line, or the file names, shortened.
        std::string iconLabel(const Outgoing& out) {
            std::u16string label;
            if (out.providingFiles) {
                for (const std::wstring& path : out.files) {
                    if (!label.empty()) {
                        label += u", ";
                    }
                    label += utf8ToUtf16(std::filesystem::path(wideToUtf8(path)).filename().string());
                }
            } else {
                label = out.text.substr(0, out.text.find_first_of(u"\r\n"));
            }
            if (label.size() > 40) {
                std::size_t cut = 40;
                if (label[cut] >= 0xDC00 && label[cut] <= 0xDFFF) {
                    --cut;   // not inside a surrogate pair
                }
                label = label.substr(0, cut) + u"\u2026";
            }
            return utf16ToUtf8(label);
        }

        // The drag icon: the label in the UI font on a rounded panel, at the window's (integer) scale. Null if it can't be
        // made; the drag then goes without one.
        void makeIcon(detail::WaylandConnection& connection, detail::WaylandWindow& window, Outgoing& out) {
            const std::string label = iconLabel(out);
            Font font = FontManager::uiFont();
            BLFont* blFont = font.blFont();
            if (label.empty() || blFont == nullptr) {
                return;
            }
            BLGlyphBuffer glyphs;
            glyphs.set_utf8_text(label.data(), label.size());
            BLTextMetrics metrics{};
            if (blFont->shape(glyphs) != BL_SUCCESS || blFont->get_text_metrics(glyphs, metrics) != BL_SUCCESS) {
                return;
            }
            // Pixels as the window's own (newui draws in device pixels), so the label is the size of the app's text.
            const int scale = connection.compositorVersion >= 3 ? std::max(1, int(std::lround(window.scale()))) : 1;
            const BLFontMetrics& fm = blFont->metrics();
            const auto roundUp = [scale](double v) { return (int(std::ceil(v)) + scale - 1) / scale * scale; };
            const int width = roundUp(metrics.advance.x + 16.0), height = roundUp(fm.ascent + fm.descent + 8.0);

            BLImage image(width, height, BL_FORMAT_PRGB32);
            {
                BLContext ctx(image);
                ctx.clear_all();
                const auto withAlpha = [](BLRgba32 c, std::uint32_t a) { return BLRgba32((c.value & 0x00FFFFFFu) | (a << 24)); };
                const BLRgba32 panel = withAlpha(UIColorManager::colorFor(UIColorRole::WindowBackground).toBLRgba32(), 230);
                const BLRgba32 border = withAlpha(UIColorManager::colorFor(UIColorRole::WindowText).toBLRgba32(), 60);
                ctx.fill_round_rect(BLRoundRect(0.5, 0.5, width - 1.0, height - 1.0, 4.0), panel);
                ctx.stroke_round_rect(BLRoundRect(0.5, 0.5, width - 1.0, height - 1.0, 4.0), border);
                ctx.fill_glyph_run(BLPoint(8.0, 4.0 + fm.ascent), *blFont, glyphs.glyph_run(),
                                   UIColorManager::colorFor(UIColorRole::WindowText).toBLRgba32());
            }

            const int stride = width * 4;
            const std::size_t bytes = std::size_t(stride) * std::size_t(height);
            const int fd = memfd_create("newui-drag", MFD_CLOEXEC);
            if (fd < 0) {
                return;
            }
            void* data = ftruncate(fd, off_t(bytes)) == 0 ? mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0)
                                                          : MAP_FAILED;
            if (data == MAP_FAILED) {
                close(fd);
                return;
            }
            BLImageData pixels{};
            image.get_data(&pixels);
            for (int y = 0; y < height; ++y) {
                std::memcpy(static_cast<std::uint8_t*>(data) + std::size_t(y) * std::size_t(stride),
                            static_cast<const std::uint8_t*>(pixels.pixel_data) + std::intptr_t(y) * pixels.stride,
                            std::size_t(stride));
            }
            wl_shm_pool* pool = wl_shm_create_pool(connection.shm, fd, std::int32_t(bytes));
            out.iconBuffer = wl_shm_pool_create_buffer(pool, 0, width, height, stride, WL_SHM_FORMAT_ARGB8888);
            wl_shm_pool_destroy(pool);
            close(fd);
            out.iconData = data;
            out.iconBytes = bytes;
            out.icon = wl_compositor_create_surface(connection.compositor);
            if (scale > 1) {
                wl_surface_set_buffer_scale(out.icon, scale);
            }
        }

        // The drag over one of our windows, while it is there.
        struct Incoming {
            wl_data_offer* offer = nullptr;
            std::uint32_t serial = 0;   // the enter's: what accept is made with
            detail::WaylandWindow* window = nullptr;
            double x = 0, y = 0;        // surface coordinates
            View* hoverView = nullptr;
            bool own = false;           // our own drag (outgoing() has its data)
            detail::DragOfferKinds kinds;
            std::u16string text;
            bool hasText = false;
            int told = -1;              // what the offer was last told: -1 nothing yet, 0 refused, 1 accepted
        };

        Incoming& incoming() {
            static Incoming in;
            return in;
        }

        detail::DropOffer offerOf(const Incoming& in) {
            if (in.own) {
                return ownOffer();
            }
            detail::DropOffer offer;
            offer.files = in.kinds.files;
            offer.image = in.kinds.image;
            offer.text = in.hasText ? &in.text : nullptr;
            return offer;
        }

        bool sourceAllowsCopy(const Incoming& in) {
            return in.own || (detail::dataOfferSourceActions(in.offer) & kCopy) != 0;
        }

        // The type a drop would be read as, for wl_data_offer.accept.
        std::string acceptedType(const Incoming& in) {
            if (in.own) {
                return dragMarker();
            }
            return in.kinds.files ? std::string(kUriList) : in.kinds.image ? in.kinds.imageType : in.kinds.textType;
        }

        // Tells the compositor whether a drop here would be taken, when that changes.
        void tell(Incoming& in, bool accepted) {
            if (in.offer == nullptr || in.told == int(accepted)) {
                return;
            }
            in.told = int(accepted);
            const std::string type = accepted ? acceptedType(in) : std::string();
            wl_data_offer_accept(in.offer, in.serial, accepted ? type.c_str() : nullptr);
            if (wl_proxy_get_version(reinterpret_cast<wl_proxy*>(in.offer)) >= 3) {
                wl_data_offer_set_actions(in.offer, accepted ? kCopy : 0, accepted ? kCopy : 0);
            }
        }

        void hover(Incoming& in) {
            bool accepted = false;
            if (in.offer != nullptr && takesDrops(in.window)) {
                const Point at = in.window->clientPoint(in.x, in.y);
                accepted = detail::updateDropHover(*rootOf(in.window), at, offerOf(in), in.hoverView) && sourceAllowsCopy(in);
            } else {
                detail::endDropHover(in.hoverView);
            }
            tell(in, accepted);
        }

    }

    namespace detail {

        std::wstring dragFileName(const std::wstring& name) {
            std::wstring last = name.substr(name.find_last_of(L'/') == std::wstring::npos ? 0 : name.find_last_of(L'/') + 1);
            last.erase(std::remove(last.begin(), last.end(), L'\0'), last.end());
            if (last.empty() || last == L"." || last == L"..") {
                return L"untitled";
            }
            return last;
        }

        DropEffect dragEffect(std::uint32_t action) {
            switch (action) {
            case WL_DATA_DEVICE_MANAGER_DND_ACTION_COPY: return DropEffect::Copy;
            case WL_DATA_DEVICE_MANAGER_DND_ACTION_MOVE: return DropEffect::Move;
            default: return DropEffect::None;
            }
        }

        DragOfferKinds dragOfferKinds(const std::vector<std::string>& types) {
            DragOfferKinds kinds;
            kinds.files = contains(types, kUriList);
            for (const char* type : kImageTypes) {
                if (contains(types, type)) {
                    kinds.image = true;
                    kinds.imageType = type;
                    break;
                }
            }
            if (kinds.files) {
                return kinds;   // a file's name as text too: dropped as files only, as on Windows
            }
            for (const char* type : kTextTypes) {
                if (contains(types, type)) {
                    kinds.text = true;
                    kinds.textType = type;
                    break;
                }
            }
            return kinds;
        }

        void dragEntered(std::uint32_t serial, wl_surface* surface, double x, double y, wl_data_offer* offer) {
            Incoming& in = incoming();
            endDropHover(in.hoverView);
            in = Incoming{};
            in.offer = offer;
            in.serial = serial;
            in.window = WaylandWindow::fromSurface(surface);
            in.x = x;
            in.y = y;
            if (offer != nullptr) {
                const std::vector<std::string> types = dataOfferTypes(offer);
                in.own = outgoing().active && contains(types, dragMarker());
                if (!in.own) {
                    in.kinds = dragOfferKinds(types);
                    std::string data;
                    if (in.kinds.text && readDataOffer(offer, in.kinds.textType, data)) {
                        while (!data.empty() && data.back() == '\0') {
                            data.pop_back();
                        }
                        in.text = utf8ToUtf16(data);
                        in.hasText = true;
                    }
                }
            }
            hover(in);
        }

        void dragMoved(double x, double y) {
            Incoming& in = incoming();
            in.x = x;
            in.y = y;
            hover(in);
        }

        void dragLeft() {
            Incoming& in = incoming();
            endDropHover(in.hoverView);
            in = Incoming{};
        }

        void dragDropped() {
            Incoming& in = incoming();
            bool delivered = false;
            if (in.offer != nullptr && in.told == 1 && takesDrops(in.window)) {
                DropPayload payload;
                if (in.own) {
                    payload = ownPayload();
                } else {
                    wl_data_offer* offer = in.offer;
                    const std::string imageType = in.kinds.imageType;
                    payload.files = [offer](std::vector<std::wstring>& paths) {
                        std::string list;
                        if (!readDataOffer(offer, kUriList, list)) {
                            return false;
                        }
                        paths = clipboardPathsFromUriList(list);
                        return !paths.empty();
                    };
                    payload.image = [offer, imageType](BLImage& image) {
                        std::string data;
                        return !imageType.empty() && readDataOffer(offer, imageType, data) &&
                               image.read_from_data(data.data(), data.size()) == BL_SUCCESS;
                    };
                }
                const Point at = in.window->clientPoint(in.x, in.y);
                delivered = performDrop(*rootOf(in.window), at, offerOf(in), payload, sourceAllowsCopy(in), in.hoverView);
            } else {
                endDropHover(in.hoverView);
            }
            // Finished only when taken, and with the action agreed: otherwise the offer's destruction cancels the drag.
            if (delivered && wl_proxy_get_version(reinterpret_cast<wl_proxy*>(in.offer)) >= 3 &&
                dataOfferChosenAction(in.offer) == kCopy) {
                wl_data_offer_finish(in.offer);
            }
            in = Incoming{};
        }

        bool dragInApp() {
            return outgoing().active && outgoing().inApp;
        }

        void dragInAppMoved(WaylandWindow* window, double x, double y) {
            Outgoing& out = outgoing();
            if (out.window != window) {
                endDropHover(out.hoverView);
                out.window = window;
            }
            out.x = x;
            out.y = y;
            out.accepted = takesDrops(window) &&
                           updateDropHover(*rootOf(window), window->clientPoint(x, y), ownOffer(), out.hoverView);
        }

        void dragInAppReleased() {
            Outgoing& out = outgoing();
            bool delivered = false;
            if (out.accepted && takesDrops(out.window)) {
                delivered = performDrop(*rootOf(out.window), out.window->clientPoint(out.x, out.y), ownOffer(), ownPayload(),
                                        true, out.hoverView);
            }
            endOutgoing(delivered ? DropEffect::Copy : DropEffect::None);
        }

        void dragInAppCancelled() {
            endOutgoing(DropEffect::None);
        }

        void dragForgetWindow(WaylandWindow* window) {
            Incoming& in = incoming();
            if (in.window == window) {
                in.window = nullptr;
                in.hoverView = nullptr;   // the window's views are going with it
            }
            Outgoing& out = outgoing();
            if (out.window == window) {
                out.window = nullptr;
                out.hoverView = nullptr;
                out.accepted = false;
            }
        }

        void startNativeDrag(NativeWindowHandle handle, std::vector<VirtualFile>& files, const std::u16string& text,
                             bool providingFiles, const Point&, std::function<void(DropEffect)> done) {
            WaylandWindow* window = windowOf(handle);
            WaylandConnection* connection = WaylandConnection::existing();
            Outgoing& out = outgoing();
            wl_data_device* device = clipboardDataDevice();
            const bool inApp = connection != nullptr && connection->lastInputInjected;
            if (out.active) {
                // A new drag gesture: the pointer is back with us, so the last drag is over even if the compositor never
                // said so (it ignores a start_drag whose serial it doesn't take, and then sends nothing).
                endOutgoing(DropEffect::None);
            }
            if (window == nullptr || connection == nullptr || window->surface() == nullptr ||
                (!inApp && (device == nullptr || connection->dataDeviceManager == nullptr))) {
                done(DropEffect::None);
                return;
            }
            std::vector<std::wstring> paths;
            if (providingFiles ? !writeVirtualFiles(files, paths) : text.empty()) {
                done(DropEffect::None);
                return;
            }
            // The compositor has the pointer until the drag ends; the press that started it won't be released here.
            if (RootView* root = rootOf(window)) {
                WaylandAccess::clearCapture(*root);
            }
            out = Outgoing{};
            out.active = true;
            out.inApp = inApp;
            out.providingFiles = providingFiles;
            out.text = providingFiles ? std::u16string() : text;
            out.files = std::move(paths);
            out.done = std::move(done);
            if (inApp) {
                return;   // the injected moves that follow take it on
            }

            out.source = wl_data_device_manager_create_data_source(connection->dataDeviceManager);
            wl_data_source_add_listener(out.source, SourceEvents::listener(), nullptr);
            wl_data_source_offer(out.source, dragMarker().c_str());
            if (providingFiles) {
                wl_data_source_offer(out.source, kUriList);
            } else {
                for (const char* type : kTextTypes) {
                    wl_data_source_offer(out.source, type);
                }
            }
            if (wl_proxy_get_version(reinterpret_cast<wl_proxy*>(out.source)) >= 3) {
                wl_data_source_set_actions(out.source, kCopy);
            }
            makeIcon(*connection, *window, out);
            wl_data_device_start_drag(device, out.source, window->surface(), out.icon, connection->lastPressSerial);
            if (out.icon != nullptr) {
                wl_surface_attach(out.icon, out.iconBuffer, 0, 0);
                wl_surface_damage(out.icon, 0, 0, INT32_MAX, INT32_MAX);
                wl_surface_commit(out.icon);
            }
            wl_display_flush(connection->display);
        }

    }

}
