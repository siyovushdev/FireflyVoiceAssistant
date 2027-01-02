#include "firefly/LightWorker.h"

#include <cerrno>
#include <cstdlib>
#include <future>
#include <iostream>
#include <stdexcept>
#include <string_view>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

namespace {
constexpr char Python[] = "/usr/bin/python3";

void check(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}

template<class F> void mustFail(F operation) {
    try {
        operation();
    } catch (const std::runtime_error&) {
        return;
    }
    throw std::runtime_error("9H worker accepted a failed operation");
}

// Private Python fixture. No models, devices, configuration or network.
struct Stub {
    char path[64] = "/tmp/firefly-light-worker-XXXXXX";
    Stub() {
        constexpr std::string_view code = R"PY(
import os, sys, time
assert sys.argv[1] == '--model-dir' and sys.dont_write_bytecode
assert sys.argv[2] in ('/model path', '/bad')
print('{"ready":false}' if sys.argv[2] == '/bad' else '{"ready":true}')
for raw in sys.stdin.buffer:
    if raw == b'{"exit":1}\n':
        os._exit(1)
    if raw == b'{"hang":1}\n':
        time.sleep(60)
    if raw == b'{"invalid":1}\n':
        print('bad frame')
    elif raw == b'{"huge":1}\n':
        print('{"message":"' + 'a' * 65536 + '"}')
    elif len(raw) > 65536:
        print('{"length":%d}' % (len(raw) - 1))
    else:
        sys.stdout.buffer.write(raw)
)PY";
        const int fd = ::mkstemp(path);
        check(fd >= 0, "Failed to create test worker");
        const auto written = ::write(fd, code.data(), code.size());
        ::close(fd);
        if (written != static_cast<ssize_t>(code.size())) {
            ::unlink(path);
            throw std::runtime_error("Failed to write test worker");
        }
    }
    ~Stub() { ::unlink(path); }
};
} // namespace

int main() {
    try {
        using firefly::LightWorker;
        Stub stub;
        mustFail([&] { LightWorker worker("python3", stub.path, "/model path"); });
        mustFail([&] { LightWorker worker("/missing-python", stub.path, "/model path"); });
        mustFail([&] { LightWorker worker(Python, stub.path, "/bad"); });
        {
            LightWorker worker(Python, stub.path, "/model path");
            mustFail([&] { worker.request("{}\n{}"); });
            const std::string full = "{\"x\":\"" + std::string(2 * 1024 * 1024 - 8, 'a') + "\"}";
            mustFail([&] { worker.request("{" + full + "}"); });
            check(worker.request(full) == R"({"length":2097152})", "Large frame truncated");
            std::vector<std::future<void>> tasks;
            for (int i = 0; i < 10; ++i) {
                tasks.emplace_back(std::async(std::launch::async, [i, &worker] {
                    const auto text = "{\"text\":\"лампа " + std::to_string(i) + "\"}";
                    check(worker.request(text) == text, "Worker reply crossed request boundaries");
                }));
            }
            for (auto& task : tasks) task.get();
        }
        for (const std::string op : {"exit", "invalid", "huge", "hang"}) {
            LightWorker worker(Python, stub.path, "/model path");
            mustFail([&] { worker.request("{\"" + op + "\":1}"); });
            mustFail([&] { worker.request("{}"); });
        }
        check(::waitpid(-1, nullptr, WNOHANG) == -1 && errno == ECHILD, "Worker child not reaped");
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
