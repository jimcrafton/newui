// The XDG desktop portals over D-Bus (portal_linux.h). One connection to the session bus, opened the first time a portal
// is used and kept: it joins the run loop of the thread that opened it as a PollWatch (displaysource.h), so replies and
// signals are handled while the loop waits, a modal loop included.
//
// A portal request goes: subscribe to the Response signal on the request's path (predictable from our unique name and
// a token we choose, so nothing is missed), call the method (its reply names the request object, which may differ on
// old portals: then we subscribe there instead), wait for Response(u response, a{sv} results). response: 0 chosen,
// 1 cancelled, 2 ended some other way.
//
// The settings portal (the desktop's light/dark choice and accent colour, GNOME's double-click time, caret blink and
// text scaling) is plain calls and signals: ReadAll, and SettingChanged for each change.
#include "portal_linux.h"
#include "displaysource.h"

#include "newui/runloop.h"

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <cstring>

#if NEWUI_HAS_SDBUS
#include <poll.h>
#include <systemd/sd-bus.h>
#include <time.h>
#endif

namespace newui {

    namespace detail {

        std::string pathFromFileUri(const std::string& uri) {
            static const char kScheme[] = "file://";
            if (uri.compare(0, sizeof(kScheme) - 1, kScheme) != 0) {
                return std::string();
            }
            // file:///path or file://localhost/path; another host is not a local file.
            std::size_t start = sizeof(kScheme) - 1;
            if (uri.compare(start, 9, "localhost") == 0) {
                start += 9;
            }
            if (start >= uri.size() || uri[start] != '/') {
                return std::string();
            }
            const auto hex = [](char c) -> int {
                if (c >= '0' && c <= '9') return c - '0';
                if (c >= 'a' && c <= 'f') return c - 'a' + 10;
                if (c >= 'A' && c <= 'F') return c - 'A' + 10;
                return -1;
            };
            std::string path;
            for (std::size_t i = start; i < uri.size(); ++i) {
                if (uri[i] == '%' && i + 2 < uri.size() && hex(uri[i + 1]) >= 0 && hex(uri[i + 2]) >= 0) {
                    path += char(hex(uri[i + 1]) * 16 + hex(uri[i + 2]));
                    i += 2;
                } else {
                    path += uri[i];
                }
            }
            return path;
        }

        std::vector<std::pair<std::string, std::vector<std::string>>> portalFilters(const std::vector<FileDialogFilter>& filters) {
            std::vector<std::pair<std::string, std::vector<std::string>>> result;
            for (const FileDialogFilter& filter : filters) {
                std::vector<std::string> globs;
                std::size_t start = 0;
                while (start <= filter.pattern.size()) {
                    const std::size_t end = filter.pattern.find(';', start);
                    std::string glob = filter.pattern.substr(start, end == std::string::npos ? std::string::npos : end - start);
                    const std::size_t first = glob.find_first_not_of(' ');
                    const std::size_t last = glob.find_last_not_of(' ');
                    glob = first == std::string::npos ? std::string() : glob.substr(first, last - first + 1);
                    if (!glob.empty()) {
                        globs.push_back(glob);
                    }
                    if (end == std::string::npos) {
                        break;
                    }
                    start = end + 1;
                }
                if (!globs.empty()) {
                    result.emplace_back(filter.name.empty() ? filter.pattern : filter.name, globs);
                }
            }
            return result;
        }

        std::string withDefaultExtension(const std::string& path, const std::string& extension) {
            if (extension.empty() || path.empty()) {
                return path;
            }
            const std::size_t slash = path.rfind('/');
            const std::string name = path.substr(slash == std::string::npos ? 0 : slash + 1);
            // ".bashrc" counts as a name with no extension, as on Windows.
            const std::size_t dot = name.rfind('.');
            if (dot != std::string::npos && dot != 0) {
                return path;
            }
            return path + "." + extension;
        }

        std::string portalRequestPath(const std::string& uniqueName, const std::string& token) {
            std::string sender = uniqueName.size() > 0 && uniqueName[0] == ':' ? uniqueName.substr(1) : uniqueName;
            for (char& c : sender) {
                if (c == '.') {
                    c = '_';
                }
            }
            return "/org/freedesktop/portal/desktop/request/" + sender + "/" + token;
        }

#if NEWUI_HAS_SDBUS

        namespace {

            constexpr const char* kPortalService = "org.freedesktop.portal.Desktop";
            constexpr const char* kPortalPath = "/org/freedesktop/portal/desktop";

            // The session bus connection, in the run loop of the thread that opened it.
            class PortalBus : public PollWatch {
            public:
                // Null if there is no session bus.
                static PortalBus* get() {
                    static PortalBus* instance = nullptr;
                    if (instance == nullptr) {
                        sd_bus* bus = nullptr;
                        if (sd_bus_open_user(&bus) >= 0) {
                            instance = new PortalBus(bus);
                        }
                    }
                    return instance;
                }

                sd_bus* bus() const { return bus_; }

                std::string uniqueName() const {
                    const char* name = nullptr;
                    return sd_bus_get_unique_name(bus_, &name) >= 0 && name != nullptr ? name : "";
                }

                int prepare(short& events, int& timeoutMs) override {
                    const int fd = sd_bus_get_fd(bus_);
                    const int wanted = sd_bus_get_events(bus_);
                    if (fd < 0 || wanted < 0) {
                        return -1;
                    }
                    events = short(wanted);
                    std::uint64_t until = 0;
                    if (sd_bus_get_timeout(bus_, &until) >= 0 && until != UINT64_MAX) {
                        timespec now{};
                        clock_gettime(CLOCK_MONOTONIC, &now);
                        const std::uint64_t nowUs = std::uint64_t(now.tv_sec) * 1000000u + std::uint64_t(now.tv_nsec) / 1000u;
                        timeoutMs = until <= nowUs ? 0 : int(std::min<std::uint64_t>((until - nowUs + 999) / 1000, 60000));
                    }
                    return fd;
                }

                void ready(short) override {
                    // Everything queued: replies and signals run their callbacks from here.
                    while (sd_bus_process(bus_, nullptr) > 0) {
                    }
                }

            private:
                explicit PortalBus(sd_bus* bus) : bus_(bus) { addPollWatch(this); }
                sd_bus* bus_;
            };

            // One request in flight.
            struct Request {
                PortalBus* bus = nullptr;
                std::string path;                 // the request object the Response comes from
                sd_bus_slot* signalSlot = nullptr;
                sd_bus_slot* callSlot = nullptr;
                bool done = false;
                PortalOutcome outcome = PortalOutcome::Unavailable;
                std::vector<std::string> uris;

                ~Request() {
                    sd_bus_slot_unref(signalSlot);
                    sd_bus_slot_unref(callSlot);
                }

                bool subscribe(const std::string& at) {
                    sd_bus_slot_unref(signalSlot);
                    signalSlot = nullptr;
                    path = at;
                    return sd_bus_match_signal(bus->bus(), &signalSlot, nullptr, path.c_str(), "org.freedesktop.portal.Request",
                                               "Response", &Request::onResponse, this) >= 0;
                }

                static int onReply(sd_bus_message* m, void* data, sd_bus_error*) {
                    auto* self = static_cast<Request*>(data);
                    sd_bus_slot_unref(self->callSlot);
                    self->callSlot = nullptr;
                    if (sd_bus_message_is_method_error(m, nullptr)) {
                        self->outcome = PortalOutcome::Unavailable;
                        self->done = true;
                        return 0;
                    }
                    const char* handle = nullptr;
                    if (sd_bus_message_read(m, "o", &handle) >= 0 && handle != nullptr && self->path != handle) {
                        self->subscribe(handle);   // an old portal, whose path isn't the one we predicted
                    }
                    return 0;
                }

                static int onResponse(sd_bus_message* m, void* data, sd_bus_error*) {
                    auto* self = static_cast<Request*>(data);
                    std::uint32_t response = 2;
                    if (sd_bus_message_read(m, "u", &response) < 0) {
                        response = 2;
                    }
                    if (response == 0 && sd_bus_message_enter_container(m, SD_BUS_TYPE_ARRAY, "{sv}") > 0) {
                        while (sd_bus_message_enter_container(m, SD_BUS_TYPE_DICT_ENTRY, "sv") > 0) {
                            const char* key = nullptr;
                            sd_bus_message_read(m, "s", &key);
                            if (key != nullptr && std::strcmp(key, "uris") == 0 &&
                                sd_bus_message_enter_container(m, SD_BUS_TYPE_VARIANT, "as") > 0) {
                                char** list = nullptr;
                                if (sd_bus_message_read_strv(m, &list) >= 0 && list != nullptr) {
                                    for (char** at = list; *at != nullptr; ++at) {
                                        self->uris.emplace_back(*at);
                                        free(*at);
                                    }
                                    free(list);
                                }
                                sd_bus_message_exit_container(m);
                            } else {
                                sd_bus_message_skip(m, "v");
                            }
                            sd_bus_message_exit_container(m);
                        }
                        sd_bus_message_exit_container(m);
                    }
                    self->outcome = response == 0 ? PortalOutcome::Chosen : PortalOutcome::Cancelled;
                    self->done = true;
                    return 0;
                }
            };

            // The options a{sv} of OpenFile/SaveFile.
            bool appendOptions(sd_bus_message* m, const PortalFileRequest& request, const std::string& token) {
                const FileDialogOptions& o = request.options;
                int r = sd_bus_message_open_container(m, SD_BUS_TYPE_ARRAY, "{sv}");
                r = r < 0 ? r : sd_bus_message_append(m, "{sv}", "handle_token", "s", token.c_str());
                r = r < 0 ? r : sd_bus_message_append(m, "{sv}", "modal", "b", 1);
                if (request.kind == PortalFileRequest::Kind::Open) {
                    r = r < 0 ? r : sd_bus_message_append(m, "{sv}", "multiple", "b", request.multiple ? 1 : 0);
                }
                if (request.kind == PortalFileRequest::Kind::Folder) {
                    r = r < 0 ? r : sd_bus_message_append(m, "{sv}", "directory", "b", 1);
                }
                const auto filters = request.kind == PortalFileRequest::Kind::Folder
                    ? std::vector<std::pair<std::string, std::vector<std::string>>>() : portalFilters(o.filters);
                if (!filters.empty()) {
                    r = r < 0 ? r : sd_bus_message_open_container(m, SD_BUS_TYPE_DICT_ENTRY, "sv");
                    r = r < 0 ? r : sd_bus_message_append(m, "s", "filters");
                    r = r < 0 ? r : sd_bus_message_open_container(m, SD_BUS_TYPE_VARIANT, "a(sa(us))");
                    r = r < 0 ? r : sd_bus_message_open_container(m, SD_BUS_TYPE_ARRAY, "(sa(us))");
                    for (const auto& filter : filters) {
                        r = r < 0 ? r : sd_bus_message_open_container(m, SD_BUS_TYPE_STRUCT, "sa(us)");
                        r = r < 0 ? r : sd_bus_message_append(m, "s", filter.first.c_str());
                        r = r < 0 ? r : sd_bus_message_open_container(m, SD_BUS_TYPE_ARRAY, "(us)");
                        for (const std::string& glob : filter.second) {
                            r = r < 0 ? r : sd_bus_message_append(m, "(us)", 0u, glob.c_str());   // 0: a glob
                        }
                        r = r < 0 ? r : sd_bus_message_close_container(m);
                        r = r < 0 ? r : sd_bus_message_close_container(m);
                    }
                    r = r < 0 ? r : sd_bus_message_close_container(m);
                    r = r < 0 ? r : sd_bus_message_close_container(m);
                    r = r < 0 ? r : sd_bus_message_close_container(m);
                }
                if (request.kind == PortalFileRequest::Kind::Save) {
                    const std::string name = withDefaultExtension(o.defaultFileName, o.defaultExtension);
                    if (!name.empty()) {
                        r = r < 0 ? r : sd_bus_message_append(m, "{sv}", "current_name", "s", name.c_str());
                    }
                }
                if (!o.initialDirectory.empty()) {
                    // A byte string with its terminating zero, as the portal wants file names.
                    r = r < 0 ? r : sd_bus_message_open_container(m, SD_BUS_TYPE_DICT_ENTRY, "sv");
                    r = r < 0 ? r : sd_bus_message_append(m, "s", "current_folder");
                    r = r < 0 ? r : sd_bus_message_open_container(m, SD_BUS_TYPE_VARIANT, "ay");
                    r = r < 0 ? r : sd_bus_message_append_array(m, 'y', o.initialDirectory.c_str(), o.initialDirectory.size() + 1);
                    r = r < 0 ? r : sd_bus_message_close_container(m);
                    r = r < 0 ? r : sd_bus_message_close_container(m);
                }
                r = r < 0 ? r : sd_bus_message_close_container(m);
                return r >= 0;
            }

            const char* defaultTitle(PortalFileRequest::Kind kind) {
                switch (kind) {
                    case PortalFileRequest::Kind::Open: return "Open";
                    case PortalFileRequest::Kind::Save: return "Save";
                    case PortalFileRequest::Kind::Folder: return "Choose a Folder";
                }
                return "";
            }

        }

        PortalOutcome runPortalFileChooser(const PortalFileRequest& request, NativeWindowHandle owner,
                                           std::vector<std::string>& paths) {
            PortalBus* bus = PortalBus::get();
            if (bus == nullptr) {
                return PortalOutcome::Unavailable;
            }
            static unsigned counter = 0;
            const std::string token = "newui" + std::to_string(++counter);

            Request state;
            state.bus = bus;
            if (!state.subscribe(portalRequestPath(bus->uniqueName(), token))) {
                return PortalOutcome::Unavailable;
            }

            sd_bus_message* m = nullptr;
            const char* method = request.kind == PortalFileRequest::Kind::Save ? "SaveFile" : "OpenFile";
            if (sd_bus_message_new_method_call(bus->bus(), &m, kPortalService, kPortalPath, "org.freedesktop.portal.FileChooser",
                                               method) < 0) {
                return PortalOutcome::Unavailable;
            }
            const std::string title = request.options.title.empty() ? defaultTitle(request.kind) : request.options.title;
            const bool built = sd_bus_message_append(m, "ss", request.parentWindow.c_str(), title.c_str()) >= 0 &&
                               appendOptions(m, request, token);
            // The first call may start the portal service: allow it time.
            const int sent = built ? sd_bus_call_async(bus->bus(), &state.callSlot, m, &Request::onReply, &state, 60u * 1000000u) : -1;
            sd_bus_message_unref(m);
            if (sent < 0) {
                return PortalOutcome::Unavailable;
            }

            RunLoop& loop = RunLoop::current();
            bool quit = false;
            if (loop) {
                // The portal's dialog is another program's window: runModal() has none of ours to show.
                quit = !loop.runModal(nullptr, owner, [&state]() { return state.done; });
            } else {
                while (!state.done) {
                    const int r = sd_bus_process(bus->bus(), nullptr);
                    if (r < 0) {
                        break;
                    }
                    if (r == 0 && sd_bus_wait(bus->bus(), UINT64_MAX) < 0) {
                        break;
                    }
                }
            }

            if (!state.done) {
                // Given up (the app is quitting, or the bus failed): take the portal's dialog down.
                sd_bus_call_method(bus->bus(), kPortalService, state.path.c_str(), "org.freedesktop.portal.Request", "Close",
                                   nullptr, nullptr, "");
                return quit ? PortalOutcome::Cancelled : PortalOutcome::Unavailable;
            }
            if (state.outcome != PortalOutcome::Chosen) {
                return state.outcome;
            }
            paths.clear();
            for (const std::string& uri : state.uris) {
                std::string path = pathFromFileUri(uri);
                if (!path.empty()) {
                    paths.push_back(std::move(path));
                }
            }
            return paths.empty() ? PortalOutcome::Cancelled : PortalOutcome::Chosen;
        }

        namespace {

            constexpr const char* kSettingsInterface = "org.freedesktop.portal.Settings";
            constexpr const char* kAppearance = "org.freedesktop.appearance";
            constexpr const char* kInterface = "org.gnome.desktop.interface";
            constexpr const char* kMouse = "org.gnome.desktop.peripherals.mouse";

            bool isOurs(const char* space) {
                return space != nullptr &&
                    (std::strcmp(space, kAppearance) == 0 || std::strcmp(space, kInterface) == 0 || std::strcmp(space, kMouse) == 0);
            }

            // One setting, from the variant m is at (which is read past, whatever it is).
            void readSetting(sd_bus_message* m, const char* space, const char* key, PortalAppearance& out) {
                const char* contents = nullptr;
                char type = 0;
                if (sd_bus_message_peek_type(m, &type, &contents) <= 0 || type != SD_BUS_TYPE_VARIANT || contents == nullptr) {
                    return;
                }
                const auto is = [&](const char* inSpace, const char* name, const char* signature) {
                    return std::strcmp(space, inSpace) == 0 && std::strcmp(key, name) == 0 && std::strcmp(contents, signature) == 0;
                };
                if (is(kMouse, "double-click", "i")) {
                    std::int32_t ms = 0;
                    if (sd_bus_message_read(m, "v", "i", &ms) > 0) {
                        out.doubleClickMs = ms;
                    }
                } else if (is(kInterface, "cursor-blink", "b")) {
                    int on = 1;
                    if (sd_bus_message_read(m, "v", "b", &on) > 0) {
                        out.caretBlink = on != 0;
                    }
                } else if (is(kInterface, "cursor-blink-time", "i")) {
                    std::int32_t ms = 0;
                    if (sd_bus_message_read(m, "v", "i", &ms) > 0) {
                        out.caretBlinkTimeMs = ms;
                    }
                } else if (is(kInterface, "text-scaling-factor", "d")) {
                    double factor = 1.0;
                    if (sd_bus_message_read(m, "v", "d", &factor) > 0) {
                        out.textScaling = factor;
                    }
                } else if (std::strcmp(space, kAppearance) != 0) {
                    sd_bus_message_skip(m, "v");
                } else if (std::strcmp(key, "color-scheme") == 0 && std::strcmp(contents, "u") == 0) {
                    std::uint32_t scheme = 0;
                    if (sd_bus_message_read(m, "v", "u", &scheme) > 0) {
                        out.colorScheme = scheme;
                    }
                } else if (std::strcmp(key, "accent-color") == 0 && std::strcmp(contents, "(ddd)") == 0) {
                    PortalAppearance::Rgb accent;
                    if (sd_bus_message_read(m, "v", "(ddd)", &accent.r, &accent.g, &accent.b) > 0) {
                        out.accent = accent;
                    }
                } else {
                    sd_bus_message_skip(m, "v");
                }
            }

            // ReadAll's answer: a{sa{sv}}, settings by namespace.
            PortalAppearance readSettings(sd_bus_message* m) {
                PortalAppearance result;
                if (sd_bus_message_enter_container(m, SD_BUS_TYPE_ARRAY, "{sa{sv}}") <= 0) {
                    return result;
                }
                while (sd_bus_message_enter_container(m, SD_BUS_TYPE_DICT_ENTRY, "sa{sv}") > 0) {
                    const char* space = nullptr;
                    sd_bus_message_read(m, "s", &space);
                    if (isOurs(space) && sd_bus_message_enter_container(m, SD_BUS_TYPE_ARRAY, "{sv}") > 0) {
                        while (sd_bus_message_enter_container(m, SD_BUS_TYPE_DICT_ENTRY, "sv") > 0) {
                            const char* key = nullptr;
                            if (sd_bus_message_read(m, "s", &key) > 0) {
                                readSetting(m, space, key, result);
                            }
                            sd_bus_message_exit_container(m);
                        }
                        sd_bus_message_exit_container(m);
                    } else {
                        sd_bus_message_skip(m, "a{sv}");
                    }
                    sd_bus_message_exit_container(m);
                }
                sd_bus_message_exit_container(m);
                return result;
            }

            // The ReadAll call for our namespaces; null if it can't be made.
            sd_bus_message* settingsCall(sd_bus* bus) {
                sd_bus_message* m = nullptr;
                if (sd_bus_message_new_method_call(bus, &m, kPortalService, kPortalPath, kSettingsInterface, "ReadAll") < 0) {
                    return nullptr;
                }
                if (sd_bus_message_append(m, "as", 3, kAppearance, kInterface, kMouse) < 0) {
                    sd_bus_message_unref(m);
                    return nullptr;
                }
                return m;
            }

            // What watchPortalAppearance() was given; kept for the life of the process, as the bus is.
            struct AppearanceWatch {
                std::function<void(const PortalAppearance&)> reported;

                static int onSettings(sd_bus_message* m, void* data, sd_bus_error*) {
                    if (!sd_bus_message_is_method_error(m, nullptr)) {
                        static_cast<AppearanceWatch*>(data)->reported(readSettings(m));
                    }
                    return 0;
                }

                static int onChanged(sd_bus_message* m, void* data, sd_bus_error*) {
                    const char* space = nullptr;
                    const char* key = nullptr;
                    if (sd_bus_message_read(m, "ss", &space, &key) > 0 && isOurs(space)) {
                        PortalAppearance change;
                        readSetting(m, space, key, change);
                        static_cast<AppearanceWatch*>(data)->reported(change);
                    }
                    return 0;
                }
            };

        }

        bool readPortalAppearance(PortalAppearance& out, int timeoutMs) {
            sd_bus* bus = nullptr;
            if (sd_bus_open_user(&bus) < 0) {
                return false;
            }
            bool answered = false;
            if (sd_bus_message* m = settingsCall(bus)) {
                sd_bus_message* reply = nullptr;
                if (sd_bus_call(bus, m, std::uint64_t(timeoutMs) * 1000u, nullptr, &reply) >= 0) {
                    out = readSettings(reply);
                    answered = true;
                }
                sd_bus_message_unref(reply);
                sd_bus_message_unref(m);
            }
            sd_bus_close_unref(bus);
            return answered;
        }

        bool watchPortalAppearance(std::function<void(const PortalAppearance&)> reported) {
            PortalBus* bus = PortalBus::get();
            if (bus == nullptr) {
                return false;
            }
            auto* watch = new AppearanceWatch{ std::move(reported) };
            // The signal first, so a change while ReadAll is being answered isn't missed.
            if (sd_bus_match_signal(bus->bus(), nullptr, kPortalService, kPortalPath, kSettingsInterface, "SettingChanged",
                                    &AppearanceWatch::onChanged, watch) < 0) {
                delete watch;
                return false;
            }
            if (sd_bus_message* m = settingsCall(bus->bus())) {
                // The call may start the portal service: allow it time.
                sd_bus_call_async(bus->bus(), nullptr, m, &AppearanceWatch::onSettings, watch, 60u * 1000000u);
                sd_bus_message_unref(m);
            }
            return true;
        }

#else

        bool readPortalAppearance(PortalAppearance&, int) { return false; }
        bool watchPortalAppearance(std::function<void(const PortalAppearance&)>) { return false; }

        PortalOutcome runPortalFileChooser(const PortalFileRequest&, NativeWindowHandle, std::vector<std::string>&) {
            return PortalOutcome::Unavailable;
        }

#endif

    }

}
