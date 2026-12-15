#include "newui/automation.h"
#include "newui/runloop.h"

#include <gtest/gtest.h>

#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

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
        (void)::write(fd, line.data(), line.size());
        std::string answer;
        char c;
        while (::read(fd, &c, 1) == 1 && c != '\n') {
            answer += c;
        }
        return answer;
    }

}

TEST(MacAutomationServer, AnswersRequestsOverASocketOnlyItsUserCanUse) {
    const std::string name = "newui-auto-test-" + std::to_string(::getpid());
    const std::string path = (std::filesystem::temp_directory_path() / (name + ".sock")).string();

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
