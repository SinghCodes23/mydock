#include "platform/IpcServer.hpp"

#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <poll.h>
#include <sys/file.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

namespace mydock::linux_app {

namespace {

std::string RuntimeDirBase() {
    if (const char* xdg = std::getenv("XDG_RUNTIME_DIR"); xdg && xdg[0] == '/') {
        std::string dir(xdg);
        while (dir.size() > 1 && dir.back() == '/') dir.pop_back();
        return dir;
    }
    return "/tmp";
}

bool UsesRuntimeDir() {
    const char* xdg = std::getenv("XDG_RUNTIME_DIR");
    return xdg && xdg[0] == '/';
}

std::string TrimLine(std::string s) {
    while (!s.empty() && (s.back() == '\n' || s.back() == '\r' || s.back() == ' ' || s.back() == '\t')) {
        s.pop_back();
    }
    size_t start = 0;
    while (start < s.size() && (s[start] == ' ' || s[start] == '\t')) ++start;
    if (start > 0) s.erase(0, start);
    return s;
}

bool WriteAll(int fd, const char* data, size_t len) {
    size_t sent = 0;
    while (sent < len) {
        const ssize_t n = ::send(fd, data + sent, len - sent, MSG_NOSIGNAL);
        if (n > 0) {
            sent += static_cast<size_t>(n);
        } else if (n < 0 && errno == EINTR) {
            continue;
        } else {
            return false;
        }
    }
    return true;
}

std::string ReadClientCommand(int fd) {
    std::string buf;
    buf.reserve(128);
    char tmp[256];
    for (int tries = 0; tries < 5; ++tries) {
        struct pollfd pfd{};
        pfd.fd = fd;
        pfd.events = POLLIN;
        const int pr = ::poll(&pfd, 1, 20);
        if (pr < 0) {
            if (errno == EINTR) continue;
            break;
        }
        if (pr == 0) break;
        const ssize_t n = ::recv(fd, tmp, sizeof(tmp), 0);
        if (n > 0) {
            buf.append(tmp, static_cast<size_t>(n));
            if (buf.find('\n') != std::string::npos || buf.size() >= 4096) break;
        } else if (n == 0) {
            break;
        } else if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) {
            continue;
        } else {
            break;
        }
    }
    return TrimLine(std::move(buf));
}

}  // namespace

std::string IpcSocketPath() {
    if (UsesRuntimeDir()) {
        return RuntimeDirBase() + "/mydock.sock";
    }
    return "/tmp/mydock-" + std::to_string(static_cast<unsigned long>(::getuid())) + ".sock";
}

std::string IpcLockPath() {
    if (UsesRuntimeDir()) {
        return RuntimeDirBase() + "/mydock.lock";
    }
    return "/tmp/mydock-" + std::to_string(static_cast<unsigned long>(::getuid())) + ".lock";
}

IpcServer::~IpcServer() {
    Stop();
}

IpcServer::IpcServer(IpcServer&& other) noexcept
    : lockFd_(other.lockFd_),
      listenFd_(other.listenFd_),
      sockPath_(std::move(other.sockPath_)) {
    other.lockFd_ = -1;
    other.listenFd_ = -1;
}

IpcServer& IpcServer::operator=(IpcServer&& other) noexcept {
    if (this != &other) {
        Stop();
        lockFd_ = other.lockFd_;
        listenFd_ = other.listenFd_;
        sockPath_ = std::move(other.sockPath_);
        other.lockFd_ = -1;
        other.listenFd_ = -1;
    }
    return *this;
}

bool IpcServer::Start() {
    if (listenFd_ >= 0) return true;

    const std::string lockPath = IpcLockPath();
    lockFd_ = ::open(lockPath.c_str(), O_CREAT | O_RDWR | O_CLOEXEC, 0600);
    if (lockFd_ < 0) {
        return false;
    }
    if (::flock(lockFd_, LOCK_EX | LOCK_NB) != 0) {
        ::close(lockFd_);
        lockFd_ = -1;
        return false;
    }

    const std::string sockPath = IpcSocketPath();
    struct sockaddr_un addr{};
    if (sockPath.size() >= sizeof(addr.sun_path)) {
        Stop();
        return false;
    }

    ::unlink(sockPath.c_str());

    listenFd_ = ::socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (listenFd_ < 0) {
        Stop();
        return false;
    }

    addr.sun_family = AF_UNIX;
    std::memcpy(addr.sun_path, sockPath.c_str(), sockPath.size() + 1);

    if (::bind(listenFd_, reinterpret_cast<struct sockaddr*>(&addr), sizeof(addr)) != 0) {
        Stop();
        return false;
    }
    (void)::chmod(sockPath.c_str(), 0600);

    if (::listen(listenFd_, 8) != 0) {
        ::unlink(sockPath.c_str());
        Stop();
        return false;
    }

    sockPath_ = sockPath;
    return true;
}

void IpcServer::Stop() {
    if (listenFd_ >= 0) {
        ::close(listenFd_);
        listenFd_ = -1;
    }
    if (!sockPath_.empty()) {
        ::unlink(sockPath_.c_str());
        sockPath_.clear();
    }
    if (lockFd_ >= 0) {
        (void)::flock(lockFd_, LOCK_UN);
        ::close(lockFd_);
        lockFd_ = -1;
    }
}

void IpcServer::Poll(const std::function<std::string(const std::string&)>& handler) {
    if (listenFd_ < 0) return;

    for (int accepted = 0; accepted < 16; ++accepted) {
        const int clientFd = ::accept4(listenFd_, nullptr, nullptr, SOCK_NONBLOCK | SOCK_CLOEXEC);
        if (clientFd < 0) {
            if (errno == EINTR) continue;
            break;
        }
        const std::string cmd = ReadClientCommand(clientFd);
        std::string reply = "ok";
        if (!cmd.empty() && handler) {
            reply = handler(cmd);
        }
        if (reply.empty() || reply.back() != '\n') reply.push_back('\n');
        (void)WriteAll(clientFd, reply.data(), reply.size());
        ::close(clientFd);
    }
}

std::vector<std::string> IpcServer::PollCommands() {
    std::vector<std::string> out;
    Poll([&out](const std::string& cmd) -> std::string {
        out.push_back(cmd);
        return "ok";
    });
    return out;
}

bool IpcClientSend(const std::string& cmd, std::string* reply, int timeoutMs) {
    const std::string sockPath = IpcSocketPath();
    struct sockaddr_un addr{};
    if (sockPath.size() >= sizeof(addr.sun_path)) {
        return false;
    }

    const int fd = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) return false;

    addr.sun_family = AF_UNIX;
    std::memcpy(addr.sun_path, sockPath.c_str(), sockPath.size() + 1);

    if (::connect(fd, reinterpret_cast<struct sockaddr*>(&addr), sizeof(addr)) != 0) {
        ::close(fd);
        return false;
    }

    std::string payload = cmd;
    if (payload.empty() || payload.back() != '\n') payload.push_back('\n');

    if (!WriteAll(fd, payload.data(), payload.size())) {
        ::close(fd);
        return false;
    }
    (void)::shutdown(fd, SHUT_WR);

    if (reply) {
        reply->clear();
        char tmp[512];
        int remaining = timeoutMs > 0 ? timeoutMs : 500;
        while (reply->size() < 4096) {
            struct pollfd pfd{};
            pfd.fd = fd;
            pfd.events = POLLIN;
            const int pr = ::poll(&pfd, 1, remaining);
            if (pr < 0) {
                if (errno == EINTR) continue;
                break;
            }
            if (pr == 0) break;
            const ssize_t n = ::recv(fd, tmp, sizeof(tmp), 0);
            if (n > 0) {
                reply->append(tmp, static_cast<size_t>(n));
                if (reply->find('\n') != std::string::npos) break;
                remaining = 50;
            } else if (n == 0) {
                break;
            } else if (errno == EINTR) {
                continue;
            } else {
                break;
            }
        }
        *reply = TrimLine(std::move(*reply));
    }

    ::close(fd);
    return true;
}

}  // namespace mydock::linux_app
