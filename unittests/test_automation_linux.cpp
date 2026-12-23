#include "newui/automation.h"
#include "newui/runloop.h"

#include <gtest/gtest.h>

#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>

using namespace newui;

namespace {

    int connectTo(const std::string& path) {
        sockaddr_un address {};
        address.sun_family = AF_UNIX;
        std::strncpy(address.sun_path, path.c_str(), sizeof(address.sun_path) - 1);
        const int fd = ::socket(AF_UNIX, SOCK_STREAM, 0);
        if (::connect(fd, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) != 0) {
            ::close(fd);
            return -1;
        }
        return fd;
    }

    std::string ask(int fd, const std::string& request) {
        const std::string line = request + "\n";
        if (::write(fd, line.data(), line.size()) < 0) {
            return std::string();
        }
        std::string answer;
        char c;
        while (::read(fd, &c, 1) == 1 && c != '\n') {
            answer += c;
        }
        return answer;
    }

}

// The socket server (src/common/automation_unixsocket.cpp) as Linux uses it: in $XDG_RUNTIME_DIR when there is one.
TEST(LinuxAutomationServer, AnswersRequestsOverASocketOnlyItsUserCanUse) {
    const std::string name = "newui-auto-test-" + std::to_string(::getpid());
    const char* runtime = std::getenv("XDG_RUNTIME_DIR");
    const std::filesystem::path folder = runtime != nullptr && *runtime != '\0' ? std::filesystem::path(runtime)
                                                                               : std::filesystem::temp_directory_path();
    const std::string path = (folder / (name + ".sock")).string();

    RunLoop::RunLoopThread loopThread = RunLoop::runThreaded();
    loopThread.loop->waitForStart();
    ASSERT_TRUE(Automation::start(name, *loopThread.loop));
    EXPECT_FALSE(Automation::start(name, *loopThread.loop));

    struct stat info {};
    ASSERT_EQ(::stat(path.c_str(), &info), 0) << path;
    EXPECT_EQ(info.st_mode & 0777, 0600);

    // One driver after another, as successive test runs are.
    for (int run = 0; run < 2; ++run) {
        const int fd = connectTo(path);
        ASSERT_GE(fd, 0);
        EXPECT_NE(ask(fd, "{\"id\":1,\"cmd\":\"hello\"}").find("\"protocol\":1"), std::string::npos);
        EXPECT_NE(ask(fd, "{\"id\":2,\"cmd\":\"idle\"}").find("\"id\":2"), std::string::npos);
        ::close(fd);
    }

    // stop() with a driver still connected.
    const int fd = connectTo(path);
    ASSERT_GE(fd, 0);
    ask(fd, "{\"cmd\":\"hello\"}");
    Automation::stop();
    EXPECT_NE(::stat(path.c_str(), &info), 0) << "the socket file should be removed";
    ::close(fd);

    loopThread.loop->quit();
    loopThread.thread.join();
}

// "input" is answered without a compositor: its events are checked, and with no window there is nothing to send them to.
TEST(LinuxAutomationInput, EventsAreCheckedAndNeedAWindow) {
    const auto contains = [](const std::string& text, const char* part) { return text.find(part) != std::string::npos; };
    std::string answer = Automation::handle("{\"cmd\":\"input\"}");
    EXPECT_TRUE(contains(answer, "needs an events array")) << answer;
    answer = Automation::handle("{\"cmd\":\"input\",\"events\":[{\"type\":\"jump\"}]}");
    EXPECT_TRUE(contains(answer, "unknown input event type 'jump'")) << answer;
    answer = Automation::handle("{\"cmd\":\"input\",\"events\":[{\"type\":\"keyDown\",\"vk\":7}]}");
    EXPECT_TRUE(contains(answer, "no key for virtual-key code 7")) << answer;
    answer = Automation::handle("{\"cmd\":\"input\",\"events\":[{\"type\":\"down\",\"button\":\"fourth\"}]}");
    EXPECT_TRUE(contains(answer, "unknown mouse button")) << answer;
    answer = Automation::handle("{\"id\":4,\"cmd\":\"input\",\"events\":[{\"type\":\"move\",\"x\":1,\"y\":2},"
                                "{\"type\":\"keyDown\",\"vk\":65},{\"type\":\"text\",\"text\":\"h\"}]}");
    EXPECT_TRUE(contains(answer, "\"ok\":false")) << answer;   // no compositor, or no window shown
    EXPECT_TRUE(contains(answer, "\"id\":4")) << answer;
}
