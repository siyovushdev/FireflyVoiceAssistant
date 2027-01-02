#pragma once

#include <atomic>
#include <mutex>
#include <string>
#include <sys/types.h>

namespace firefly {

// One local 9H process. Only the caller interprets and validates the reply.
class LightWorker {
public:
    LightWorker(const std::string& python, const std::string& script, const std::string& modelDir);
    ~LightWorker();
    bool available() const { return available_.load(); }
    LightWorker(const LightWorker&) = delete;
    LightWorker& operator=(const LightWorker&) = delete;

    // Compact JSON object, without the newline terminator. Never retries a command.
    std::string request(const std::string& jsonLine);

private:
    void stop() noexcept;
    std::atomic<bool> available_{true};
    std::timed_mutex mutex_;
    int socket_ = -1;
    pid_t child_ = -1;
};

} // namespace firefly
