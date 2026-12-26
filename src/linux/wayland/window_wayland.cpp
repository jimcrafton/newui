// A Frame's Wayland window (docs/linux-wayland-port-plan.md 7.1-7.5): an xdg_toplevel, the decorations newui draws on
// compositors that leave them to the client (GNOME: title bar, caption buttons, border, a transparent resize margin),
// shared-memory buffers paced by frame callbacks, and pointer input split between the decorations and the RootView.
//
// A PopupFrame's window is a popup (plan 7.12): an xdg_popup placed by an xdg_positioner relative to its parent, with a
// grab, so the compositor gives it the keyboard and dismisses it (popup_done) on a click elsewhere. It has a border,
// rounded corners and a shadow, no title bar, and is only a surface while it is shown.
//
// The view renders into its own image (PresentSurface). present() records which client pixels changed; a commit
// brings a free buffer up to date (decorations if they changed since that buffer last had them, the client pixels it
// is behind on) and attaches it. While a frame callback is outstanding, commits wait for it, so a burst of repaints
// becomes one frame per refresh; a configure is answered at once.
#include "wayland.h"
#include "textinput_wayland.h"
#include "newui/application.h"
#include "newui/fontmanager.h"
#include "newui/keyboard_constants.h"
#include "newui/runloop.h"
#include "newui/uicolormanager.h"
#include "newui/uiinputmanager.h"
#include "../../controls_platform.h"

#include "xdg-shell-client-protocol.h"
#include "xdg-decoration-unstable-v1-client-protocol.h"
#include "viewporter-client-protocol.h"
#include "fractional-scale-v1-client-protocol.h"
#include "xdg-dialog-v1-client-protocol.h"
#include "xdg-activation-v1-client-protocol.h"
#include "xdg-foreign-unstable-v2-client-protocol.h"

#include <linux/input-event-codes.h>
#include <sys/mman.h>
#include <unistd.h>

#include <algorithm>
#include <cstdlib>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace newui {

    namespace detail {

        namespace {

            // Decoration metrics, logical units. The caption buttons follow Windows 11 (46 × 32).
            constexpr int kTitleBar = 32;
            constexpr int kBorder = 1;
            constexpr int kResizeMargin = 8;     // outside the border: transparent, but grabs for resizing
            constexpr int kResizeCorner = 16;    // how far along an edge a corner grab reaches
            constexpr int kCaptionButton = 46;
            constexpr int kCornerRadius = 8;     // Windows 11's
            constexpr int kMinWidth = 3 * kCaptionButton + 60;
            constexpr int kMinHeight = kTitleBar + 2 * kBorder + 20;
            constexpr int kDefaultWidth = 800, kDefaultHeight = 600;
            constexpr std::size_t kMaxBuffers = 4;

            // The window of the latest press in a client area: a double-click is two presses on one window, as on Windows
            // (a click on a popup in between breaks the pair).
            WaylandWindow* lastClickWindow = nullptr;

            std::vector<WaylandWindow*>& allWindows() {
                static std::vector<WaylandWindow*> windows;
                return windows;
            }

            std::uint32_t buttonMask(std::uint32_t button) {
                switch (button) {
                    case BTN_LEFT: return mbmLeftButton;
                    case BTN_RIGHT: return mbmRightButton;
                    case BTN_MIDDLE: return mbmMiddleButton;
                    default: return mbmUndefined;
                }
            }

            const char* const* resizeCursor(std::uint32_t edges) {
                static const char* const n[] = { "n-resize", "top_side", nullptr };
                static const char* const s[] = { "s-resize", "bottom_side", nullptr };
                static const char* const w[] = { "w-resize", "left_side", nullptr };
                static const char* const e[] = { "e-resize", "right_side", nullptr };
                static const char* const nw[] = { "nw-resize", "top_left_corner", nullptr };
                static const char* const ne[] = { "ne-resize", "top_right_corner", nullptr };
                static const char* const sw[] = { "sw-resize", "bottom_left_corner", nullptr };
                static const char* const se[] = { "se-resize", "bottom_right_corner", nullptr };
                switch (edges) {
                    case XDG_TOPLEVEL_RESIZE_EDGE_TOP: return n;
                    case XDG_TOPLEVEL_RESIZE_EDGE_BOTTOM: return s;
                    case XDG_TOPLEVEL_RESIZE_EDGE_LEFT: return w;
                    case XDG_TOPLEVEL_RESIZE_EDGE_RIGHT: return e;
                    case XDG_TOPLEVEL_RESIZE_EDGE_TOP_LEFT: return nw;
                    case XDG_TOPLEVEL_RESIZE_EDGE_TOP_RIGHT: return ne;
                    case XDG_TOPLEVEL_RESIZE_EDGE_BOTTOM_LEFT: return sw;
                    default: return se;
                }
            }

            const char* const* arrowCursor() {
                static const char* const arrow[] = { "default", "left_ptr", nullptr };
                return arrow;
            }

            BLRgba32 rgba(const Color& color) { return color.toBLRgba32(); }

            // UTF-8 to UTF-16; a malformed sequence is skipped.
            std::u16string utf16(const std::string& text) {
                std::u16string out;
                std::size_t i = 0;
                while (i < text.size()) {
                    const unsigned char lead = static_cast<unsigned char>(text[i]);
                    std::size_t extra = 0;
                    std::uint32_t cp = 0;
                    if (lead < 0x80) { cp = lead; }
                    else if ((lead & 0xE0) == 0xC0) { cp = lead & 0x1Fu; extra = 1; }
                    else if ((lead & 0xF0) == 0xE0) { cp = lead & 0x0Fu; extra = 2; }
                    else if ((lead & 0xF8) == 0xF0) { cp = lead & 0x07u; extra = 3; }
                    else { ++i; continue; }
                    if (i + extra >= text.size()) {
                        break;   // a sequence cut short at the end
                    }
                    bool ok = true;
                    for (std::size_t k = 1; k <= extra; ++k) {
                        const unsigned char next = static_cast<unsigned char>(text[i + k]);
                        ok = ok && (next & 0xC0) == 0x80;
                        cp = (cp << 6) | (next & 0x3Fu);
                    }
                    i += extra + 1;
                    if (!ok) {
                        continue;
                    }
                    if (cp >= 0x10000) {
                        cp -= 0x10000;
                        out.push_back(char16_t(0xD800 + (cp >> 10)));
                        out.push_back(char16_t(0xDC00 + (cp & 0x3FF)));
                    } else {
                        out.push_back(char16_t(cp));
                    }
                }
                return out;
            }

        }

        bool WaylandAccess::quitsWith(const Frame& f) { return Application::instance().quitsWith(f); }

        WaylandWindow* windowOf(NativeWindowHandle handle) {
            if (handle == nullptr) {
                return nullptr;
            }
            auto* h = static_cast<WaylandHandle*>(handle);
            return h->kind == WaylandHandle::Kind::Window ? static_cast<WaylandWindow*>(h)
                                                          : static_cast<WaylandView*>(h)->window;
        }

        struct WaylandWindow::Events {
            static void surfaceConfigure(void* data, xdg_surface*, std::uint32_t serial) {
                static_cast<WaylandWindow*>(data)->configureSurface(serial);
            }

            static void toplevelConfigure(void* data, xdg_toplevel*, std::int32_t width, std::int32_t height, wl_array* states) {
                static_cast<WaylandWindow*>(data)->configureToplevel(width, height, states);
            }

            static void toplevelClose(void* data, xdg_toplevel*) {
                // A window under a modal dialog doesn't close at the user's request (nor by its close button, which
                // takes no clicks then); the app can still close it.
                auto* window = static_cast<WaylandWindow*>(data);
                if (window->toplevel()->isEnabled()) {
                    window->requestClose();
                }
            }

            static void popupConfigure(void* data, xdg_popup*, std::int32_t x, std::int32_t y, std::int32_t width,
                                       std::int32_t height) {
                static_cast<WaylandWindow*>(data)->configurePopup(x, y, width, height);
            }

            static void popupDone(void* data, xdg_popup*) {
                static_cast<WaylandWindow*>(data)->popupDone();
            }

            static void popupRepositioned(void*, xdg_popup*, std::uint32_t) {}

            static void toplevelBounds(void*, xdg_toplevel*, std::int32_t, std::int32_t) {}
            // Sent before a configure, which applies it; an empty list means none of them.
            static void toplevelCapabilities(void* data, xdg_toplevel*, wl_array* capabilities) {
                auto* w = static_cast<WaylandWindow*>(data);
                w->pendingCanMaximize_ = w->pendingCanMinimize_ = w->pendingCanWindowMenu_ = false;
                const auto* capability = static_cast<const std::uint32_t*>(capabilities->data);
                for (std::size_t i = 0; i < capabilities->size / sizeof(std::uint32_t); ++i) {
                    switch (capability[i]) {
                        case XDG_TOPLEVEL_WM_CAPABILITIES_MAXIMIZE: w->pendingCanMaximize_ = true; break;
                        case XDG_TOPLEVEL_WM_CAPABILITIES_MINIMIZE: w->pendingCanMinimize_ = true; break;
                        case XDG_TOPLEVEL_WM_CAPABILITIES_WINDOW_MENU: w->pendingCanWindowMenu_ = true; break;
                        default: break;
                    }
                }
            }

            static void decorationConfigure(void* data, zxdg_toplevel_decoration_v1*, std::uint32_t mode) {
                auto* w = static_cast<WaylandWindow*>(data);
                w->pendingServerDecorations_ = mode == ZXDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE;
            }

            static void frameDone(void* data, wl_callback*, std::uint32_t) {
                static_cast<WaylandWindow*>(data)->frameDone();
            }

            static void bufferRelease(void* data, wl_buffer* buffer) {
                static_cast<WaylandWindow*>(data)->bufferReleased(buffer);
            }

            static void surfaceEnter(void* data, wl_surface*, wl_output* output) {
                static_cast<WaylandWindow*>(data)->surfaceEnter(output);
            }

            static void surfaceLeave(void* data, wl_surface*, wl_output* output) {
                static_cast<WaylandWindow*>(data)->surfaceLeave(output);
            }

            static void preferredBufferScale(void* data, wl_surface*, std::int32_t factor) {
                auto* w = static_cast<WaylandWindow*>(data);
                w->preferredBufferScale_ = std::max(1, factor);
                w->updateScale();
            }

            static void preferredBufferTransform(void*, wl_surface*, std::uint32_t) {}

            static void preferredScale(void* data, wp_fractional_scale_v1*, std::uint32_t scale) {
                auto* w = static_cast<WaylandWindow*>(data);
                w->preferredScale120_ = int(scale);
                w->updateScale();
            }

            static const wl_surface_listener* wlSurface() {
                static const wl_surface_listener l = { &surfaceEnter, &surfaceLeave, &preferredBufferScale,
                                                       &preferredBufferTransform };
                return &l;
            }

            static const wp_fractional_scale_v1_listener* fractional() {
                static const wp_fractional_scale_v1_listener l = { &preferredScale };
                return &l;
            }

            static const xdg_surface_listener* surface() {
                static const xdg_surface_listener l = [] {
                    xdg_surface_listener result{};
                    result.configure = &surfaceConfigure;
                    return result;
                }();
                return &l;
            }

            static const xdg_toplevel_listener* toplevel() {
                static const xdg_toplevel_listener l = [] {
                    xdg_toplevel_listener result{};
                    result.configure = &toplevelConfigure;
                    result.close = &toplevelClose;
                    result.configure_bounds = &toplevelBounds;
                    result.wm_capabilities = &toplevelCapabilities;
                    return result;
                }();
                return &l;
            }

            static const xdg_popup_listener* popup() {
                static const xdg_popup_listener l = [] {
                    xdg_popup_listener result{};
                    result.configure = &popupConfigure;
                    result.popup_done = &popupDone;
                    result.repositioned = &popupRepositioned;
                    return result;
                }();
                return &l;
            }

            static const zxdg_toplevel_decoration_v1_listener* decoration() {
                static const zxdg_toplevel_decoration_v1_listener l = { &decorationConfigure };
                return &l;
            }

            static const wl_callback_listener* frame() {
                static const wl_callback_listener l = { &frameDone };
                return &l;
            }

            static const wl_buffer_listener* buffer() {
                static const wl_buffer_listener l = { &bufferRelease };
                return &l;
            }
        };

        WaylandWindow::WaylandWindow(Frame& frame) : WaylandHandle(Kind::Window), frame_(&frame) {
            allWindows().push_back(this);
            takesKeyboard_ = true;
        }

        WaylandWindow::WaylandWindow(Frame& frame, WaylandWindow* parent)
            : WaylandHandle(Kind::Window), frame_(&frame), popupRole_(true), parent_(parent) {
            allWindows().push_back(this);
            // A popup is drawn as an active window's, and starts at its parent's scale.
            activated_ = pendingActivated_ = true;
            scale120_ = parent->scale120_;
        }

        WaylandWindow::WaylandWindow(WaylandWindow* parent)
            : WaylandHandle(Kind::Window), frame_(nullptr), popupRole_(true), takesKeyboard_(true), parent_(parent) {
            allWindows().push_back(this);
            activated_ = pendingActivated_ = true;
            scale120_ = parent->scale120_;
        }

        WaylandWindow* WaylandWindow::keyboardTarget() {
            WaylandWindow* window = this;
            // A popup that doesn't take the keyboard passes it to its parent, a toplevel to its owner (a ToolFrame that
            // doesn't activate on a click: Wayland can't keep a click from giving it the keyboard).
            while (!window->takesKeyboard_) {
                WaylandWindow* next = window->popupRole_ ? window->parent_ : window->owner_;
                if (next == nullptr) {
                    break;
                }
                window = next;
            }
            return window;
        }

        WaylandWindow* WaylandWindow::injectedKeyTarget() {
            const auto& windows = allWindows();
            for (auto it = windows.rbegin(); it != windows.rend(); ++it) {
                if ((*it)->popupRole_ && (*it)->takesKeyboard_ && (*it)->isShown() && (*it)->toplevel() == this) {
                    return *it;
                }
            }
            return this;
        }

        void WaylandWindow::destroyPopups() {
            for (;;) {
                const auto& windows = allWindows();
                auto child = std::find_if(windows.begin(), windows.end(), [this](WaylandWindow* w) {
                    return w->parent_ == this || w->owner_ == this;
                });
                if (child == windows.end()) {
                    break;
                }
                if ((*child)->isBare()) {
                    (*child)->orphan();
                } else {
                    (*child)->destroy();
                }
            }
        }

        // As the Mac does when a PopupTool's owner closes: it is dismissed (and frees itself, and this window with it).
        void WaylandWindow::orphan() {
            hidePopup();
            parent_ = nullptr;
            RunLoop::current().post(this, [this]() {
                if (onPopupDone) {
                    onPopupDone();
                }
            });
        }

        void WaylandWindow::destroyOwned() {
            destroyPopups();
            delete this;
        }

        WaylandWindow::~WaylandWindow() {
            RunLoop::current().cancelPosts(this);
            if (lastClickWindow == this) {
                lastClickWindow = nullptr;
            }
            destroySurface();
            auto& windows = allWindows();
            windows.erase(std::remove(windows.begin(), windows.end(), this), windows.end());
            if (WaylandConnection* connection = WaylandConnection::get()) {
                connection->forgetWindow(this);
            }
            if (view_ != nullptr) {
                view_->window = nullptr;
            }
        }

        WaylandWindow* WaylandWindow::toplevel() {
            WaylandWindow* window = this;
            while (window->parent_ != nullptr) {
                window = window->parent_;
            }
            return window;
        }

        void WaylandWindow::createSurface() {
            WaylandConnection* connection = WaylandConnection::get();
            surface_ = wl_compositor_create_surface(connection->compositor);
            wl_surface_add_listener(surface_, Events::wlSurface(), this);
            // A viewport where the compositor has fractional scales (or NEWUI_SCALE asks for one): the buffer is then
            // any size, and the viewport shows it at the logical size. Otherwise integer scales, set_buffer_scale.
            const int forced = WaylandConnection::forcedScale120();
            if (connection->viewporter != nullptr && (connection->fractionalScale != nullptr || forced % 120 != 0)) {
                viewport_ = wp_viewporter_get_viewport(connection->viewporter, surface_);
                if (connection->fractionalScale != nullptr) {
                    fractionalScale_ = wp_fractional_scale_manager_v1_get_fractional_scale(connection->fractionalScale, surface_);
                    wp_fractional_scale_v1_add_listener(fractionalScale_, Events::fractional(), this);
                }
            }
        }

        void WaylandWindow::destroySurface() {
            surfaceViewsWindowGone(*this);   // their subsurfaces first
            // Popups go before the surface they are popups of, the topmost first (xdg-shell requires both).
            for (;;) {
                const auto& windows = allWindows();
                auto child = std::find_if(windows.begin(), windows.end(), [this](WaylandWindow* w) {
                    return w->parent_ == this && w->surface_ != nullptr;
                });
                if (child == windows.end()) {
                    break;
                }
                if ((*child)->isBare()) {
                    (*child)->orphan();   // a PopupTool is dismissed with what it was opened on
                } else {
                    (*child)->hidePopup();
                }
            }
            if (frameCallback_ != nullptr) {
                wl_callback_destroy(frameCallback_);
                frameCallback_ = nullptr;
            }
            // Buffers go with the surface: the compositor needn't release what a destroyed surface showed.
            for (auto& buffer : buffers_) {
                wl_buffer_destroy(buffer->buffer);
                munmap(buffer->data, buffer->bytes);
            }
            buffers_.clear();
            if (decoration_ != nullptr) {
                zxdg_toplevel_decoration_v1_destroy(decoration_);
                decoration_ = nullptr;
            }
            if (fractionalScale_ != nullptr) {
                wp_fractional_scale_v1_destroy(fractionalScale_);
                fractionalScale_ = nullptr;
            }
            if (viewport_ != nullptr) {
                wp_viewport_destroy(viewport_);
                viewport_ = nullptr;
            }
            if (dialog_ != nullptr) {
                xdg_dialog_v1_destroy(dialog_);
                dialog_ = nullptr;
            }
            if (activationToken_ != nullptr) {
                xdg_activation_token_v1_destroy(activationToken_);
                activationToken_ = nullptr;
            }
            if (exported_ != nullptr) {
                zxdg_exported_v2_destroy(exported_);
                exported_ = nullptr;
            }
            exportedHandle_.clear();
            if (toplevel_ != nullptr) {
                xdg_toplevel_destroy(toplevel_);
                toplevel_ = nullptr;
            }
            if (popup_ != nullptr) {
                xdg_popup_destroy(popup_);
                popup_ = nullptr;
            }
            if (xdgSurface_ != nullptr) {
                xdg_surface_destroy(xdgSurface_);
                xdgSurface_ = nullptr;
            }
            if (surface_ != nullptr) {
                wl_surface_destroy(surface_);
                surface_ = nullptr;
            }
            outputs_.clear();
            preferredScale120_ = 0;
            preferredBufferScale_ = 0;
            bufferScale_ = 1;
            configured_ = false;
            started_ = false;
            needsCommit_ = false;
            pendingDamage_ = PixelRect{};
        }

        WaylandWindow* WaylandWindow::fromSurface(wl_surface* surface) {
            for (WaylandWindow* window : allWindows()) {
                if (window->surface_ == surface) {
                    return window;
                }
            }
            return nullptr;
        }

        bool WaylandWindow::create(const std::string& title, const std::string& appId, const Size& size) {
            if (WaylandConnection::get() == nullptr) {
                return false;
            }
            prepare(title, appId, size, nullptr);
            return showToplevel();
        }

        void WaylandWindow::prepare(const std::string& title, const std::string& appId, const Size& size, WaylandWindow* owner) {
            title_ = title;
            appId_ = appId;
            owner_ = owner;
            scale120_ = owner != nullptr ? owner->scale120_ : wantedScale120();
            // The size asked for is device pixels at the scale known now (NEWUI_SCALE, else 1, else the owner's: the
            // compositor says which outputs the window is on only once it is shown); from then on the logical size is
            // kept.
            width_ = size.width >= 1.0f ? int(std::lround(size.width / scale())) : kDefaultWidth;
            height_ = size.height >= 1.0f ? int(std::lround(size.height / scale())) : kDefaultHeight;
            width_ = std::max(width_, minWidth());
            height_ = std::max(height_, minHeight());
        }

        Size WaylandWindow::decorationExtent(float scale) {
            return Size(std::ceil(2.0f * kBorder * scale), std::ceil((kTitleBar + 2.0f * kBorder) * scale));
        }

        int WaylandWindow::minWidth() const {
            return std::max(kMinWidth, int(std::ceil(minimumSize_.width / scale())));
        }

        int WaylandWindow::minHeight() const {
            return std::max(kMinHeight, int(std::ceil(minimumSize_.height / scale())));
        }

        void WaylandWindow::setMinimumSize(const Size& size) {
            minimumSize_ = size;
            if (toplevel_ != nullptr) {
                xdg_toplevel_set_min_size(toplevel_, minWidth(), minHeight());
            }
        }

        bool WaylandWindow::showToplevel() {
            if (surface_ != nullptr) {
                return configured_;
            }
            WaylandConnection* connection = WaylandConnection::get();
            if (connection == nullptr) {
                return false;
            }
            createSurface();
            if (owner_ == nullptr) {
                scale120_ = wantedScale120();
            }

            xdgSurface_ = xdg_wm_base_get_xdg_surface(connection->wmBase, surface_);
            xdg_surface_add_listener(xdgSurface_, Events::surface(), this);
            toplevel_ = xdg_surface_get_toplevel(xdgSurface_);
            xdg_toplevel_add_listener(toplevel_, Events::toplevel(), this);
            xdg_toplevel_set_title(toplevel_, title_.c_str());
            if (!appId_.empty()) {
                xdg_toplevel_set_app_id(toplevel_, appId_.c_str());
            }
            if (owner_ != nullptr && owner_->toplevel_ != nullptr) {
                xdg_toplevel_set_parent(toplevel_, owner_->toplevel_);
            }
            if (isDialog_) {
                // Fixed, as a Windows dialog frame and the Mac's panel are: the user doesn't resize it.
                xdg_toplevel_set_min_size(toplevel_, width_, height_);
                xdg_toplevel_set_max_size(toplevel_, width_, height_);
            } else {
                xdg_toplevel_set_min_size(toplevel_, minWidth(), minHeight());
            }
            // Before the first commit, so the compositor maps it as a (modal) dialog from the start.
            updateDialog();

            if (connection->decorationManager != nullptr) {
                decoration_ = zxdg_decoration_manager_v1_get_toplevel_decoration(connection->decorationManager, toplevel_);
                zxdg_toplevel_decoration_v1_add_listener(decoration_, Events::decoration(), this);
                zxdg_toplevel_decoration_v1_set_mode(decoration_, ZXDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE);
            }

            // The first commit carries no buffer; drawing waits for the configure it brings.
            wl_surface_commit(surface_);
            for (int tries = 0; !configured_ && tries < 8; ++tries) {
                if (wl_display_roundtrip(connection->display) < 0) {
                    return false;
                }
            }
            return configured_;
        }

        void WaylandWindow::setModal(bool modal) {
            modal_ = modal;
            updateDialog();
        }

        void WaylandWindow::updateDialog() {
            WaylandConnection* connection = WaylandConnection::existing();
            if (!isDialog_ || toplevel_ == nullptr || connection == nullptr || connection->wmDialog == nullptr) {
                return;
            }
            if (dialog_ == nullptr) {
                dialog_ = xdg_wm_dialog_v1_get_xdg_dialog(connection->wmDialog, toplevel_);
            }
            if (modal_) {
                xdg_dialog_v1_set_modal(dialog_);
            } else {
                xdg_dialog_v1_unset_modal(dialog_);
            }
        }

        namespace {

            // The token the launcher gave the process, taken once (empty: none, or used).
            std::string takeLaunchToken() {
                static bool taken = false;
                if (taken) {
                    return std::string();
                }
                taken = true;
                const char* token = std::getenv("XDG_ACTIVATION_TOKEN");
                std::string value = token != nullptr ? token : "";
                unsetenv("XDG_ACTIVATION_TOKEN");
                unsetenv("DESKTOP_STARTUP_ID");   // X11's, which some launchers set alongside
                return value;
            }

        }

        struct WaylandWindow::ActivationEvents {
            static void done(void* data, xdg_activation_token_v1* token, const char* value) {
                auto* window = static_cast<WaylandWindow*>(data);
                WaylandConnection* connection = WaylandConnection::existing();
                if (connection != nullptr && connection->activation != nullptr && window->surface_ != nullptr && value != nullptr) {
                    xdg_activation_v1_activate(connection->activation, value, window->surface_);
                }
                xdg_activation_token_v1_destroy(token);
                window->activationToken_ = nullptr;
            }
            static const xdg_activation_token_v1_listener* listener() {
                static const xdg_activation_token_v1_listener l = { &done };
                return &l;
            }
        };

        void WaylandWindow::activate() {
            WaylandConnection* connection = WaylandConnection::existing();
            const std::string launch = takeLaunchToken();
            if (connection == nullptr || connection->activation == nullptr || surface_ == nullptr || popupRole_) {
                return;
            }
            if (!launch.empty()) {
                xdg_activation_v1_activate(connection->activation, launch.c_str(), surface_);
                return;
            }
            WaylandWindow* focused = connection->keyboardWindow();
            if (focused == nullptr || focused == this || focused->surface_ == nullptr || connection->lastInputInjected ||
                connection->lastInputSerial == 0 || activationToken_ != nullptr) {
                return;
            }
            activationToken_ = xdg_activation_v1_get_activation_token(connection->activation);
            xdg_activation_token_v1_add_listener(activationToken_, ActivationEvents::listener(), this);
            xdg_activation_token_v1_set_serial(activationToken_, connection->lastInputSerial, connection->seat);
            xdg_activation_token_v1_set_surface(activationToken_, focused->toplevel()->surface_);
            if (!appId_.empty()) {
                xdg_activation_token_v1_set_app_id(activationToken_, appId_.c_str());
            }
            xdg_activation_token_v1_commit(activationToken_);
        }

        struct WaylandWindow::ExportEvents {
            static void handle(void* data, zxdg_exported_v2*, const char* handle) {
                static_cast<WaylandWindow*>(data)->exportedHandle_ = handle != nullptr ? handle : "";
            }
            static const zxdg_exported_v2_listener* listener() {
                static const zxdg_exported_v2_listener l = { &handle };
                return &l;
            }
        };

        std::string WaylandWindow::exportedHandle() {
            WaylandWindow* window = toplevel();
            WaylandConnection* connection = WaylandConnection::existing();
            if (connection == nullptr || connection->exporter == nullptr || window->surface_ == nullptr || window->popupRole_) {
                return std::string();
            }
            if (window->exported_ == nullptr) {
                window->exported_ = zxdg_exporter_v2_export_toplevel(connection->exporter, window->surface_);
                zxdg_exported_v2_add_listener(window->exported_, ExportEvents::listener(), window);
                // The handle comes back as an event: wait for it.
                for (int tries = 0; window->exportedHandle_.empty() && tries < 4; ++tries) {
                    if (wl_display_roundtrip(connection->display) < 0) {
                        break;
                    }
                }
            }
            return window->exportedHandle_;
        }

        void WaylandWindow::disable() {
            if (disabled_++ != 0) {
                return;
            }
            // A press in progress ends here (its release goes nowhere), and the view hears the pointer leave.
            RootView* root = view_ != nullptr ? view_->owner : nullptr;
            if (grab_ == Grab::Client && root != nullptr) {
                WaylandAccess::clearCapture(*root);
            }
            if (hover_ == Area::Client && root != nullptr) {
                WaylandAccess::mouseLeft(*root, clientPoint(pointerX_, pointerY_), buttonsDown_, keys());
            }
            const bool buttonShown = hover_ == Area::Minimize || hover_ == Area::Maximize || hover_ == Area::Close ||
                                     pressed_ != Area::None;
            hover_ = Area::None;
            pressed_ = Area::None;
            grab_ = Grab::None;
            buttonsDown_ = 0;
            if (buttonShown) {
                decorationsChanged();
            }
        }

        void WaylandWindow::enable() {
            if (disabled_ == 0 || --disabled_ != 0) {
                return;
            }
            // The pointer may be over it already: the view hears it come in.
            WaylandConnection* connection = WaylandConnection::existing();
            if (connection != nullptr && connection->pointerWindow() == this) {
                std::uint32_t edges = 0;
                setHover(hitTest(pointerX_, pointerY_, edges), pointerX_, pointerY_);
            }
        }

        // Screen rectangles to logical units in the parent's geometry.
        void WaylandWindow::placePopup(const Rect& bounds, const Rect& anchor) {
            if (parent_ == nullptr) {
                return;
            }
            const float s = parent_->scale();
            const Point origin = parent_->screenOrigin();
            popupRect_ = BLRectI(int(std::lround((bounds.left() - origin.x) / s)), int(std::lround((bounds.top() - origin.y) / s)),
                                 std::max(1, int(std::lround(bounds.width() / s))), std::max(1, int(std::lround(bounds.height() / s))));
            popupHasAnchor_ = anchor.width() > 0.0f && anchor.height() > 0.0f;
            if (popupHasAnchor_) {
                const int left = int(std::floor((anchor.left() - origin.x) / s)), top = int(std::floor((anchor.top() - origin.y) / s));
                const int right = int(std::ceil((anchor.right() - origin.x) / s)), bottom = int(std::ceil((anchor.bottom() - origin.y) / s));
                popupAnchor_ = BLRectI(left, top, std::max(1, right - left), std::max(1, bottom - top));
            }
            if (!isShown()) {
                popupX_ = popupRect_.x;
                popupY_ = popupRect_.y;
                width_ = popupRect_.w;
                height_ = popupRect_.h;
                return;
            }
            WaylandConnection* connection = WaylandConnection::get();
            if (connection->wmBaseVersion >= XDG_POPUP_REPOSITION_SINCE_VERSION) {
                xdg_positioner* positioner = makePositioner();
                xdg_popup_reposition(popup_, positioner, ++repositionToken_);
                xdg_positioner_destroy(positioner);
            } else {
                hidePopup();
                showPopup();
            }
        }

        // Below or above the anchor (flipped by the compositor if there is no room on that side), else at the point asked
        // for; slid sideways and shortened to stay on the screen.
        xdg_positioner* WaylandWindow::makePositioner() const {
            WaylandConnection* connection = WaylandConnection::get();
            xdg_positioner* positioner = xdg_wm_base_create_positioner(connection->wmBase);
            const BLRectI& r = popupRect_;
            const BLRectI& a = popupAnchor_;
            xdg_positioner_set_size(positioner, r.w, r.h);
            std::uint32_t adjust = XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_FLIP_Y | XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_SLIDE_X |
                                   XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_RESIZE_Y;
            if (popupHasAnchor_ && r.x >= a.x + a.w - 1) {
                // Beside it (a submenu): flipped to its left side when there is no room on the right.
                xdg_positioner_set_anchor_rect(positioner, a.x, a.y, a.w, a.h);
                xdg_positioner_set_anchor(positioner, XDG_POSITIONER_ANCHOR_TOP_RIGHT);
                xdg_positioner_set_gravity(positioner, XDG_POSITIONER_GRAVITY_BOTTOM_RIGHT);
                xdg_positioner_set_offset(positioner, r.x - (a.x + a.w), r.y - a.y);
                adjust = XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_FLIP_X | XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_SLIDE_Y |
                         XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_RESIZE_Y;
            } else if (popupHasAnchor_ && r.y >= a.y + a.h - 1) {
                xdg_positioner_set_anchor_rect(positioner, a.x, a.y, a.w, a.h);
                xdg_positioner_set_anchor(positioner, XDG_POSITIONER_ANCHOR_BOTTOM_LEFT);
                xdg_positioner_set_gravity(positioner, XDG_POSITIONER_GRAVITY_BOTTOM_RIGHT);
                xdg_positioner_set_offset(positioner, r.x - a.x, r.y - (a.y + a.h));
            } else if (popupHasAnchor_ && r.y + r.h <= a.y + 1) {
                xdg_positioner_set_anchor_rect(positioner, a.x, a.y, a.w, a.h);
                xdg_positioner_set_anchor(positioner, XDG_POSITIONER_ANCHOR_TOP_LEFT);
                xdg_positioner_set_gravity(positioner, XDG_POSITIONER_GRAVITY_TOP_RIGHT);
                xdg_positioner_set_offset(positioner, r.x - a.x, r.y + r.h - a.y);
            } else {
                xdg_positioner_set_anchor_rect(positioner, r.x, r.y, 1, 1);
                xdg_positioner_set_anchor(positioner, XDG_POSITIONER_ANCHOR_TOP_LEFT);
                xdg_positioner_set_gravity(positioner, XDG_POSITIONER_GRAVITY_BOTTOM_RIGHT);
            }
            // A bare popup shows an image of a fixed size: slid onto the screen, never shortened.
            xdg_positioner_set_constraint_adjustment(positioner, isBare()
                ? XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_SLIDE_X | XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_SLIDE_Y
                : adjust);
            if (connection->wmBaseVersion >= XDG_POSITIONER_SET_REACTIVE_SINCE_VERSION) {
                xdg_positioner_set_reactive(positioner);   // placed again if the parent moves or resizes
            }
            return positioner;
        }

        bool WaylandWindow::showPopup() {
            if (surface_ != nullptr) {
                return configured_;
            }
            WaylandConnection* connection = WaylandConnection::get();
            if (connection == nullptr || parent_ == nullptr || parent_->xdgSurface_ == nullptr) {
                return false;
            }
            createSurface();
            scale120_ = wantedScale120();
            width_ = pendingWidth_ = popupRect_.w;
            height_ = pendingHeight_ = popupRect_.h;
            xdgSurface_ = xdg_wm_base_get_xdg_surface(connection->wmBase, surface_);
            xdg_surface_add_listener(xdgSurface_, Events::surface(), this);
            xdg_positioner* positioner = makePositioner();
            popup_ = xdg_surface_get_popup(xdgSurface_, parent_->xdgSurface_, positioner);
            xdg_positioner_destroy(positioner);
            xdg_popup_add_listener(popup_, Events::popup(), this);
            // The grab: the keyboard comes here, and a click outside dismisses the popup. Without a recent input event
            // the compositor refuses it, which dismisses the popup at once.
            // Injected input has no serial: such a popup has no grab, and an injected press elsewhere dismisses it
            // (dismissPopupsOutside()).
            grabbed_ = connection->seat != nullptr && !connection->lastInputInjected;
            if (grabbed_) {
                xdg_popup_grab(popup_, connection->seat, connection->lastInputSerial);
            }

            wl_surface_commit(surface_);
            for (int tries = 0; !configured_ && surface_ != nullptr && tries < 8; ++tries) {
                if (wl_display_roundtrip(connection->display) < 0) {
                    break;
                }
            }
            if (!configured_) {
                destroySurface();
                return false;
            }
            start();
            lastClickWindow = nullptr;   // the click that opened it is no first half of a double-click
            return true;
        }

        void WaylandWindow::hidePopup() {
            if (surface_ == nullptr) {
                return;
            }
            if (hover_ != Area::None || grab_ != Grab::None) {
                pointerLeave();
            }
            destroySurface();
            if (WaylandConnection* connection = WaylandConnection::get()) {
                connection->forgetWindow(this);
            }
        }

        void WaylandWindow::configurePopup(std::int32_t x, std::int32_t y, std::int32_t width, std::int32_t height) {
            pendingPopupX_ = x;
            pendingPopupY_ = y;
            pendingWidth_ = width;
            pendingHeight_ = height;
        }

        void WaylandWindow::popupDone() {
            if (dismissing_ || !isShown()) {
                return;
            }
            dismissing_ = true;
            // The compositor's popup goes at once, so none is left behind for a later turn. Its owner hears on a later
            // turn, not from inside the event: it may free the popup.
            hidePopup();
            RunLoop::current().post(this, [this]() {
                dismissing_ = false;
                if (onPopupDone) {
                    onPopupDone();
                }
            });
        }

        const WaylandWindow* WaylandWindow::ownerRoot() const {
            const WaylandWindow* window = this;
            for (;;) {
                while (window->parent_ != nullptr) {
                    window = window->parent_;
                }
                if (window->owner_ == nullptr) {
                    return window;
                }
                window = window->owner_;
            }
        }

        Point WaylandWindow::screenOrigin() const {
            if (!popupRole_ && owner_ != nullptr) {
                constexpr float kGap = 32.0f;
                const Point origin = owner_->screenOrigin();
                float x = origin.x + owner_->geometrySize().width + kGap;
                for (WaylandWindow* w : allWindows()) {
                    if (w == this) {
                        break;
                    }
                    if (w->owner_ == owner_ && !w->popupRole_ && w->isShown()) {
                        x += w->geometrySize().width + kGap;
                    }
                }
                return Point(x, origin.y);
            }
            if (!popupRole_ || parent_ == nullptr) {
                return Point(0.0f, 0.0f);
            }
            const float s = parent_->scale();
            const Point origin = parent_->screenOrigin();
            return Point(origin.x + float(popupX_) * s, origin.y + float(popupY_) * s);
        }

        WaylandWindow* WaylandWindow::injectionTarget() {
            const auto& windows = allWindows();
            for (auto it = windows.rbegin(); it != windows.rend(); ++it) {
                // configured: laid out at its size. Not a window that belongs to another (a ToolFrame).
                if (!(*it)->popupRole_ && (*it)->owner_ == nullptr && (*it)->isShown() && (*it)->started_) {
                    return *it;
                }
            }
            return nullptr;
        }

        WaylandWindow* WaylandWindow::windowAt(const Point& screen) {
            const auto& windows = allWindows();
            for (auto it = windows.rbegin(); it != windows.rend(); ++it) {
                WaylandWindow* w = *it;
                if (w == this || !w->isShown() || w->ownerRoot() != this) {
                    continue;
                }
                const Point origin = w->screenOrigin();
                const Size size = w->geometrySize();
                if (screen.x >= origin.x && screen.y >= origin.y && screen.x < origin.x + size.width &&
                    screen.y < origin.y + size.height) {
                    return w;
                }
            }
            return this;
        }

        Point WaylandWindow::surfacePoint(const Point& screen) const {
            const Point origin = screenOrigin();
            const float s = scale();
            return Point((screen.x - origin.x) / s + float(margin()), (screen.y - origin.y) / s + float(margin()));
        }

        Point WaylandWindow::screenPoint(double x, double y) const {
            const Point origin = screenOrigin();
            const float s = scale();
            return Point(origin.x + (float(x) - float(margin())) * s, origin.y + (float(y) - float(margin())) * s);
        }

        void WaylandWindow::destroyToplevels() {
            for (;;) {
                const auto& windows = allWindows();
                auto it = std::find_if(windows.rbegin(), windows.rend(), [](WaylandWindow* w) { return !w->popupRole_; });
                if (it == windows.rend()) {
                    return;
                }
                (*it)->destroy();
            }
        }

        bool WaylandWindow::dismissPopupsOutside(WaylandWindow* window) {
            bool any = false;
            for (WaylandWindow* w : std::vector<WaylandWindow*>(allWindows())) {
                if (!w->popupRole_ || !w->isShown()) {
                    continue;
                }
                bool keep = false;
                for (WaylandWindow* at = window; at != nullptr && !keep; at = at->parent_) {
                    keep = at == w;
                }
                if (!keep) {
                    w->popupDone();
                    any = true;
                }
            }
            return any;
        }

        void WaylandWindow::start() {
            started_ = true;
            applyConfigure();
        }

        void WaylandWindow::setTitle(const std::string& title) {
            if (title == title_) {
                return;
            }
            title_ = title;
            if (toplevel_ != nullptr) {
                xdg_toplevel_set_title(toplevel_, title.c_str());
            }
            decorationsChanged();
        }

        int WaylandWindow::margin() const {
            if (isBare()) {
                return 0;
            }
            return serverDecorations_ || maximized_ || fullscreen_ || tiled_ ? 0 : kResizeMargin;
        }

        int WaylandWindow::border() const {
            if (isBare()) {
                return 0;
            }
            return serverDecorations_ || maximized_ || fullscreen_ ? 0 : kBorder;
        }

        int WaylandWindow::titleBar() const {
            return popupRole_ || serverDecorations_ || fullscreen_ ? 0 : kTitleBar;
        }

        int WaylandWindow::px(int logical) const {
            return int((std::int64_t(logical) * scale120_ + 60) / 120);
        }

        Size WaylandWindow::geometrySize() const {
            const int m = margin();
            return Size(float(px(m + width_) - px(m)), float(px(m + height_) - px(m)));
        }

        Size WaylandWindow::clientSize() const {
            const PixelRect client = clientBufferRect();
            return Size(float(client.w), float(client.h));
        }

        Point WaylandWindow::clientToSurface(const Point& client) const {
            const PixelRect area = clientBufferRect();
            const float s = scale();
            return Point((float(area.x) + client.x) / s, (float(area.y) + client.y) / s);
        }

        Point WaylandWindow::clientOrigin() const {
            const PixelRect client = clientBufferRect();
            return Point(float(client.x - px(margin())), float(client.y - px(margin())));
        }

        PixelRect WaylandWindow::clientBufferRect() const {
            const int m = margin(), b = border();
            const int left = px(m + b), top = px(m + b + titleBar());
            const int right = std::max(left, px(m + width_ - b)), bottom = std::max(top, px(m + height_ - b));
            return PixelRect{ left, top, right - left, bottom - top };
        }

        double WaylandWindow::cornerRadius() const {
            const bool floating = !isBare() && !serverDecorations_ && !maximized_ && !fullscreen_ && !tiled_;
            return floating ? double(px(kCornerRadius)) : 0.0;
        }

        BLRoundRect WaylandWindow::innerShape() const {
            const int m = margin(), b = border();
            const int left = px(m + b), top = px(m + b);
            const double inset = double(px(m + b) - px(m));
            return BLRoundRect(left, top, px(m + width_ - b) - left, px(m + height_ - b) - top,
                               std::max(0.0, cornerRadius() - inset));
        }

        // A soft shadow in the resize margin around geometry: rings one pixel wide, from the window's edge out to the
        // margin's, each its own alpha (falling off with the square of the distance). The rings partition the margin
        // (even-odd fill between neighbouring rounded rects), so nothing is blended twice.
        void WaylandWindow::drawShadow(BLContext& ctx, const BLRectI& geometry, double radius) const {
            const int extent = geometry.x;   // the margin, in buffer pixels
            if (extent <= 0) {
                return;
            }
            const double peak = activated_ ? 0.20 : 0.10;
            const auto ring = [&](int d) {
                return BLRoundRect(geometry.x - d, geometry.y - d, geometry.w + 2 * d, geometry.h + 2 * d, radius + d);
            };
            ctx.save();
            ctx.set_fill_rule(BL_FILL_RULE_EVEN_ODD);
            for (int d = 0; d < extent; ++d) {
                const double falloff = 1.0 - (d + 0.5) / extent;
                const double alpha = peak * falloff * falloff;
                BLPath path;
                path.add_round_rect(ring(d + 1));
                path.add_round_rect(ring(d));
                ctx.fill_path(path, BLRgba32(0, 0, 0, std::uint32_t(std::lround(alpha * 255.0))));
            }
            ctx.restore();
        }

        int WaylandWindow::wantedScale120() const {
            WaylandConnection* connection = WaylandConnection::get();
            int wanted = WaylandConnection::forcedScale120();
            if (wanted == 0 && fractionalScale_ != nullptr && preferredScale120_ > 0) {
                wanted = preferredScale120_;
            }
            if (wanted == 0 && preferredBufferScale_ > 0) {
                wanted = preferredBufferScale_ * 120;
            }
            if (wanted == 0 && parent_ != nullptr) {
                wanted = parent_->scale120_;   // a popup, until the compositor says
            }
            if (wanted == 0) {
                // The compositor doesn't say: the largest scale of the outputs the window is on.
                int best = 0;
                for (wl_output* output : outputs_) {
                    best = std::max(best, connection != nullptr ? connection->outputScale(output) : 1);
                }
                wanted = std::max(1, best) * 120;
            }
            if (viewport_ == nullptr) {
                // set_buffer_scale takes whole numbers only (and needs wl_surface v3).
                if (connection == nullptr || connection->compositorVersion < WL_SURFACE_SET_BUFFER_SCALE_SINCE_VERSION) {
                    return 120;
                }
                wanted = std::max(1, (wanted + 60) / 120) * 120;
            }
            return wanted;
        }

        // As WM_DPICHANGED: display metrics first (the view's dpiScale), then the frame and view take the new size in
        // device pixels (the logical size stays), and a buffer of the new size is drawn.
        void WaylandWindow::updateScale() {
            const int wanted = wantedScale120();
            if (wanted == scale120_) {
                return;
            }
            scale120_ = wanted;
            if (!started_) {
                return;   // the frame takes its first size, and its views their metrics, from what is set here
            }
            if (WaylandConnection* connection = WaylandConnection::get()) {
                connection->windowScaleChanged(this);
            }
            decorationsChanged();
            if (view_ != nullptr && view_->owner != nullptr) {
                view_->owner->refreshDisplayMetrics();
            }
            if (frame_ != nullptr) {
                inConfigure_ = true;
                WaylandAccess::sizeChange(*frame_, geometrySize());
                WaylandAccess::updateViewBounds(*frame_);
                inConfigure_ = false;
            }
            scheduleCommit(true);
        }

        void WaylandWindow::surfaceEnter(wl_output* output) {
            if (std::find(outputs_.begin(), outputs_.end(), output) == outputs_.end()) {
                outputs_.push_back(output);
            }
            updateScale();
        }

        void WaylandWindow::surfaceLeave(wl_output* output) {
            outputs_.erase(std::remove(outputs_.begin(), outputs_.end(), output), outputs_.end());
            updateScale();
        }

        void WaylandWindow::themeChanged() {
            for (WaylandWindow* window : allWindows()) {
                window->decorationsChanged();
            }
        }

        void WaylandWindow::outputChanged(wl_output* output, bool gone) {
            for (WaylandWindow* window : allWindows()) {
                if (std::find(window->outputs_.begin(), window->outputs_.end(), output) == window->outputs_.end()) {
                    continue;
                }
                if (gone) {
                    window->surfaceLeave(output);
                } else {
                    window->updateScale();
                }
            }
        }

        void WaylandWindow::attachView(WaylandView* view) {
            view_ = view;
            view->window = this;
        }

        void WaylandWindow::detachView(WaylandView* view) {
            if (view_ != view) {
                return;
            }
            view_->window = nullptr;
            view_ = nullptr;
            image_ = nullptr;
            grab_ = Grab::None;
            if (hover_ == Area::Client) {
                hover_ = Area::None;
            }
        }

        void WaylandWindow::configureToplevel(std::int32_t width, std::int32_t height, wl_array* states) {
            pendingWidth_ = width;
            pendingHeight_ = height;
            pendingMaximized_ = pendingFullscreen_ = pendingActivated_ = pendingTiled_ = pendingResizing_ = false;
            const auto* state = static_cast<const std::uint32_t*>(states->data);
            const std::size_t count = states->size / sizeof(std::uint32_t);
            for (std::size_t i = 0; i < count; ++i) {
                switch (state[i]) {
                    case XDG_TOPLEVEL_STATE_MAXIMIZED: pendingMaximized_ = true; break;
                    case XDG_TOPLEVEL_STATE_FULLSCREEN: pendingFullscreen_ = true; break;
                    case XDG_TOPLEVEL_STATE_RESIZING: pendingResizing_ = true; break;
                    case XDG_TOPLEVEL_STATE_ACTIVATED: pendingActivated_ = true; break;
                    case XDG_TOPLEVEL_STATE_TILED_LEFT:
                    case XDG_TOPLEVEL_STATE_TILED_RIGHT:
                    case XDG_TOPLEVEL_STATE_TILED_TOP:
                    case XDG_TOPLEVEL_STATE_TILED_BOTTOM: pendingTiled_ = true; break;
                    default: break;
                }
            }
        }

        void WaylandWindow::configureSurface(std::uint32_t serial) {
            xdg_surface_ack_configure(xdgSurface_, serial);
            configured_ = true;
            if (started_) {
                applyConfigure();
            }
        }

        // Takes on the configure last acknowledged: states, decorations, size; resizes the frame (and through it the view,
        // which repaints), then commits a buffer of the new size straight away.
        void WaylandWindow::requestSize(const Size& size) {
            if (popupRole_ || size.width < 1.0f || size.height < 1.0f) {
                return;
            }
            const int width = std::max(int(std::lround(size.width / scale())), minWidth());
            const int height = std::max(int(std::lround(size.height / scale())), minHeight());
            if (!configured_) {
                width_ = width;   // the first configure keeps a size the client picked
                height_ = height;
                return;
            }
            if (maximized_ || fullscreen_ || tiled_ || (width == width_ && height == height_)) {
                return;
            }
            width_ = width;
            height_ = height;
            // As a configure with this size would: the geometry, the frame and its views, decorations, a frame.
            inConfigure_ = true;
            decorationsChanged();
            xdg_surface_set_window_geometry(xdgSurface_, margin(), margin(), width_, height_);
            if (frame_ != nullptr) {
                WaylandAccess::sizeChange(*frame_, geometrySize());
                WaylandAccess::updateViewBounds(*frame_);
            }
            inConfigure_ = false;
            scheduleCommit(true);
        }

        void WaylandWindow::applyConfigure() {
            // A window that belongs to another (a ToolFrame) is only closed, as a Windows tool window and a Mac utility
            // panel are: no minimize or maximize buttons, nor a double-click on the title bar. So is a dialog.
            if (owner_ != nullptr || isDialog_) {
                pendingCanMaximize_ = pendingCanMinimize_ = false;
            }
            const bool decorChanged = pendingMaximized_ != maximized_ || pendingFullscreen_ != fullscreen_ ||
                                      pendingActivated_ != activated_ || pendingTiled_ != tiled_ ||
                                      pendingServerDecorations_ != serverDecorations_ ||
                                      pendingCanMaximize_ != canMaximize_ || pendingCanMinimize_ != canMinimize_;
            maximized_ = pendingMaximized_;
            fullscreen_ = pendingFullscreen_;
            activated_ = pendingActivated_;
            tiled_ = pendingTiled_;
            resizing_ = pendingResizing_;
            serverDecorations_ = pendingServerDecorations_;
            canMaximize_ = pendingCanMaximize_;
            canMinimize_ = pendingCanMinimize_;
            canWindowMenu_ = pendingCanWindowMenu_;
            // Zero: the client picks (keep what it has).
            if (pendingWidth_ > 0 && pendingHeight_ > 0) {
                width_ = popupRole_ ? pendingWidth_ : std::max(pendingWidth_, minWidth());
                height_ = popupRole_ ? pendingHeight_ : std::max(pendingHeight_, minHeight());
            }

            inConfigure_ = true;
            if (decorChanged) {
                decorationsChanged();
            }
            xdg_surface_set_window_geometry(xdgSurface_, margin(), margin(), width_, height_);
            if (popupRole_) {
                // Clicks on the shadow are outside the popup: they dismiss it.
                WaylandConnection* connection = WaylandConnection::get();
                wl_region* region = wl_compositor_create_region(connection->compositor);
                wl_region_add(region, margin(), margin(), width_, height_);
                wl_surface_set_input_region(surface_, region);
                wl_region_destroy(region);
                popupX_ = pendingPopupX_;
                popupY_ = pendingPopupY_;
                if (frame_ != nullptr) {
                    frame_->setBounds(Rect(screenOrigin(), geometrySize()));
                }
            } else {
                WaylandAccess::sizeChange(*frame_, geometrySize());
            }
            // Always: the client area changes with the decorations even when the window size doesn't.
            if (frame_ != nullptr) {
                WaylandAccess::updateViewBounds(*frame_);
            }
            inConfigure_ = false;

            scheduleCommit(true);
        }

        void WaylandWindow::present(const BLImage& image, const Rect& dirty) {
            image_ = &image;
            const PixelRect client = clientBufferRect();
            const int left = int(std::floor(dirty.left())), top = int(std::floor(dirty.top()));
            const int right = int(std::ceil(dirty.left() + dirty.width()));
            const int bottom = int(std::ceil(dirty.top() + dirty.height()));
            const PixelRect changed = PixelRect{ client.x + left, client.y + top, right - left, bottom - top }.intersected(client);
            if (!changed.empty()) {
                for (auto& buffer : buffers_) {
                    buffer->staleClient = buffer->staleClient.united(changed);
                }
                pendingDamage_ = pendingDamage_.united(changed);
            }
            scheduleCommit();
        }

        void WaylandWindow::decorationsChanged() {
            ++decorVersion_;
            scheduleCommit();
        }

        void WaylandWindow::scheduleCommit(bool now) {
            if (!started_ || inConfigure_ || (frameCallback_ != nullptr && !now)) {
                needsCommit_ = true;
                return;
            }
            commit();
        }

        WaylandWindow::Buffer* WaylandWindow::freeBuffer(int width, int height) {
            // Free buffers of another size are no use any more; busy ones go when they are released.
            buffers_.erase(std::remove_if(buffers_.begin(), buffers_.end(), [&](const std::unique_ptr<Buffer>& b) {
                if (b->busy || (b->width == width && b->height == height)) {
                    return false;
                }
                wl_buffer_destroy(b->buffer);
                munmap(b->data, b->bytes);
                return true;
            }), buffers_.end());
            for (auto& buffer : buffers_) {
                if (!buffer->busy && buffer->width == width && buffer->height == height) {
                    return buffer.get();
                }
            }
            if (buffers_.size() >= kMaxBuffers) {
                return nullptr;
            }

            WaylandConnection* connection = WaylandConnection::get();
            const int stride = width * 4;
            const std::size_t bytes = std::size_t(stride) * std::size_t(height);
            const int fd = memfd_create("newui-buffer", MFD_CLOEXEC);
            if (fd < 0) {
                return nullptr;
            }
            if (ftruncate(fd, off_t(bytes)) < 0) {
                close(fd);
                return nullptr;
            }
            void* data = mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
            if (data == MAP_FAILED) {
                close(fd);
                return nullptr;
            }
            wl_shm_pool* pool = wl_shm_create_pool(connection->shm, fd, std::int32_t(bytes));
            // ARGB8888 is premultiplied BGRA in memory: Blend2D's PRGB32. The margin is transparent.
            wl_buffer* wlBuffer = wl_shm_pool_create_buffer(pool, 0, width, height, stride, WL_SHM_FORMAT_ARGB8888);
            wl_shm_pool_destroy(pool);
            close(fd);

            auto buffer = std::make_unique<Buffer>();
            buffer->buffer = wlBuffer;
            buffer->data = data;
            buffer->bytes = bytes;
            buffer->width = width;
            buffer->height = height;
            buffer->image.create_from_data(width, height, BL_FORMAT_PRGB32, data, stride, BL_DATA_ACCESS_RW, nullptr, nullptr);
            wl_buffer_add_listener(wlBuffer, Events::buffer(), this);
            buffers_.push_back(std::move(buffer));
            return buffers_.back().get();
        }

        void WaylandWindow::commit() {
            needsCommit_ = false;
            if (surface_ == nullptr) {
                return;
            }
            const int surfaceWidth = width_ + 2 * margin(), surfaceHeight = height_ + 2 * margin();   // logical
            const int bufferWidth = px(surfaceWidth), bufferHeight = px(surfaceHeight);
            Buffer* buffer = freeBuffer(bufferWidth, bufferHeight);
            if (buffer == nullptr) {
                needsCommit_ = true;   // every buffer is with the compositor: the next release commits
                return;
            }
            if (buffer->decorVersion != decorVersion_) {
                drawDecorations(*buffer);
            }
            if (!buffer->staleClient.empty()) {
                copyClient(*buffer, buffer->staleClient);
                buffer->staleClient = PixelRect{};
            }

            WaylandConnection* connection = WaylandConnection::get();
            wl_surface_attach(surface_, buffer->buffer, 0, 0);
            if (viewport_ != nullptr) {
                wp_viewport_set_destination(viewport_, surfaceWidth, surfaceHeight);
            } else if (bufferScale_ != scale120_ / 120) {
                bufferScale_ = scale120_ / 120;
                wl_surface_set_buffer_scale(surface_, bufferScale_);
            }
            if (!pendingDamage_.empty()) {
                if (connection->compositorVersion >= WL_SURFACE_DAMAGE_BUFFER_SINCE_VERSION) {
                    wl_surface_damage_buffer(surface_, pendingDamage_.x, pendingDamage_.y, pendingDamage_.w, pendingDamage_.h);
                } else {
                    wl_surface_damage(surface_, 0, 0, surfaceWidth, surfaceHeight);
                }
            }
            pendingDamage_ = PixelRect{};
            if (frameCallback_ == nullptr) {
                frameCallback_ = wl_surface_frame(surface_);
                wl_callback_add_listener(frameCallback_, Events::frame(), this);
            }
            buffer->busy = true;
            surfaceViewsBeforeCommit(*this);
            wl_surface_commit(surface_);
            surfaceViewsAfterCommit(*this);
        }

        void WaylandWindow::frameDone() {
            wl_callback_destroy(frameCallback_);
            frameCallback_ = nullptr;
            if (needsCommit_) {
                commit();
            }
        }

        void WaylandWindow::bufferReleased(wl_buffer* released) {
            for (auto it = buffers_.begin(); it != buffers_.end(); ++it) {
                if ((*it)->buffer == released) {
                    (*it)->busy = false;
                    break;
                }
            }
            if (needsCommit_ && frameCallback_ == nullptr) {
                commit();
            }
        }

        void WaylandWindow::copyClient(Buffer& buffer, const PixelRect& region) {
            const PixelRect client = clientBufferRect();
            const PixelRect area = region.intersected(client);
            if (area.empty()) {
                return;
            }
            BLContext ctx(buffer.image);
            ctx.clip_to_rect(BLRectI(area.x, area.y, area.w, area.h));
            ctx.set_comp_op(BL_COMP_OP_SRC_COPY);
            if (isBare()) {
                // The image as it is, transparency and all (a PopupTool draws its own shape and shadow).
                ctx.fill_rect(BLRectI(area.x, area.y, area.w, area.h), BLRgba32(0));
                if (image_ != nullptr && !image_->is_empty()) {
                    ctx.blit_image(BLPointI(client.x, client.y), *image_);
                }
                ctx.end();
                return;
            }
            const BLRgba32 background = rgba(UIColorManager::colorFor(UIColorRole::WindowBackground));
            if (cornerRadius() > 0) {
                // Through the rounded shape: the client area's bottom corners keep the border and shadow drawn there.
                // (Clips are rectangles only; the shape does the rounding.)
                const BLRoundRect shape = innerShape();
                // Behind the view's pixels (a transparent view, or one still the old size while the window resizes).
                ctx.fill_round_rect(shape, background);
                if (image_ != nullptr && !image_->is_empty()) {
                    ctx.set_comp_op(BL_COMP_OP_SRC_OVER);
                    const BLPattern pattern(*image_, BL_EXTEND_MODE_PAD, BLMatrix2D::make_translation(client.x, client.y));
                    ctx.fill_round_rect(shape, pattern);
                }
            } else {
                // Behind the view's pixels (a transparent view, or one still the old size while the window resizes).
                ctx.fill_rect(BLRectI(area.x, area.y, area.w, area.h), background);
                if (image_ != nullptr && !image_->is_empty()) {
                    ctx.set_comp_op(BL_COMP_OP_SRC_OVER);
                    ctx.blit_image(BLPointI(client.x, client.y), *image_);
                }
            }
            ctx.end();
        }

        void WaylandWindow::drawDecorations(Buffer& buffer) {
            BLContext ctx(buffer.image);
            ctx.clear_all();   // the margin stays transparent

            // Edges in buffer pixels, each through px(), so they land on whole pixels at any scale.
            const double s = double(scale());
            const int m = margin(), b = border(), t = titleBar();
            const int left = px(m), top = px(m), right = px(m + width_), bottom = px(m + height_);
            const bool dark = UIColorManager::isDarkMode();

            const double radius = cornerRadius();
            const BLRoundRect inner = innerShape();
            // Fills rect, rounded where it meets the window's rounded corners (title bar, caption buttons).
            const auto fillInside = [&](const BLRectI& rect, BLRgba32 color) {
                if (radius > 0) {
                    ctx.save();
                    ctx.clip_to_rect(rect);
                    ctx.fill_round_rect(inner, color);
                    ctx.restore();
                } else {
                    ctx.fill_rect(rect, color);
                }
            };
            if (radius > 0 && top > 0) {
                drawShadow(ctx, BLRectI(left, top, right - left, bottom - top), radius);
            }
            if (b > 0) {
                const BLRgba32 edge = dark ? BLRgba32(0xFF404040) : (activated_ ? BLRgba32(0xFFA0A0A0) : BLRgba32(0xFFC8C8C8));
                if (radius > 0) {
                    ctx.fill_round_rect(BLRoundRect(left, top, right - left, bottom - top, radius), edge);
                } else {
                    ctx.fill_rect(BLRectI(left, top, right - left, bottom - top), edge);
                }
            }
            if (t > 0) {
                const int barLeft = px(m + b), barTop = px(m + b), barRight = px(m + width_ - b), barBottom = px(m + b + t);
                const BLRectI bar(barLeft, barTop, barRight - barLeft, barBottom - barTop);
                const BLRgba32 barColor = dark ? (activated_ ? BLRgba32(0xFF202020) : BLRgba32(0xFF2B2B2B))
                                               : (activated_ ? BLRgba32(0xFFF3F3F3) : BLRgba32(0xFFFAFAFA));
                fillInside(bar, barColor);

                // Caption buttons, right to left: close, maximize/restore, minimize. Cells are measured from the bar's
                // right edge (logical), as hitTest() does.
                const auto cellEdge = [&](int i) { return barRight - int(std::lround(kCaptionButton * i * s)); };
                const BLRgba32 glyph = dark ? (activated_ ? BLRgba32(0xFFFFFFFF) : BLRgba32(0xFF8A8A8A))
                                            : (activated_ ? BLRgba32(0xFF1A1A1A) : BLRgba32(0xFF8A8A8A));
                // Glyph lines: whole pixels wide, centred on pixels (odd widths) or between them (even).
                const double sw = std::max(1.0, std::round(s));
                const double g = std::round(10 * s);   // 10 × 10 logical glyphs
                Area buttons[3];
                const int buttonCount = captionButtons(buttons);
                for (int i = 0; i < buttonCount; ++i) {
                    const Area area = buttons[i];
                    const int cellLeft = cellEdge(i + 1), cellRight = cellEdge(i);
                    const BLRectI cell(cellLeft, bar.y, cellRight - cellLeft, bar.h);
                    const bool hot = hover_ == area && (pressed_ == Area::None || pressed_ == area);
                    const bool down = pressed_ == area && hover_ == area;
                    BLRgba32 ink = glyph;
                    if (hot || down) {
                        if (area == Area::Close) {
                            fillInside(cell, down ? BLRgba32(0xFFC83C30) : BLRgba32(0xFFC42B1C));
                            ink = BLRgba32(0xFFFFFFFF);
                        } else {
                            const std::uint32_t alpha = down ? 0x0A : 0x0F;
                            fillInside(cell, dark ? BLRgba32((alpha << 24) | 0xFFFFFF) : BLRgba32(alpha << 24));
                        }
                    }
                    const double x0 = std::round(cell.x + (cell.w - g) / 2) + sw / 2;
                    const double y0 = std::round(cell.y + (cell.h - g) / 2) + sw / 2;
                    const double x1 = x0 + g - sw, y1 = y0 + g - sw;
                    ctx.set_stroke_width(sw);
                    ctx.set_stroke_style(ink);
                    if (area == Area::Close) {
                        ctx.stroke_line(x0, y0, x1, y1);
                        ctx.stroke_line(x1, y0, x0, y1);
                    } else if (area == Area::Maximize) {
                        if (maximized_) {
                            const double d = std::round(2 * s);
                            ctx.stroke_rect(BLRect(x0, y0 + d, x1 - d - x0, y1 - y0 - d));
                            ctx.stroke_line(x0 + d, y0 + d, x0 + d, y0);
                            ctx.stroke_line(x0 + d, y0, x1, y0);
                            ctx.stroke_line(x1, y0, x1, y1 - d);
                            ctx.stroke_line(x1, y1 - d, x1 - d, y1 - d);
                        } else {
                            ctx.stroke_rect(BLRect(x0, y0, x1 - x0, y1 - y0));
                        }
                    } else {
                        const double y = std::round(cell.y + cell.h / 2.0) + sw / 2;
                        ctx.stroke_line(x0, y, x1, y);
                    }
                }

                // The title, left-aligned as on Windows 11, cut off before the buttons.
                if (!title_.empty()) {
                    const BLFont* base = FontManager::uiFont().blFont();
                    if (base != nullptr) {
                        BLFont font;
                        font.create_from_face(base->face(), float(12.0 * s));
                        const BLFontMetrics& metrics = font.metrics();
                        const double baseline = std::round(bar.y + (bar.h + metrics.ascent - metrics.descent) / 2);
                        ctx.save();
                        ctx.clip_to_rect(BLRect(bar.x, bar.y, std::max(0.0, cellEdge(buttonCount) - bar.x - 8 * s), bar.h));
                        ctx.fill_utf8_text(BLPoint(bar.x + std::round(12 * s), baseline), font, title_.c_str(), title_.size(),
                                           dark ? (activated_ ? BLRgba32(0xFFFFFFFF) : BLRgba32(0xFF8A8A8A))
                                                : (activated_ ? BLRgba32(0xFF1A1A1A) : BLRgba32(0xFF8A8A8A)));
                        ctx.restore();
                    }
                }
            }
            ctx.end();

            buffer.decorVersion = decorVersion_;
            buffer.staleClient = clientBufferRect();
            pendingDamage_ = PixelRect{ 0, 0, buffer.width, buffer.height };
        }

        // Surface-local logical coordinates → what is there.
        WaylandWindow::Area WaylandWindow::hitTest(double x, double y, std::uint32_t& edges) const {
            edges = 0;
            const double gx = x - margin(), gy = y - margin();
            if (popupRole_) {
                return gx >= 0 && gy >= 0 && gx < width_ && gy < height_ ? Area::Client : Area::None;
            }
            if (!serverDecorations_ && !maximized_ && !fullscreen_ && !tiled_) {
                bool left = gx < kBorder, right = gx >= width_ - kBorder;
                bool top = gy < kBorder, bottom = gy >= height_ - kBorder;
                if (left || right) {
                    top = top || gy < kResizeCorner;
                    bottom = bottom || gy >= height_ - kResizeCorner;
                }
                if (top || bottom) {
                    left = left || gx < kResizeCorner;
                    right = right || gx >= width_ - kResizeCorner;
                }
                if (left || right || top || bottom) {
                    if (isDialog_) {
                        return Area::None;   // a dialog's size is its own (setDialog())
                    }
                    if (top) edges |= XDG_TOPLEVEL_RESIZE_EDGE_TOP;
                    if (bottom) edges |= XDG_TOPLEVEL_RESIZE_EDGE_BOTTOM;
                    if (left) edges |= XDG_TOPLEVEL_RESIZE_EDGE_LEFT;
                    if (right) edges |= XDG_TOPLEVEL_RESIZE_EDGE_RIGHT;
                    return Area::Resize;
                }
            }
            if (gx < 0 || gy < 0 || gx >= width_ || gy >= height_) {
                return Area::None;
            }
            if (gy < border() + titleBar()) {
                const double fromRight = (width_ - border()) - gx;
                Area buttons[3];
                const int count = captionButtons(buttons);
                const int cell = fromRight >= 0 ? int(fromRight / kCaptionButton) : count;
                return cell < count ? buttons[cell] : Area::Caption;
            }
            return Area::Client;
        }

        Point WaylandWindow::clientPoint(double x, double y) const {
            const PixelRect client = clientBufferRect();
            return Point(float(x * scale() - client.x), float(y * scale() - client.y));
        }

        void WaylandWindow::setHover(Area area, double x, double y) {
            RootView* root = view_ != nullptr ? view_->owner : nullptr;
            if (area != hover_) {
                const Area was = hover_;
                hover_ = area;
                if (was == Area::Client && root != nullptr) {
                    WaylandAccess::mouseLeft(*root, clientPoint(x, y), buttonsDown_, keys());
                }
                const auto isButton = [](Area a) { return a == Area::Minimize || a == Area::Maximize || a == Area::Close; };
                if (isButton(was) || isButton(area)) {
                    decorationsChanged();
                }
                if (area == Area::Client && root != nullptr) {
                    WaylandAccess::mouseEntered(*root, clientPoint(x, y));
                }
            }
            WaylandConnection* connection = WaylandConnection::get();
            std::uint32_t edges = 0;
            if (area == Area::Resize && hitTest(x, y, edges) == Area::Resize) {
                connection->setNamedCursor(resizeCursor(edges));
            } else if (area == Area::Client && root != nullptr) {
                connection->setPointerCursor(WaylandAccess::cursorTargetAt(*root, clientPoint(x, y))->cursor());
            } else {
                connection->setNamedCursor(arrowCursor());
            }
        }

        void WaylandWindow::pointerEnter(double x, double y) {
            pointerX_ = x;
            pointerY_ = y;
            // Whatever was held when the pointer left (a move or resize the compositor took over) is over.
            buttonsDown_ = 0;
            grab_ = Grab::None;
            pressed_ = Area::None;
            hover_ = Area::None;
            std::uint32_t edges = 0;
            setHover(hitTest(x, y, edges), x, y);
        }

        void WaylandWindow::pointerLeave() {
            if (hover_ == Area::Client && view_ != nullptr && view_->owner != nullptr) {
                WaylandAccess::mouseLeft(*view_->owner, clientPoint(pointerX_, pointerY_), buttonsDown_, keys());
            }
            const bool buttonHover = hover_ == Area::Minimize || hover_ == Area::Maximize || hover_ == Area::Close;
            hover_ = Area::None;
            pressed_ = Area::None;
            grab_ = Grab::None;
            buttonsDown_ = 0;
            if (buttonHover) {
                decorationsChanged();
            }
        }

        void WaylandWindow::pointerMotion(double x, double y, std::uint32_t) {
            pointerX_ = x;
            pointerY_ = y;
            if (!toplevel()->isEnabled()) {
                // A modal dialog is up: nothing here reacts to the pointer (the resize band still shows its cursor).
                std::uint32_t edges = 0;
                if (hitTest(x, y, edges) != Area::Resize) {
                    WaylandConnection::get()->setNamedCursor(arrowCursor());
                }
                return;
            }
            RootView* root = view_ != nullptr ? view_->owner : nullptr;
            if (grab_ == Grab::Client) {
                // Implicit grab: the view keeps getting the moves, wherever the pointer is.
                if (root != nullptr) {
                    WaylandAccess::mouseMove(*root, clientPoint(x, y), buttonsDown_, keys());
                }
                return;
            }
            std::uint32_t edges = 0;
            const Area area = hitTest(x, y, edges);
            setHover(area, x, y);
            if (area == Area::Client && root != nullptr && grab_ == Grab::None) {
                WaylandAccess::mouseMove(*root, clientPoint(x, y), buttonsDown_, keys());
            }
        }

        void WaylandWindow::pointerButton(std::uint32_t button, bool pressed, std::uint32_t serial, std::uint32_t time) {
            WaylandConnection* connection = WaylandConnection::get();
            RootView* root = view_ != nullptr ? view_->owner : nullptr;
            // A mouse's back and forward side buttons: View::onNavigateButton on the press, over the client area, never a
            // mouse down; nothing on the release.
            if (button == BTN_SIDE || button == BTN_BACK || button == BTN_EXTRA || button == BTN_FORWARD) {
                if (pressed && root != nullptr && toplevel()->isEnabled() && hover_ == Area::Client) {
                    WaylandAccess::navigateButton(*root, clientPoint(pointerX_, pointerY_),
                                                  button == BTN_SIDE || button == BTN_BACK ? mbmBackButton : mbmForwardButton,
                                                  keys());
                }
                return;
            }
            const std::uint32_t mask = buttonMask(button);
            if (mask == mbmUndefined) {
                return;
            }

            if (pressed && !toplevel()->isEnabled()) {
                return;   // a modal dialog is up (Windows beeps)
            }
            if (pressed) {
                if (connection != nullptr && connection->textInput != nullptr) {
                    connection->textInput->finishComposition();   // a click ends a composition where it stands
                }
                const bool first = buttonsDown_ == 0;
                buttonsDown_ |= mask;
                if (!first) {
                    if (grab_ == Grab::Client && root != nullptr) {
                        WaylandAccess::mouseDown(*root, clientPoint(pointerX_, pointerY_), mask, keys());
                    }
                    return;
                }
                std::uint32_t edges = 0;
                const Area area = hitTest(pointerX_, pointerY_, edges);
                switch (area) {
                    case Area::Resize:
                        if (mask == mbmLeftButton) {
                            buttonsDown_ = 0;
                            xdg_toplevel_resize(toplevel_, connection->seat, serial, edges);
                        }
                        return;
                    case Area::Caption:
                        if (mask == mbmLeftButton) {
                            if (canMaximize_ && lastCaptionClick_ != 0 && time - lastCaptionClick_ <= doubleClickMilliseconds()) {
                                lastCaptionClick_ = 0;
                                toggleMaximized();
                            } else {
                                lastCaptionClick_ = time != 0 ? time : 1;
                                buttonsDown_ = 0;
                                xdg_toplevel_move(toplevel_, connection->seat, serial);
                            }
                        } else if (mask == mbmRightButton && canWindowMenu_) {
                            xdg_toplevel_show_window_menu(toplevel_, connection->seat, serial, std::int32_t(pointerX_ - margin()),
                                                          std::int32_t(pointerY_ - margin()));
                        }
                        return;
                    case Area::Minimize:
                    case Area::Maximize:
                    case Area::Close:
                        if (mask == mbmLeftButton) {
                            grab_ = Grab::Button;
                            pressed_ = area;
                            decorationsChanged();
                        } else {
                            grab_ = Grab::Other;
                        }
                        return;
                    case Area::Client: {
                        grab_ = Grab::Client;
                        if (root == nullptr) {
                            return;
                        }
                        const Point pt = clientPoint(pointerX_, pointerY_);
                        // Down, up, double-click, up: the order Windows reports a double-click in, which the shared
                        // code expects.
                        const float slop = 4.0f * scale();
                        const bool isDouble = !lastWasDouble_ && lastClickWindow == this && mask == lastClickButton_ &&
                            time - lastClickTime_ <= doubleClickMilliseconds() &&
                            std::abs(pt.x - lastClickPos_.x) <= slop && std::abs(pt.y - lastClickPos_.y) <= slop;
                        lastClickWindow = this;
                        lastClickTime_ = time;
                        lastClickButton_ = mask;
                        lastClickPos_ = pt;
                        lastWasDouble_ = isDouble;
                        if (isDouble) {
                            WaylandAccess::mouseDblClick(*root, pt, mask, keys());
                        } else {
                            WaylandAccess::mouseDown(*root, pt, mask, keys());
                        }
                        return;
                    }
                    default:
                        grab_ = Grab::Other;
                        return;
                }
            }

            buttonsDown_ &= ~mask;
            switch (grab_) {
                case Grab::Client:
                    if (root != nullptr) {
                        WaylandAccess::mouseUp(*root, clientPoint(pointerX_, pointerY_), mask, keys());
                    }
                    break;
                case Grab::Button:
                    if (mask == mbmLeftButton) {
                        std::uint32_t edges = 0;
                        const Area area = hitTest(pointerX_, pointerY_, edges);
                        const Area clicked = pressed_;
                        pressed_ = Area::None;
                        grab_ = Grab::None;
                        decorationsChanged();
                        if (area == clicked) {
                            if (clicked == Area::Close) {
                                requestClose();
                            } else if (clicked == Area::Maximize) {
                                toggleMaximized();
                            } else if (clicked == Area::Minimize) {
                                xdg_toplevel_set_minimized(toplevel_);
                            }
                        }
                    }
                    break;
                default:
                    break;
            }
            if (buttonsDown_ == 0 && grab_ != Grab::None) {
                grab_ = Grab::None;
                std::uint32_t edges = 0;
                setHover(hitTest(pointerX_, pointerY_, edges), pointerX_, pointerY_);
            }
        }

        void WaylandWindow::pointerScroll(const Point& amount, bool precise) {
            if (!toplevel()->isEnabled() || (hover_ != Area::Client && grab_ != Grab::Client)) {
                return;
            }
            if (view_ == nullptr || view_->owner == nullptr) {
                return;
            }
            // Precise amounts come in logical units; newui's are device pixels. 40 logical units make a notch for
            // listeners that only understand notches, as on the Mac.
            const float s = scale();
            const Point scaled = precise ? Point(amount.x * s, amount.y * s) : amount;
            WaylandAccess::mouseScroll(*view_->owner, clientPoint(pointerX_, pointerY_), scaled, precise, 40.0f * s);
        }

        std::uint32_t WaylandWindow::keys() const {
            WaylandConnection* connection = WaylandConnection::get();
            return connection != nullptr ? connection->keyMask() : 0;
        }

        void WaylandWindow::keyboardEnter() {
            if (view_ != nullptr && view_->owner != nullptr) {
                WaylandAccess::gotFocus(*view_->owner);
            }
        }

        void WaylandWindow::keyboardLeave() {
            if (view_ != nullptr && view_->owner != nullptr) {
                WaylandAccess::lostFocus(*view_->owner);
            }
        }

        void WaylandWindow::keyDown(std::uint32_t vk, std::uint32_t keys, const std::string& text, bool) {
            if (view_ == nullptr || view_->owner == nullptr || !toplevel()->isEnabled()) {
                return;
            }
            WaylandView* view = view_;
            // A key the input method left to us, other than a modifier, ends what was being composed where it stands.
            if (WaylandConnection* connection = WaylandConnection::existing(); connection != nullptr && connection->textInput != nullptr
                    && vk != vkShift && vk != vkCtrl && vk != vkAlt && (vk != vkUndefined || !text.empty())) {
                connection->textInput->finishComposition();
            }
            // Escape asks a modal dialog to close, as runModal() makes it on Windows, unless one of its views uses the
            // key (a focused control, or a Cancel button).
            if (vk == vkEscape && modal_ && !popupRole_) {
                if (!UIInputManager::instance().routeDialogKeyDown(*view->owner, keys, 0, 1, vkEscape)) {
                    requestClose();
                }
                return;
            }
            // A registered Action's hotkey is taken before the view, its controls or the menu bar see the key, as on
            // Windows and the Mac; not in a menu (its own loop on Windows takes the keys), nor while a modal dialog is
            // up (Windows' modal loop doesn't look for them).
            WaylandConnection* connection = WaylandConnection::existing();
            const bool modalUp = connection != nullptr && connection->inModal();
            if (!(popupRole_ && !isBare()) && !modalUp && RunLoop::current().dispatchHotkey(view->owner, vk, keys)) {
                return;
            }
            const std::u16string typed = utf16(text);
            const int first = typed.empty() ? 0 : typed[0];
            WaylandAccess::keyEvent(*view->owner, keKeyDown, keys, first < 0x80 ? first : 0, 1, vk);

            // Shortcuts don't type.
            if ((keys & (kmCtrl | kmAlt)) != 0) {
                return;
            }
            for (char16_t unit : typed) {
                // The handlers may have taken the view away.
                if (view_ != view || view->owner == nullptr) {
                    return;
                }
                if (unit == 0x7F) {
                    continue;   // Delete: a key, not a character (Windows sends no WM_CHAR for it)
                }
                WaylandAccess::keyEvent(*view->owner, keKeyPress, keys, int(unit), 1,
                                        unit < 0x80 ? characterVirtualKey(unit) : std::uint32_t(vkUndefined));
            }
        }

        void WaylandWindow::keyUp(std::uint32_t vk, std::uint32_t keys) {
            if (view_ != nullptr && view_->owner != nullptr && toplevel()->isEnabled()) {
                WaylandAccess::keyEvent(*view_->owner, keKeyUp, keys, 0, 1, vk);
            }
        }

        int WaylandWindow::captionButtons(Area (&buttons)[3]) const {
            int count = 0;
            buttons[count++] = Area::Close;
            if (canMaximize_) {
                buttons[count++] = Area::Maximize;
            }
            if (canMinimize_) {
                buttons[count++] = Area::Minimize;
            }
            return count;
        }

        void WaylandWindow::maximize() {
            if (toplevel_ != nullptr) {
                xdg_toplevel_set_maximized(toplevel_);
            }
        }

        void WaylandWindow::toggleMaximized() {
            if (maximized_) {
                xdg_toplevel_unset_maximized(toplevel_);
            } else {
                xdg_toplevel_set_maximized(toplevel_);
            }
        }

        void WaylandWindow::requestClose() {
            if (closing_) {
                return;
            }
            closing_ = true;
            // Not from inside the event that asked: closing can free this window and its frame.
            RunLoop::current().post(this, [this]() {
                closing_ = false;
                if (onCloseRequested) {
                    onCloseRequested();
                    return;
                }
                Frame& frame = *frame_;
                bool canClose = true;
                // A modal dialog's close (its button, Escape, Dialog::close()) can be vetoed by the loop's
                // onModalEnding first, as runModal() does with WM_CLOSE on Windows.
                if (modal_) {
                    RunLoop& loop = RunLoop::current();
                    loop.onModalEnding(loop, canClose);
                    if (!canClose) {
                        return;
                    }
                }
                {
                    FrameDispatchScope dispatching(&frame);
                    frame.onClosing(frame, canClose);
                    if (!canClose) {
                        return;
                    }
                    frame.onClosed(frame);
                }
                if (frame.frameHandle() == this) {
                    destroy();
                }
            });
        }

        // As Win32's WM_DESTROY: the frame's views go, the application ends if this was its window, an owned frame
        // frees itself on the next turn; then the native window.
        void WaylandWindow::destroy() {
            // Popups go first, as Windows destroys owned windows before their owner (a popup's frame stays, without a
            // window, for its owner to free; a PopupTool is dismissed).
            destroyPopups();
            if (frame_ == nullptr) {
                delete this;
                return;
            }
            Frame& frame = *frame_;
            if (isDialog_) {
                // Only the window: the views stay, readable, until the Dialog is freed (as Windows' Dialog keeps them
                // on WM_DESTROY), and closing a dialog never ends the application.
                frame.onDestroyed(frame);
                if (RootView* root = WaylandAccess::rootView(frame)) {
                    root->releaseWindow();
                }
                WaylandAccess::setFrameHandle(frame, nullptr);
                delete this;
                return;
            }
            WaylandAccess::setWindowGoing(frame);
            {
                FrameDispatchScope dispatching(&frame);
                WaylandAccess::destroy(frame);
            }
            if (popupRole_) {
                WaylandAccess::setFrameHandle(frame, nullptr);
                delete this;
                return;
            }
            const bool quit = WaylandAccess::quitsWith(frame);
            if (frame.owner() != nullptr && !WaylandAccess::isBeingFreed(frame) && WaylandAccess::freesWithWindow(frame)) {
                WaylandAccess::freeAfterWindowGone(frame);
            }
            WaylandAccess::setFrameHandle(frame, nullptr);
            delete this;
            if (quit) {
                RunLoop::current().quit();
            }
        }

    }

}
