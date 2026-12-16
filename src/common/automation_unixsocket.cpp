// Automation's transport on macOS and Linux: a Unix domain socket only this user can use, one client at a time. The
// endpoint called <name> is automationSocketPath(name) (each platform's file says where); a name starting with "/" is
// the socket's own path.
#include "../automation_platform.h"

#include <poll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

#include <atomic>
#include <cerrno>
#include <cstring>
#include <thread>

namespace newui {
namespace detail {

namespace {

#ifdef MSG_NOSIGNAL
    constexpr int kSendFlags = MSG_NOSIGNAL;   // a driver that goes away must not kill us (SO_NOSIGPIPE on Apple)
#else
    constexpr int kSendFlags = 0;
#endif

    // Server state: one client at a time (a test run). Writing to wakeWrite ends the server thread.
    std::atomic<bool> running{false};
    std::thread serverThread;
    std::string socketPath;
    int wakeWrite = -1;

    // Blocks until fd is ready for events; false when the server is stopping.
    bool waitFor(int fd, short events, int wake) {
        pollfd fds[2] = { { fd, events, 0 }, { wake, POLLIN, 0 } };
        for (;;) {
            if (::poll(fds, 2, -1) < 0) {
                if (errno == EINTR) {
                    continue;
                }
                return false;
            }
            return fds[1].revents == 0;
        }
    }

    void serveClient(int client, int wake, const std::function<std::string(const std::string&)>& answer) {
        std::string line;
        char buffer[4096];
        while (waitFor(client, POLLIN, wake)) {
            const ssize_t got = ::read(client, buffer, sizeof(buffer));
            if (got <= 0) {
                return;
            }
            for (ssize_t i = 0; i < got; ++i) {
                if (buffer[i] == '\r') {
                    continue;
                }
                if (buffer[i] != '\n') {
                    line += buffer[i];
                    continue;
                }
                const std::string out = answer(line) + "\n";
                line.clear();
                for (size_t sent = 0; sent < out.size();) {
                    if (!waitFor(client, POLLOUT, wake)) {
                        return;
                    }
                    const ssize_t n = ::send(client, out.data() + sent, out.size() - sent, kSendFlags);
                    if (n <= 0) {
                        return;
                    }
                    sent += static_cast<size_t>(n);
                }
            }
        }
    }

    bool sameUser(int client) {
#ifdef __APPLE__
        uid_t user = 0;
        gid_t group = 0;
        return ::getpeereid(client, &user, &group) == 0 && user == ::geteuid();
#else
        ucred peer {};
        socklen_t size = sizeof(peer);
        return ::getsockopt(client, SOL_SOCKET, SO_PEERCRED, &peer, &size) == 0 && peer.uid == ::geteuid();
#endif
    }

    // A socket file nothing answers on is left over from an app that did not stop cleanly.
    bool removeStaleSocket(const sockaddr_un& address) {
        struct stat info {};
        if (::lstat(address.sun_path, &info) != 0) {
            return errno == ENOENT;
        }
        if (!S_ISSOCK(info.st_mode)) {
            return false;
        }
        const int probe = ::socket(AF_UNIX, SOCK_STREAM, 0);
        if (probe < 0) {
            return false;
        }
        const bool served = ::connect(probe, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) == 0;
        ::close(probe);
        return !served && ::unlink(address.sun_path) == 0;
    }

}

bool startAutomationServer(const std::string& name, std::size_t, std::function<std::string(const std::string&)> answer) {
    if (name.empty() || running.exchange(true)) {
        return false;
    }
    socketPath = name.front() == '/' ? name : automationSocketPath(name);

    sockaddr_un address {};
    address.sun_family = AF_UNIX;
    int listener = -1;
    int wake[2] = { -1, -1 };
    // sun_path is only 104 bytes (108 on Linux), and the macOS per-user temporary folder takes about half of it.
    if (socketPath.size() < sizeof(address.sun_path)) {
        std::memcpy(address.sun_path, socketPath.c_str(), socketPath.size() + 1);
        if (removeStaleSocket(address)) {
            listener = ::socket(AF_UNIX, SOCK_STREAM, 0);
        }
    }
    const bool bound = listener >= 0 && ::bind(listener, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) == 0;
    // Restricted before listen(), so there is no moment when someone else could connect.
    if (!bound || ::chmod(address.sun_path, S_IRUSR | S_IWUSR) != 0 || ::listen(listener, 1) != 0 || ::pipe(wake) != 0) {
        if (bound) {
            ::unlink(address.sun_path);
        }
        if (listener >= 0) {
            ::close(listener);
        }
        running = false;
        return false;
    }
    wakeWrite = wake[1];

    serverThread = std::thread([listener, wakeRead = wake[0], answer]() {
        while (waitFor(listener, POLLIN, wakeRead)) {
            const int client = ::accept(listener, nullptr, nullptr);
            if (client < 0) {
                continue;
            }
#ifdef SO_NOSIGPIPE
            const int on = 1;
            ::setsockopt(client, SOL_SOCKET, SO_NOSIGPIPE, &on, sizeof(on));   // a driver that goes away must not kill us
#endif
            if (sameUser(client)) {
                serveClient(client, wakeRead, answer);
            }
            ::close(client);
        }
        ::close(listener);
        ::close(wakeRead);
    });
    return true;
}

void stopAutomationServer() {
    if (!running.exchange(false)) {
        return;
    }
    const char stop = 0;
    if (::write(wakeWrite, &stop, 1) < 0) {
        // the server thread is gone already
    }
    if (serverThread.joinable()) {
        serverThread.join();
    }
    ::close(wakeWrite);
    wakeWrite = -1;
    ::unlink(socketPath.c_str());
}

}
}
