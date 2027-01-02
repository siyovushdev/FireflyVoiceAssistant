#include "firefly/LightWorker.h"

#include <cerrno>
#include <chrono>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <stdexcept>
#include <string_view>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

extern char** environ;

namespace firefly {
namespace {
using Clock = std::chrono::steady_clock;
constexpr std::size_t MaxRequest = 2 * 1024 * 1024;
constexpr std::size_t MaxReply = 64 * 1024;

void waitFor(int fd, short event, Clock::time_point deadline) {
    for (;;) {
        const auto ms = std::chrono::ceil<std::chrono::milliseconds>(deadline - Clock::now()).count();
        if (ms <= 0) throw std::runtime_error("9H worker timeout");
        // A reply arriving before a request is complete is out of sync.
        pollfd p{fd, static_cast<short>(event | POLLIN), 0};
        const int rc = ::poll(&p, 1, static_cast<int>(ms));
        if (rc < 0 && errno == EINTR) continue;
        if (!rc) throw std::runtime_error("9H worker timeout");
        if (rc < 0 || p.revents != event) throw std::runtime_error("9H worker disconnected or out of sync");
        return;
    }
}

void writeLine(int fd, std::string_view bytes, Clock::time_point deadline) {
    while (!bytes.empty()) {
        waitFor(fd, POLLOUT, deadline);
        const auto n = ::send(fd, bytes.data(), bytes.size(), MSG_NOSIGNAL | MSG_DONTWAIT);
        if (n < 0 && (errno == EINTR || errno == EAGAIN)) continue;
        if (n <= 0) throw std::runtime_error("9H worker write failed");
        bytes.remove_prefix(static_cast<std::size_t>(n));
    }
}

std::string readLine(int fd, Clock::time_point deadline) {
    std::string line;
    for (;;) {
        waitFor(fd, POLLIN, deadline);
        char buffer[4096];
        const auto n = ::recv(fd, buffer, sizeof(buffer), MSG_DONTWAIT);
        if (n < 0 && (errno == EINTR || errno == EAGAIN)) continue;
        if (n <= 0) throw std::runtime_error("9H worker read failed");
        std::string_view chunk(buffer, static_cast<std::size_t>(n));
        const bool complete = chunk.back() == '\n';
        if (complete) chunk.remove_suffix(1);
        if (line.size() + chunk.size() > MaxReply || chunk.find_first_of("\r\n\0", 0, 3) != std::string_view::npos)
            throw std::runtime_error("Invalid 9H worker frame");
        line.append(chunk);
        if (complete) {
            if (line.empty() || line.front() != '{' || line.back() != '}')
                throw std::runtime_error("Invalid 9H worker reply");
            return line;
        }
    }
}
} // namespace

LightWorker::LightWorker(const std::string& python, const std::string& script, const std::string& modelDir) {
    for (const auto* path : {&python, &script, &modelDir}) {
        if (path->empty() || path->front() != '/' || path->find('\0') != std::string::npos)
            throw std::runtime_error("9H worker paths must be absolute");
    }

    int pair[2];
    if (::socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, pair))
        throw std::runtime_error("Cannot create 9H socketpair");
    posix_spawn_file_actions_t actions;
    int rc = ::posix_spawn_file_actions_init(&actions);
    if (!rc) {
        rc = ::posix_spawn_file_actions_adddup2(&actions, pair[1], STDIN_FILENO);
        if (!rc) rc = ::posix_spawn_file_actions_adddup2(&actions, pair[1], STDOUT_FILENO);
        if (!rc) rc = ::posix_spawn_file_actions_addclosefrom_np(&actions, 3);
        char* argv[]{const_cast<char*>(python.c_str()), const_cast<char*>("-s"), const_cast<char*>("-B"), const_cast<char*>("-u"),
                     const_cast<char*>(script.c_str()), const_cast<char*>("--model-dir"),
                     const_cast<char*>(modelDir.c_str()), nullptr};
        if (!rc) rc = ::posix_spawn(&child_, python.c_str(), &actions, nullptr, argv, environ);
        ::posix_spawn_file_actions_destroy(&actions);
    }
    ::close(pair[1]);
    if (rc) {
        ::close(pair[0]);
        throw std::runtime_error("Cannot start 9H worker");
    }
    socket_ = pair[0];
    try {
        const auto ready = readLine(socket_, Clock::now() + std::chrono::seconds(30));
        if (ready != R"({"ready":true})" && ready != R"({"ready": true})")
            throw std::runtime_error("9H worker not ready");
    } catch (...) {
        stop();
        throw;
    }
}

LightWorker::~LightWorker() {
    stop();
}

void LightWorker::stop() noexcept {
    available_ = false;
    if (socket_ < 0) return;
    ::close(socket_);
    socket_ = -1;
    // Allow normal EOF cleanup, then reap only our own child even if it hung.
    const auto deadline = Clock::now() + std::chrono::milliseconds(250);
    do {
        const auto rc = ::waitpid(child_, nullptr, WNOHANG);
        if (rc == child_ || (rc < 0 && errno == ECHILD)) return;
        ::poll(nullptr, 0, 10);
    } while (Clock::now() < deadline);
    ::kill(child_, SIGKILL);
    while (::waitpid(child_, nullptr, 0) < 0 && errno == EINTR) {}
}

std::string LightWorker::request(const std::string& jsonLine) {
    if (jsonLine.empty() || jsonLine.size() > MaxRequest || jsonLine.front() != '{' || jsonLine.back() != '}' ||
        jsonLine.find_first_of("\r\n\0", 0, 3) != std::string::npos)
        throw std::runtime_error("Invalid 9H request frame");
    const auto deadline = Clock::now() + std::chrono::seconds(5);
    std::unique_lock<std::timed_mutex> lock(mutex_, deadline);
    if (!lock) throw std::runtime_error("9H worker busy");
    if (socket_ < 0) throw std::runtime_error("9H worker unavailable");
    try {
        writeLine(socket_, jsonLine + '\n', deadline);
        return readLine(socket_, deadline);
    } catch (...) {
        // Never allow a late response to authorize a subsequent command.
        stop();
        throw;
    }
}

} // namespace firefly
