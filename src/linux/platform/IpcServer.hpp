#pragma once
// POSIX Unix domain socket IPC + flock single-instance lock.
// Intentionally ZERO GTK/GLib dependencies so it compiles standalone.

#include <functional>
#include <string>
#include <vector>

namespace mydock::linux_app {

std::string IpcSocketPath();
std::string IpcLockPath();

class IpcServer {
public:
    IpcServer() = default;
    ~IpcServer();

    IpcServer(const IpcServer&) = delete;
    IpcServer& operator=(const IpcServer&) = delete;
    IpcServer(IpcServer&& other) noexcept;
    IpcServer& operator=(IpcServer&& other) noexcept;

    // Acquires single-instance flock and binds/listens on the Unix domain socket.
    // Returns false if another instance holds the lock or socket setup fails.
    bool Start();
    void Stop();

    bool IsRunning() const { return listenFd_ >= 0; }
    int Fd() const { return listenFd_; }

    // Non-blocking accept loop; passes each received command to handler and writes
    // handler's return value (+ '\n') back to the client (defaults to "ok\n").
    void Poll(const std::function<std::string(const std::string&)>& handler);

    // Convenience non-blocking poll returning received commands (replies "ok\n").
    std::vector<std::string> PollCommands();

private:
    int lockFd_ = -1;
    int listenFd_ = -1;
    std::string sockPath_;
};

// Connects to the running mydock instance, sends `cmd + "\n"`, and optionally reads
// the single-line reply (up to 4096 bytes) into `reply`.
bool IpcClientSend(const std::string& cmd, std::string* reply = nullptr, int timeoutMs = 500);

}  // namespace mydock::linux_app
