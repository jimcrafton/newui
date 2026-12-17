// The desktop portal file chooser (src/linux/portal_linux.h): the helpers, and whole requests against a fake portal
// (org.freedesktop.portal.FileChooser served by this test on a private dbus-daemon), so what goes over D-Bus is
// checked without a desktop. The real portal and its dialog: by hand, with dialogs1. Skipped without dbus-daemon.
#include "../src/linux/portal_linux.h"

#include <gtest/gtest.h>

#include <systemd/sd-bus.h>

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>
#include <signal.h>
#include <string>
#include <thread>
#include <vector>

using namespace newui;
using namespace newui::detail;

TEST(LinuxPortal, FileUrisBecomePaths) {
    EXPECT_EQ(pathFromFileUri("file:///home/me/notes.txt"), "/home/me/notes.txt");
    EXPECT_EQ(pathFromFileUri("file:///home/me/a%20b%C3%A9.txt"), "/home/me/a b\xC3\xA9.txt");
    EXPECT_EQ(pathFromFileUri("file://localhost/tmp/x"), "/tmp/x");
    EXPECT_EQ(pathFromFileUri("file:///bad%2"), "/bad%2");
    EXPECT_EQ(pathFromFileUri("https://example.com/x"), "");
    EXPECT_EQ(pathFromFileUri("file://otherhost/x"), "");
}

TEST(LinuxPortal, FiltersSplitTheirPatterns) {
    const auto filters = portalFilters({ { "Text files", "*.txt; *.md" }, { "", "*.png" }, { "Nothing", " ; " } });
    ASSERT_EQ(filters.size(), 2u);
    EXPECT_EQ(filters[0].first, "Text files");
    EXPECT_EQ(filters[0].second, (std::vector<std::string>{ "*.txt", "*.md" }));
    EXPECT_EQ(filters[1].first, "*.png");   // no name: the pattern names it
    EXPECT_EQ(filters[1].second, (std::vector<std::string>{ "*.png" }));
}

TEST(LinuxPortal, TheDefaultExtensionIsAddedOnlyToANameWithout) {
    EXPECT_EQ(withDefaultExtension("/tmp/report", "txt"), "/tmp/report.txt");
    EXPECT_EQ(withDefaultExtension("/tmp/report.md", "txt"), "/tmp/report.md");
    EXPECT_EQ(withDefaultExtension("/tmp/v1.2/report", "txt"), "/tmp/v1.2/report.txt");
    EXPECT_EQ(withDefaultExtension("/tmp/.hidden", "txt"), "/tmp/.hidden.txt");
    EXPECT_EQ(withDefaultExtension("/tmp/report", ""), "/tmp/report");
}

TEST(LinuxPortal, RequestPathsFollowTheSendersName) {
    EXPECT_EQ(portalRequestPath(":1.42", "newui3"), "/org/freedesktop/portal/desktop/request/1_42/newui3");
}

namespace {

    // A FileChooser that records each call and answers with a Response it was told to give.
    class FakePortal {
    public:
        struct Call {
            std::string method, parent, title;
            std::map<std::string, std::string> strings;          // s options
            std::map<std::string, bool> bools;                   // b options
            std::vector<std::pair<std::string, std::vector<std::string>>> filters;
            std::string currentFolder;                           // ay, without its zero
        };

        std::uint32_t response = 0;
        std::vector<std::string> uris;
        bool fail = false;   // answer the method with an error

        bool start() {
            if (sd_bus_open_user(&bus_) < 0) {
                return false;
            }
            static const sd_bus_vtable vtable[] = {
                SD_BUS_VTABLE_START(0),
                SD_BUS_METHOD("OpenFile", "ssa{sv}", "o", &FakePortal::method, 0),
                SD_BUS_METHOD("SaveFile", "ssa{sv}", "o", &FakePortal::method, 0),
                SD_BUS_VTABLE_END,
            };
            if (sd_bus_add_object_vtable(bus_, nullptr, "/org/freedesktop/portal/desktop", "org.freedesktop.portal.FileChooser",
                                         vtable, this) < 0 ||
                sd_bus_request_name(bus_, "org.freedesktop.portal.Desktop", SD_BUS_NAME_REPLACE_EXISTING | SD_BUS_NAME_ALLOW_REPLACEMENT) < 0) {
                return false;
            }
            thread_ = std::thread([this]() {
                while (!stop_) {
                    if (sd_bus_process(bus_, nullptr) > 0) {
                        continue;
                    }
                    sd_bus_wait(bus_, 50000);
                }
            });
            return true;
        }

        ~FakePortal() {
            stop_ = true;
            if (thread_.joinable()) {
                thread_.join();
            }
            sd_bus_flush_close_unref(bus_);
        }

        std::vector<Call> calls() {
            std::lock_guard<std::mutex> lock(mutex_);
            return calls_;
        }

    private:
        static int method(sd_bus_message* m, void* data, sd_bus_error* error) {
            auto* self = static_cast<FakePortal*>(data);
            Call call;
            call.method = sd_bus_message_get_member(m);
            const char* parent = nullptr;
            const char* title = nullptr;
            sd_bus_message_read(m, "ss", &parent, &title);
            call.parent = parent;
            call.title = title;
            sd_bus_message_enter_container(m, SD_BUS_TYPE_ARRAY, "{sv}");
            while (sd_bus_message_enter_container(m, SD_BUS_TYPE_DICT_ENTRY, "sv") > 0) {
                const char* key = nullptr;
                sd_bus_message_read(m, "s", &key);
                const char* contents = nullptr;
                sd_bus_message_peek_type(m, nullptr, &contents);
                const std::string type = contents != nullptr ? contents : "";
                sd_bus_message_enter_container(m, SD_BUS_TYPE_VARIANT, contents);
                if (type == "s") {
                    const char* s = nullptr;
                    sd_bus_message_read(m, "s", &s);
                    call.strings[key] = s;
                } else if (type == "b") {
                    int b = 0;
                    sd_bus_message_read(m, "b", &b);
                    call.bools[key] = b != 0;
                } else if (type == "ay") {
                    const void* bytes = nullptr;
                    size_t size = 0;
                    sd_bus_message_read_array(m, 'y', &bytes, &size);
                    call.currentFolder.assign(static_cast<const char*>(bytes), size);
                    if (!call.currentFolder.empty() && call.currentFolder.back() == '\0') {
                        call.currentFolder.pop_back();
                    }
                } else if (type == "a(sa(us))") {
                    sd_bus_message_enter_container(m, SD_BUS_TYPE_ARRAY, "(sa(us))");
                    while (sd_bus_message_enter_container(m, SD_BUS_TYPE_STRUCT, "sa(us)") > 0) {
                        const char* name = nullptr;
                        sd_bus_message_read(m, "s", &name);
                        std::vector<std::string> globs;
                        sd_bus_message_enter_container(m, SD_BUS_TYPE_ARRAY, "(us)");
                        std::uint32_t kind = 0;
                        const char* glob = nullptr;
                        while (sd_bus_message_read(m, "(us)", &kind, &glob) > 0) {
                            globs.emplace_back(glob);
                        }
                        sd_bus_message_exit_container(m);
                        sd_bus_message_exit_container(m);
                        call.filters.emplace_back(name, globs);
                    }
                    sd_bus_message_exit_container(m);
                } else {
                    sd_bus_message_skip(m, contents);
                }
                sd_bus_message_exit_container(m);
                sd_bus_message_exit_container(m);
            }
            {
                std::lock_guard<std::mutex> lock(self->mutex_);
                self->calls_.push_back(call);
            }
            if (self->fail) {
                return sd_bus_error_set(error, "org.freedesktop.DBus.Error.Failed", "told to fail");
            }
            const std::string path = portalRequestPath(sd_bus_message_get_sender(m), call.strings["handle_token"]);
            sd_bus_reply_method_return(m, "o", path.c_str());

            sd_bus_message* signal = nullptr;
            sd_bus_message_new_signal(self->bus_, &signal, path.c_str(), "org.freedesktop.portal.Request", "Response");
            sd_bus_message_append(signal, "u", self->response);
            sd_bus_message_open_container(signal, SD_BUS_TYPE_ARRAY, "{sv}");
            sd_bus_message_open_container(signal, SD_BUS_TYPE_DICT_ENTRY, "sv");
            sd_bus_message_append(signal, "s", "uris");
            sd_bus_message_open_container(signal, SD_BUS_TYPE_VARIANT, "as");
            sd_bus_message_open_container(signal, SD_BUS_TYPE_ARRAY, "s");
            for (const std::string& uri : self->uris) {
                sd_bus_message_append(signal, "s", uri.c_str());
            }
            sd_bus_message_close_container(signal);
            sd_bus_message_close_container(signal);
            sd_bus_message_close_container(signal);
            sd_bus_message_append(signal, "{sv}", "current_filter", "s", "ignored");   // an entry to skip
            sd_bus_message_close_container(signal);
            sd_bus_send(self->bus_, signal, nullptr);
            sd_bus_message_unref(signal);
            return 1;
        }

        sd_bus* bus_ = nullptr;
        std::thread thread_;
        std::atomic<bool> stop_{ false };
        std::mutex mutex_;
        std::vector<Call> calls_;
    };

    // A private session bus for the whole suite: the portal code connects once per process, to whatever
    // DBUS_SESSION_BUS_ADDRESS says then.
    class LinuxPortalBus : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            FILE* out = ::popen("dbus-daemon --session --fork --print-address=1 --print-pid=1 2>/dev/null", "r");
            if (out == nullptr) {
                return;
            }
            char address[512] = {};
            char pid[64] = {};
            if (std::fgets(address, sizeof(address), out) != nullptr && std::fgets(pid, sizeof(pid), out) != nullptr) {
                address[std::strcspn(address, "\n")] = '\0';
                daemonPid_ = std::atoi(pid);
                ::setenv("DBUS_SESSION_BUS_ADDRESS", address, 1);
            }
            ::pclose(out);
        }

        static void TearDownTestSuite() {
            if (daemonPid_ > 0) {
                ::kill(daemonPid_, SIGTERM);
            }
        }

        void SetUp() override {
            if (daemonPid_ <= 0) {
                GTEST_SKIP() << "no dbus-daemon";
            }
            ASSERT_TRUE(portal_.start());
        }

        FakePortal portal_;
        static inline int daemonPid_ = 0;
    };

}

TEST_F(LinuxPortalBus, OpenSendsItsOptionsAndReturnsThePathsChosen) {
    portal_.uris = { "file:///tmp/a.txt", "file:///tmp/b%20c.md" };
    PortalFileRequest request;
    request.kind = PortalFileRequest::Kind::Open;
    request.multiple = true;
    request.parentWindow = "wayland:abc";
    request.options.title = "Pick";
    request.options.filters = { { "Text files", "*.txt;*.md" } };
    request.options.initialDirectory = "/tmp";
    std::vector<std::string> paths;
    ASSERT_EQ(runPortalFileChooser(request, nullptr, paths), PortalOutcome::Chosen);
    EXPECT_EQ(paths, (std::vector<std::string>{ "/tmp/a.txt", "/tmp/b c.md" }));

    const auto calls = portal_.calls();
    ASSERT_EQ(calls.size(), 1u);
    const auto& call = calls[0];
    EXPECT_EQ(call.method, "OpenFile");
    EXPECT_EQ(call.parent, "wayland:abc");
    EXPECT_EQ(call.title, "Pick");
    EXPECT_TRUE(call.bools.at("multiple"));
    EXPECT_TRUE(call.bools.at("modal"));
    EXPECT_EQ(call.bools.count("directory"), 0u);
    EXPECT_FALSE(call.strings.at("handle_token").empty());
    ASSERT_EQ(call.filters.size(), 1u);
    EXPECT_EQ(call.filters[0].first, "Text files");
    EXPECT_EQ(call.filters[0].second, (std::vector<std::string>{ "*.txt", "*.md" }));
    EXPECT_EQ(call.currentFolder, "/tmp");
}

TEST_F(LinuxPortalBus, SaveSendsTheSuggestedName) {
    portal_.uris = { "file:///tmp/out" };
    PortalFileRequest request;
    request.kind = PortalFileRequest::Kind::Save;
    request.options.defaultFileName = "untitled";
    request.options.defaultExtension = "txt";
    std::vector<std::string> paths;
    ASSERT_EQ(runPortalFileChooser(request, nullptr, paths), PortalOutcome::Chosen);
    EXPECT_EQ(paths, (std::vector<std::string>{ "/tmp/out" }));   // the extension is the caller's to add
    const auto calls = portal_.calls();
    ASSERT_EQ(calls.size(), 1u);
    EXPECT_EQ(calls[0].method, "SaveFile");
    EXPECT_EQ(calls[0].title, "Save");   // a default title
    EXPECT_EQ(calls[0].strings.at("current_name"), "untitled.txt");
    EXPECT_EQ(calls[0].bools.count("multiple"), 0u);
}

TEST_F(LinuxPortalBus, AFolderIsAnOpenWithDirectoryAndNoFilters) {
    portal_.uris = { "file:///home" };
    PortalFileRequest request;
    request.kind = PortalFileRequest::Kind::Folder;
    request.options.filters = { { "Text files", "*.txt" } };
    std::vector<std::string> paths;
    ASSERT_EQ(runPortalFileChooser(request, nullptr, paths), PortalOutcome::Chosen);
    EXPECT_EQ(paths, (std::vector<std::string>{ "/home" }));
    const auto calls = portal_.calls();
    ASSERT_EQ(calls.size(), 1u);
    EXPECT_EQ(calls[0].method, "OpenFile");
    EXPECT_TRUE(calls[0].bools.at("directory"));
    EXPECT_TRUE(calls[0].filters.empty());
}

TEST_F(LinuxPortalBus, CancellingIsCancelled) {
    portal_.response = 1;
    PortalFileRequest request;
    std::vector<std::string> paths = { "untouched" };
    EXPECT_EQ(runPortalFileChooser(request, nullptr, paths), PortalOutcome::Cancelled);
    EXPECT_EQ(paths, (std::vector<std::string>{ "untouched" }));
}

TEST_F(LinuxPortalBus, AFailedCallIsUnavailable) {
    portal_.fail = true;
    PortalFileRequest request;
    std::vector<std::string> paths;
    EXPECT_EQ(runPortalFileChooser(request, nullptr, paths), PortalOutcome::Unavailable);
}

TEST_F(LinuxPortalBus, RequestsInARowEachGetTheirOwnAnswer) {
    for (int i = 0; i < 3; ++i) {
        portal_.uris = { "file:///tmp/" + std::to_string(i) };
        PortalFileRequest request;
        std::vector<std::string> paths;
        ASSERT_EQ(runPortalFileChooser(request, nullptr, paths), PortalOutcome::Chosen);
        EXPECT_EQ(paths, (std::vector<std::string>{ "/tmp/" + std::to_string(i) }));
    }
}
