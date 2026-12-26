#include "mssv/process_session.h"

#include <array>
#include <cerrno>
#include <csignal>
#include <cstdlib>
#include <vector>
#include <chrono>
#include <fcntl.h>
#include <iostream>
#include <memory>
#include <poll.h>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <unistd.h>

namespace {
void expect(bool condition, const char* message)
{
    if (!condition) { throw std::runtime_error(message); }
}

class Fd {
public:
    explicit Fd(int fd) : fd_(fd) {}
    ~Fd() { reset(); }
    Fd(const Fd&) = delete;
    Fd& operator=(const Fd&) = delete;
    int get() const { return fd_; }
    void reset() { if (fd_ >= 0) { (void)close(fd_); fd_ = -1; } }
private:
    int fd_;
};

using Session = std::unique_ptr<mssv_process_session, decltype(&mssv_session_destroy)>;

void test_invalid_and_missing()
{
    mssv_process_session* raw = nullptr;
    int32_t error = -1;
    uint32_t retry = 42;
    expect(mssv_session_open("cat", nullptr, 0, &raw, &error, &retry)
        == MSSV_SESSION_INVALID_ARGUMENT, "relative executable rejected");
    expect(raw == nullptr && error == EINVAL && retry == 0, "invalid start outputs");
    expect(mssv_session_open("/bin/cat", nullptr, 1, &raw, &error, &retry)
        == MSSV_SESSION_INVALID_ARGUMENT, "null argument vector rejected");
    expect(mssv_session_open("/bin/cat", nullptr, 257, &raw, &error, &retry)
        == MSSV_SESSION_INVALID_ARGUMENT, "argument count bounded");
    const char* null_argument[] = {nullptr};
    expect(mssv_session_open("/bin/cat", null_argument, 1, &raw, &error, &retry)
        == MSSV_SESSION_INVALID_ARGUMENT, "null argument rejected");
    const std::string too_large(65536, 'x');
    const char* huge_argument[] = {too_large.c_str()};
    expect(mssv_session_open("/bin/cat", huge_argument, 1, &raw, &error, &retry)
        == MSSV_SESSION_INVALID_ARGUMENT, "argument bytes bounded");
    expect(mssv_session_open("/mssv/missing-binary", nullptr, 0, &raw, &error, &retry)
        == MSSV_SESSION_MISSING_EXECUTABLE, "ENOENT classification");
    expect(raw == nullptr && error == ENOENT && retry == 0, "failed start outputs");
    expect(mssv_session_poll_exit(nullptr) == -1, "null poll");
    expect(mssv_session_stop(nullptr, 0, 0) == EINVAL, "null stop");
    mssv_session_destroy(nullptr);
}

void test_pipe_and_lifetime()
{
    mssv_process_session* raw = nullptr;
    int32_t error = -1;
    expect(mssv_session_open("/bin/cat", nullptr, 0, &raw, &error, nullptr)
        == MSSV_SESSION_STARTED, "cat session starts");
    Session session(raw, mssv_session_destroy);
    expect(error == 0 && session != nullptr, "successful start outputs");
    Fd in(mssv_session_take_stdin(raw));
    Fd out(mssv_session_take_stdout(raw));
    expect(in.get() >= 0 && out.get() >= 0, "fd ownership");
    expect(mssv_session_take_stdout(raw) == -1, "one time transfer");
    expect((fcntl(in.get(), F_GETFD) & FD_CLOEXEC) != 0, "stdin CLOEXEC");
    expect(mssv_session_poll_exit(raw) == 0, "cat waits for stdin");
    expect(mssv_session_stop(raw, 10001, 0) == EINVAL, "timeout bound");
    const std::string message = "pcm fixture\n";
    expect(write(in.get(), message.data(), message.size()) == static_cast<ssize_t>(message.size()), "write");
    in.reset();
    std::string observed;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{3};
    bool eof = false;
    while (std::chrono::steady_clock::now() < deadline) {
        pollfd p{out.get(), POLLIN, 0};
        const auto ready = poll(&p, 1, 50);
        if (ready < 0 && errno == EINTR) { continue; }
        expect(ready >= 0, "poll");
        if (ready == 0) { continue; }
        char buffer[64];
        const auto n = read(out.get(), buffer, sizeof(buffer));
        if (n < 0 && errno == EINTR) { continue; }
        expect(n >= 0, "read");
        if (n == 0) { eof = true; break; }
        observed.append(buffer, static_cast<std::size_t>(n));
        expect(observed.size() <= message.size(), "bounded output");
    }
    expect(eof && observed == message, "exact bytes and EOF");
    while (std::chrono::steady_clock::now() < deadline && mssv_session_poll_exit(raw) == 0) {
        std::this_thread::sleep_for(std::chrono::milliseconds{5});
    }
    expect(mssv_session_poll_exit(raw) == 1, "natural exit finalized");
    expect(mssv_session_stop(raw, 0, 0) == 0, "idempotent stop");
    session.reset();
    expect(fcntl(out.get(), F_GETFD) >= 0, "transferred fd survives session destroy");
}

void test_duration_metadata()
{
    mssv_process_session* raw = nullptr;
    // Large stderr prefix exceeds diagnostic capture; duration must still be observed.
    // Malformed values and N/A are ignored. Split the valid line across writes.
    const char* args[] = {"-c",
        "printf 'Duration: N/A\\nDuration: 00:99:00.00\\n' >&2; "
        "i=0; while [ $i -lt 100 ]; do printf '%080d\\n' 0 >&2; i=$((i+1)); done; "
        "printf '  Dura' >&2; sleep 0.05; printf 'tion: 01:02:03.45, secret\\n' >&2; "
        "printf 'Duration: 00:00:01.00\\n' >&2; sleep 0.1"};
    expect(mssv_session_open("/bin/sh", args, 2, &raw, nullptr, nullptr)
        == MSSV_SESSION_STARTED, "duration fixture starts");
    Session session(raw, mssv_session_destroy);
    int64_t value = 0;
    expect(mssv_session_duration_ms(nullptr, &value) == -1 && value == -1, "invalid duration call");
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{3};
    while (std::chrono::steady_clock::now() < deadline && mssv_session_duration_ms(raw, &value) == 0) {
        std::this_thread::sleep_for(std::chrono::milliseconds{5});
    }
    expect(value == 3723450, "valid split duration beyond capture bound");
    while (std::chrono::steady_clock::now() < deadline && mssv_session_poll_exit(raw) == 0) {
        std::this_thread::sleep_for(std::chrono::milliseconds{5});
    }
    expect(mssv_session_poll_exit(raw) == 1, "metadata process finalized");
    expect(mssv_session_duration_ms(raw, &value) == 1 && value == 3723450,
        "duration retained after natural exit");
}

void test_duration_at_eof()
{
    mssv_process_session* raw = nullptr;
    const char* args[] = {"-c", "printf 'Duration: 00:00:00.25' >&2"};
    expect(mssv_session_open("/bin/sh", args, 2, &raw, nullptr, nullptr)
        == MSSV_SESSION_STARTED, "EOF duration starts");
    Session session(raw, mssv_session_destroy);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{3};
    while (std::chrono::steady_clock::now() < deadline && mssv_session_poll_exit(raw) == 0) {
        std::this_thread::sleep_for(std::chrono::milliseconds{5});
    }
    int64_t value = -1;
    expect(mssv_session_poll_exit(raw) == 1, "EOF process finalized");
    expect(mssv_session_duration_ms(raw, &value) == 1 && value == 250, "unterminated final duration parsed");
}

void test_quiet_session()
{
    mssv_process_session* raw = nullptr;
    const char* args[] = {"-c",
        "i=0; while [ $i -lt 2048 ]; do printf '%080d\\n' 0 >&2 || exit 9; i=$((i+1)); done; "
        "printf 'Duration: 00:00:00.25\\n' >&2 || exit 9; printf 'pcm'; exit 7"};
    expect(mssv_session_open_quiet("/bin/sh", args, 2, &raw, nullptr, nullptr)
        == MSSV_SESSION_STARTED, "quiet session starts");
    Session session(raw, mssv_session_destroy);
    Fd out(mssv_session_take_stdout(raw));
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{3};
    while (std::chrono::steady_clock::now() < deadline && mssv_session_poll_exit(raw) == 0) {
        std::this_thread::sleep_for(std::chrono::milliseconds{5});
    }
    int32_t kind = -1, code = -1;
    int64_t duration = 0;
    expect(mssv_session_poll_exit(raw) == 1 &&
        mssv_session_exit_result(raw, &kind, &code) == 1 && kind == MSSV_SESSION_EXIT_CODE && code == 7,
        "quiet stderr cannot stall exit or change its code");
    std::array<char, 8> bytes{};
    const auto count = read(out.get(), bytes.data(), bytes.size());
    expect(count == 3 && std::string_view(bytes.data(), 3) == "pcm", "quiet session preserves stdout");
    expect(mssv_session_duration_ms(raw, &duration) == 0 && duration == -1 &&
        mssv_session_active_count() == 0, "quiet reap keeps quota and omits duration capture");
}

void test_quiet_file_session()
{
    char name[] = "/tmp/mssv-process-input-XXXXXX";
    Fd writer(mkstemp(name));
    expect(writer.get() >= 0, "create input fixture");
    Fd input(open(name, O_RDONLY | O_CLOEXEC));
    const int unlinked = unlink(name);
    expect(input.get() >= 3 && unlinked == 0, "input survives removal of its pathname");
    expect(write(writer.get(), "audio", 5) == 5, "write file input fixture");
    mssv_process_session* raw = nullptr;
    int32_t error = 0;
    expect(mssv_session_open_quiet_file("/bin/cat", nullptr, 0, writer.get(), &raw, &error, nullptr)
        == MSSV_SESSION_INVALID_ARGUMENT && !raw && error == EINVAL, "reject write-capable descriptor");
    writer.reset();
    expect(mssv_session_open_quiet_file("/bin/cat", nullptr, 0, input.get(), &raw, nullptr, nullptr)
        == MSSV_SESSION_STARTED, "start with admitted file descriptor");
    Session session(raw, mssv_session_destroy);
    input.reset();
    expect(mssv_session_take_stdin(raw) == -1, "file session does not expose a writable stdin pipe");
    Fd out(mssv_session_take_stdout(raw));
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{3};
    while (std::chrono::steady_clock::now() < deadline && mssv_session_poll_exit(raw) == 0) {
        std::this_thread::sleep_for(std::chrono::milliseconds{5});
    }
    expect(mssv_session_poll_exit(raw) == 1, "file session reaches EOF");
    std::array<char, 8> bytes{};
    expect(read(out.get(), bytes.data(), bytes.size()) == 5 && std::string_view(bytes.data(), 5) == "audio",
        "stdin reads exact file bytes after the pathname and parent descriptor are gone");
}

void test_exit_result()
{
    int32_t kind = -1, value = -1;
    expect(mssv_session_exit_result(nullptr, &kind, &value) == -1 &&
        kind == MSSV_SESSION_EXIT_UNKNOWN && value == 0, "null exit result");
    const auto exercise = [](const char* executable, const char* const* args, uint32_t count,
                             int32_t expected_kind, int32_t expected_value) {
        mssv_process_session* raw = nullptr;
        expect(mssv_session_open(executable, args, count, &raw, nullptr, nullptr)
            == MSSV_SESSION_STARTED, "exit fixture starts");
        Session session(raw, mssv_session_destroy);
        int32_t k = -1, v = -1;
        expect(mssv_session_exit_result(raw, &k, &v) == 0 && k == MSSV_SESSION_EXIT_UNKNOWN &&
            v == 0, "unfinalized status unavailable");
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{3};
        while (std::chrono::steady_clock::now() < deadline && mssv_session_poll_exit(raw) == 0)
            std::this_thread::sleep_for(std::chrono::milliseconds{5});
        expect(mssv_session_poll_exit(raw) == 1, "exit fixture finalized");
        const auto known = mssv_session_exit_result(raw, &k, &v);
        if (known != 1 || k != expected_kind || v != expected_value) {
            std::cerr << "exit fixture: known=" << known << " kind=" << k << " value=" << v
                << " expected_kind=" << expected_kind << " expected_value=" << expected_value << '\n';
            throw std::runtime_error("actual exit status");
        }
        expect(mssv_session_stop(raw, 0, 0) == 0 &&
            mssv_session_exit_result(raw, &k, &v) == 1 && k == expected_kind &&
            v == expected_value, "natural result survives idempotent stop");
    };
    const char* zero[] = {"-c", "exit 0"};
    const char* nonzero[] = {"-c", "exit 7"};
    const char* signaled[] = {"--signal-fixture"};
    exercise("/bin/sh", zero, 2, MSSV_SESSION_EXIT_CODE, 0);
    exercise("/bin/sh", nonzero, 2, MSSV_SESSION_EXIT_CODE, 7);
    // Use this test binary directly, not shell PID expansion or inherited
    // catchable signal dispositions. SIGKILL cannot be blocked or ignored.
    exercise("/proc/self/exe", signaled, 1, MSSV_SESSION_EXIT_SIGNAL, SIGKILL);
}

void test_stop()
{
    mssv_process_session* raw = nullptr;
    const char* args[] = {"30"};
    expect(mssv_session_open("/bin/sleep", args, 1, &raw, nullptr, nullptr)
        == MSSV_SESSION_STARTED, "sleep starts");
    Session session(raw, mssv_session_destroy);
    expect(mssv_session_stop(raw, 500, 1000) == 0, "owned group cleanup");
    expect(mssv_session_poll_exit(raw) == 1, "stopped session finalized");
    int32_t kind = -1, value = -1;
    expect(mssv_session_exit_result(raw, &kind, &value) == 1 &&
        kind == MSSV_SESSION_EXIT_CANCELLED && value == 0, "explicit stop classified separately");
}
void test_session_quota()
{
    expect(mssv_session_active_count() == 0, "initial quota empty");
    expect(mssv_session_configure_limit(0) == EINVAL, "zero limit rejected");
    expect(mssv_session_configure_limit(257) == EINVAL, "limit ceiling enforced");
    expect(mssv_session_configure_limit(2) == 0, "configure idle quota");
    mssv_process_session* failed = nullptr;
    expect(mssv_session_open("/mssv/missing-binary", nullptr, 0, &failed, nullptr, nullptr)
        == MSSV_SESSION_MISSING_EXECUTABLE, "failed spawn");
    expect(failed == nullptr && mssv_session_active_count() == 0, "failed spawn releases reservation");

    constexpr std::size_t n = 8;
    std::array<Session, n> sessions{
        Session(nullptr, mssv_session_destroy), Session(nullptr, mssv_session_destroy),
        Session(nullptr, mssv_session_destroy), Session(nullptr, mssv_session_destroy),
        Session(nullptr, mssv_session_destroy), Session(nullptr, mssv_session_destroy),
        Session(nullptr, mssv_session_destroy), Session(nullptr, mssv_session_destroy)};
    std::array<int32_t, n> statuses{};
    std::array<uint32_t, n> retries{};
    std::vector<std::jthread> workers;
    workers.reserve(n);
    for (std::size_t i = 0; i < n; ++i) {
        workers.emplace_back([&, i] {
            mssv_process_session* raw = nullptr;
            const char* args[] = {"30"};
            statuses[i] = mssv_session_open("/bin/sleep", args, 1, &raw, nullptr, &retries[i]);
            sessions[i].reset(raw);
        });
    }
    workers.clear(); // jthread joins; keep the started sessions alive.
    std::size_t started = 0;
    for (std::size_t i = 0; i < n; ++i) {
        if (statuses[i] == MSSV_SESSION_STARTED) {
            expect(sessions[i] != nullptr, "successful concurrent start");
            ++started;
        } else {
            expect(statuses[i] == MSSV_SESSION_ADMISSION_DENIED && sessions[i] == nullptr
                && retries[i] > 0, "concurrent quota denial");
        }
    }
    expect(started == 2 && mssv_session_active_count() == 2, "exact concurrent session ceiling");
    expect(mssv_session_configure_limit(3) == EBUSY, "cannot reconfigure active quota");
    for (auto& session : sessions) {
        if (session) {
            expect(mssv_session_stop(session.get(), 500, 1000) == 0, "quota stop");
            expect(mssv_session_stop(session.get(), 0, 0) == 0, "quota repeated stop");
        }
    }
    expect(mssv_session_active_count() == 0, "reaping releases slots exactly once");
    expect(mssv_session_configure_limit(32) == 0, "restore default quota");
}
} // namespace

int main(int argc, char** argv)
{
    if (argc == 2 && std::string(argv[1]) == "--signal-fixture") {
        (void)raise(SIGKILL);
        return 125; // If signaling unexpectedly fails, never report success.
    }
    try {
        expect(mssv_session_abi_version() == MSSV_SESSION_ABI_VERSION, "ABI version");
        test_invalid_and_missing();
        test_pipe_and_lifetime();
        test_duration_metadata();
        test_duration_at_eof();
        test_quiet_session();
        test_quiet_file_session();
        test_exit_result();
        test_stop();
        test_session_quota();
        std::cout << "mssv process session ABI tests: ok\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
