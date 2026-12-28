#include "mssv/linux_process_backend.h"

#if !defined(__linux__)
#error "LinuxProcessBackend is only supported on Linux"
#endif

#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstring>
#include <stdexcept>
#include <fcntl.h>
#include <limits>
#include <mutex>
#include <new>
#include <poll.h>
#include <spawn.h>
#include <string_view>
#include <system_error>
#include <sys/types.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>
#include <utility>
#include <vector>

extern char** environ;

namespace mssv::process {
namespace {

constexpr auto wait_poll_interval = std::chrono::milliseconds{5};
constexpr auto stderr_poll_interval = std::chrono::milliseconds{20};
constexpr std::string_view redaction_marker = "[redacted]";

bool contains_embedded_null(const std::string& value) noexcept
{
    return value.find('\0') != std::string::npos;
}

bool process_group_absent(const pid_t process_group) noexcept
{
    errno = 0;
    if (kill(-process_group, 0) == 0) {
        return false;
    }
    return errno == ESRCH;
}

bool promote_descriptor_above_standard_streams(int& descriptor) noexcept
{
    if (descriptor > STDERR_FILENO) {
        return true;
    }

    const auto promoted = fcntl(descriptor, F_DUPFD_CLOEXEC, STDERR_FILENO + 1);
    if (promoted < 0) {
        return false;
    }

    (void)close(descriptor);
    descriptor = promoted;
    return true;
}

// Own both pipe endpoints until spawn succeeds and the caller takes its end.
class RedirectPipe final {
public:
    ~RedirectPipe() { close_end(0); close_end(1); }
    RedirectPipe() = default;
    RedirectPipe(const RedirectPipe&) = delete;
    RedirectPipe& operator=(const RedirectPipe&) = delete;

    [[nodiscard]] int create() noexcept
    {
        if (pipe2(fds_, O_CLOEXEC) != 0) {
            return errno;
        }
        if (!promote_descriptor_above_standard_streams(fds_[0])
            || !promote_descriptor_above_standard_streams(fds_[1])) {
            return errno != 0 ? errno : EMFILE;
        }
        return 0;
    }

    [[nodiscard]] int add_actions(posix_spawn_file_actions_t& actions,
        const int child_end, const int target) const noexcept
    {
        int error = posix_spawn_file_actions_adddup2(&actions, fds_[child_end], target);
        if (error == 0) {
            error = posix_spawn_file_actions_addclose(&actions, fds_[0]);
        }
        if (error == 0) {
            error = posix_spawn_file_actions_addclose(&actions, fds_[1]);
        }
        return error;
    }

    void close_end(const int index) noexcept
    {
        const int fd = take(index);
        if (fd >= 0) {
            (void)close(fd);
        }
    }

    [[nodiscard]] int take(const int index) noexcept
    {
        return std::exchange(fds_[index], -1);
    }

private:
    int fds_[2]{-1, -1};
};

void remove_partial_redaction_suffix(
    std::string& text,
    const std::vector<std::string>& literals)
{
    for (const auto& literal : literals) {
        if (literal.empty() || text.empty()) {
            continue;
        }

        const auto maximum = std::min(text.size(), literal.size() - 1);
        for (std::size_t length = maximum; length > 0; --length) {
            if (text.compare(text.size() - length, length, literal, 0, length) == 0) {
                text.erase(text.size() - length);
                break;
            }
        }
    }
}

std::string redact_text(
    std::string text,
    const std::vector<std::string>& literals,
    const bool truncated,
    const std::size_t max_bytes)
{
    if (truncated) {
        remove_partial_redaction_suffix(text, literals);
    }

    for (const auto& literal : literals) {
        if (literal.empty()) {
            continue;
        }

        std::size_t position{0};
        while ((position = text.find(literal, position)) != std::string::npos) {
            // The marker is static and the literal is separate from text.
            // Avoid GCC 15's newer alias-aware std::string replacement ABI
            // while preserving the previous redaction and truncation rules.
            const auto old_size=text.size();
            const auto tail=old_size-position-literal.size();
            const auto base=old_size-literal.size();
            if(redaction_marker.size()>text.max_size()-base)
                throw std::length_error("redaction size");
            const auto new_size=base+redaction_marker.size();
            if(new_size>old_size)text.resize(new_size);
            std::memmove(text.data()+position+redaction_marker.size(),
                text.data()+position+literal.size(),tail);
            std::memcpy(text.data()+position,redaction_marker.data(),redaction_marker.size());
            if(new_size<old_size)text.resize(new_size);
            position += redaction_marker.size();
        }
    }

    if (text.size() > max_bytes) {
        text.resize(max_bytes);
    }
    return text;
}

// Only a numeric duration is exported to the session ABI. Never export raw
// stderr: FFmpeg may include credentials in a URL or arbitrary input metadata.
class FfmpegDurationObserver final {
public:
    void consume(const char* data, const std::size_t size) noexcept
    {
        if (duration_.load(std::memory_order_relaxed) >= 0) { return; }
        for (std::size_t i = 0; i < size; ++i) {
            const char ch = data[i];
            if (ch == '\n' || ch == '\r') {
                finish_line();
                if (duration_.load(std::memory_order_relaxed) >= 0) { return; }
            } else if (length_ < prefix_.size()) {
                prefix_[length_++] = ch;
            }
        }
    }

    void finish_line() noexcept
    {
        const auto value = parse(std::string_view(prefix_.data(), length_));
        length_ = 0;
        if (value >= 0 && duration_.load(std::memory_order_relaxed) < 0) {
            duration_.store(value, std::memory_order_release);
        }
    }

    [[nodiscard]] std::optional<std::int64_t> value() const noexcept
    {
        const auto value = duration_.load(std::memory_order_acquire);
        return value < 0 ? std::nullopt : std::optional<std::int64_t>{value};
    }

private:
    static bool digit(const char ch) noexcept { return ch >= '0' && ch <= '9'; }
    static std::int64_t parse(std::string_view text) noexcept
    {
        while (!text.empty() && (text.front() == ' ' || text.front() == '\t')) {
            text.remove_prefix(1);
        }
        constexpr std::string_view label = "Duration: ";
        if (!text.starts_with(label)) { return -1; }
        text.remove_prefix(label.size());
        std::int64_t hours = 0;
        std::size_t n = 0;
        while (n < text.size() && digit(text[n])) {
            hours = hours * 10 + (text[n++] - '0');
            if (hours > 999999 || n > 6) { return -1; }
        }
        if (n == 0) { return -1; }
        text.remove_prefix(n);
        if (text.size() < 9 || text[0] != ':' || text[3] != ':' || text[6] != '.'
            || !digit(text[1]) || !digit(text[2]) || !digit(text[4])
            || !digit(text[5]) || !digit(text[7]) || !digit(text[8])) { return -1; }
        if (text.size() > 9 && text[9] != ',' && text[9] != ' ' && text[9] != '\t') {
            return -1;
        }
        const int minutes = (text[1] - '0') * 10 + text[2] - '0';
        const int seconds = (text[4] - '0') * 10 + text[5] - '0';
        const int centiseconds = (text[7] - '0') * 10 + text[8] - '0';
        if (minutes > 59 || seconds > 59) { return -1; }
        return ((hours * 60 + minutes) * 60 + seconds) * 1000 + centiseconds * 10;
    }

    std::array<char, 96> prefix_{};
    std::size_t length_{0};
    std::atomic<std::int64_t> duration_{-1};
};

class StderrCapture final {
public:
    static std::unique_ptr<StderrCapture> create(
        const StderrCaptureOptions& options,
        int& native_error)
    {
        native_error = 0;
        if (options.max_bytes == 0 || options.max_bytes > max_stderr_capture_bytes) {
            native_error = EINVAL;
            return nullptr;
        }
        if (options.redact_literals.size() > max_stderr_redaction_literals) {
            native_error = EINVAL;
            return nullptr;
        }

        for (const auto& literal : options.redact_literals) {
            if (literal.size() > max_stderr_redaction_literal_bytes) {
                native_error = EINVAL;
                return nullptr;
            }
        }

        int descriptors[2]{-1, -1};
        if (pipe2(descriptors, O_CLOEXEC) != 0) {
            native_error = errno;
            return nullptr;
        }

        if (!promote_descriptor_above_standard_streams(descriptors[0])
            || !promote_descriptor_above_standard_streams(descriptors[1])) {
            native_error = errno != 0 ? errno : EMFILE;
            (void)close(descriptors[0]);
            (void)close(descriptors[1]);
            return nullptr;
        }

        std::unique_ptr<StderrCapture> capture;
        try {
            capture = std::unique_ptr<StderrCapture>(new StderrCapture(
                options.max_bytes,
                options.redact_literals,
                options.observe_ffmpeg_duration,
                descriptors[0],
                descriptors[1]));
            capture->buffer_.reserve(options.max_bytes);
            capture->reader_ = std::thread([capture_ptr = capture.get()] {
                capture_ptr->drain();
            });
        } catch (const std::bad_alloc&) {
            if (capture != nullptr) {
                capture.reset();
            } else {
                (void)close(descriptors[0]);
                (void)close(descriptors[1]);
            }
            native_error = ENOMEM;
            return nullptr;
        } catch (const std::system_error& error) {
            if (capture != nullptr) {
                capture.reset();
            } else {
                (void)close(descriptors[0]);
                (void)close(descriptors[1]);
            }
            native_error = error.code().value() != 0 ? error.code().value() : EAGAIN;
            return nullptr;
        }

        return capture;
    }

    ~StderrCapture()
    {
        close_parent_write();
        stop_.store(true, std::memory_order_relaxed);
        if (reader_.joinable()) {
            reader_.join();
        }
        if (read_fd_ >= 0) {
            (void)close(read_fd_);
        }
    }

    [[nodiscard]] int read_fd() const noexcept
    {
        return read_fd_;
    }

    [[nodiscard]] int write_fd() const noexcept
    {
        return write_fd_;
    }

    void close_parent_write() noexcept
    {
        if (write_fd_ >= 0) {
            (void)close(write_fd_);
            write_fd_ = -1;
        }
    }

    [[nodiscard]] StderrSnapshot snapshot() const
    {
        std::string raw;
        bool truncated{false};
        {
            std::lock_guard lock(mutex_);
            raw = buffer_;
            truncated = truncated_;
        }

        auto redacted = redact_text(
            std::move(raw),
            redact_literals_,
            truncated,
            max_bytes_);

        return {
            std::move(redacted),
            truncated,
            complete_.load(std::memory_order_relaxed),
        };
    }

    [[nodiscard]] std::optional<std::int64_t> duration_ms() const noexcept
    {
        return duration_.value();
    }

    [[nodiscard]] bool drain_finished() const noexcept
    {
        return drain_finished_.load(std::memory_order_acquire);
    }

private:
    StderrCapture(
        const std::size_t max_bytes,
        std::vector<std::string> redact_literals,
        const bool observe_duration,
        const int read_fd,
        const int write_fd)
        : max_bytes_(max_bytes),
          redact_literals_(std::move(redact_literals)),
          observe_duration_(observe_duration),
          read_fd_(read_fd),
          write_fd_(write_fd)
    {
    }

    void drain() noexcept
    {
        struct DrainDone {
            std::atomic<bool>& flag;
            ~DrainDone() { flag.store(true, std::memory_order_release); }
        } done{drain_finished_};
        std::array<char, 4096> chunk{};
        while (!stop_.load(std::memory_order_relaxed)) {
            pollfd descriptor{};
            descriptor.fd = read_fd_;
            descriptor.events = POLLIN | POLLHUP;

            const auto poll_result = poll(
                &descriptor,
                1,
                static_cast<int>(stderr_poll_interval.count()));
            if (poll_result < 0) {
                if (errno == EINTR) {
                    continue;
                }
                break;
            }
            if (poll_result == 0) {
                continue;
            }

            if ((descriptor.revents & (POLLIN | POLLHUP)) != 0) {
                const auto bytes_read = read(read_fd_, chunk.data(), chunk.size());
                if (bytes_read > 0) {
                    if (observe_duration_) {
                        duration_.consume(chunk.data(), static_cast<std::size_t>(bytes_read));
                    }
                    append(chunk.data(), static_cast<std::size_t>(bytes_read));
                    continue;
                }
                if (bytes_read == 0) {
                    if (observe_duration_) { duration_.finish_line(); }
                    complete_.store(true, std::memory_order_relaxed);
                    return;
                }
                if (errno == EINTR) {
                    continue;
                }
                break;
            }

            if ((descriptor.revents & (POLLERR | POLLNVAL)) != 0) {
                break;
            }
        }
    }

    void append(const char* data, const std::size_t size) noexcept
    {
        std::lock_guard lock(mutex_);
        if (buffer_.size() >= max_bytes_) {
            truncated_ = true;
            return;
        }

        const auto remaining = max_bytes_ - buffer_.size();
        const auto accepted = std::min(remaining, size);
        try {
            // data belongs to the pipe-reader's separate stack buffer.
            const auto previous=buffer_.size();
            buffer_.resize(previous+accepted);
            if(accepted)std::memcpy(buffer_.data()+previous,data,accepted);
        } catch (...) {
            truncated_ = true;
            return;
        }
        if (accepted < size) {
            truncated_ = true;
        }
    }

    std::size_t max_bytes_;
    std::vector<std::string> redact_literals_;
    bool observe_duration_;
    FfmpegDurationObserver duration_;
    std::atomic<bool> drain_finished_{false};
    int read_fd_{-1};
    int write_fd_{-1};
    mutable std::mutex mutex_;
    std::string buffer_;
    bool truncated_{false};
    std::atomic<bool> stop_{false};
    std::atomic<bool> complete_{false};
    std::thread reader_;
};

} // namespace

struct LinuxProcessBackend::TrackedChild {
    ChildId child_id{0};
    bool leader_reaped{false};
    std::optional<int> leader_status;
    std::unique_ptr<StderrCapture> stderr_capture;
    RedirectPipe stdin_pipe;
    RedirectPipe stdout_pipe;
};

LinuxProcessBackend::LinuxProcessBackend(ProcessSpec spec)
    : spec_(std::move(spec))
{
}

LinuxProcessBackend::~LinuxProcessBackend()
{
    cleanup_tracked_children();
}

SpawnAttempt LinuxProcessBackend::spawn()
{
#ifndef MSSV_HAVE_RESTRICTED_SPAWN
    if (spec_.restricted_environment) { return {false, 0, ENOTSUP}; }
#endif
    if (spec_.executable.empty() || contains_embedded_null(spec_.executable)) {
        return {false, 0, ENOENT};
    }

    for (const auto& argument : spec_.arguments) {
        if (contains_embedded_null(argument)) {
            return {false, 0, EINVAL};
        }
    }

    try {
        tracked_children_.reserve(tracked_children_.size() + 1);
    } catch (const std::bad_alloc&) {
        return {false, 0, ENOMEM};
    }

    std::unique_ptr<StderrCapture> stderr_capture;
    if (spec_.stderr_capture.has_value()) {
        int capture_error{0};
        stderr_capture = StderrCapture::create(*spec_.stderr_capture, capture_error);
        if (stderr_capture == nullptr) {
            return {false, 0, capture_error != 0 ? capture_error : EIO};
        }
    }

    std::unique_ptr<TrackedChild> tracked_child;
    try {
        tracked_child = std::make_unique<TrackedChild>();
    } catch (const std::bad_alloc&) {
        return {false, 0, ENOMEM};
    }
    tracked_child->stderr_capture = std::move(stderr_capture);
    if (spec_.redirect_stdin) {
        const int error = tracked_child->stdin_pipe.create();
        if (error != 0) { return {false, 0, error}; }
    }
    if (spec_.redirect_stdout) {
        const int error = tracked_child->stdout_pipe.create();
        if (error != 0) { return {false, 0, error}; }
    }

    std::vector<std::string> command;
    std::vector<char*> argv;
    // Per-spawn storage avoids reading or modifying the daemon's process-wide
    // environment from a worker. No proxy, loader or Python path inheritance.
    std::vector<std::string> environment;
    std::vector<char*> envp;
    try {
        command.reserve(spec_.arguments.size() + 1);
        command.push_back(spec_.executable);
        command.insert(command.end(), spec_.arguments.begin(), spec_.arguments.end());

        argv.reserve(command.size() + 1);
        for (auto& element : command) {
            argv.push_back(element.data());
        }
        argv.push_back(nullptr);
        if (spec_.restricted_environment) {
            environment = {"PATH=/usr/bin:/bin", "HOME=/nonexistent", "LANG=C.UTF-8",
                "LC_ALL=C.UTF-8", "XDG_CONFIG_HOME=/nonexistent", "XDG_CACHE_HOME=/nonexistent",
                "XDG_DATA_HOME=/nonexistent", "PYTHONNOUSERSITE=1", "PYTHONDONTWRITEBYTECODE=1",
                "PYTHONSAFEPATH=1"};
            envp.reserve(environment.size() + 1);
            for (auto& element : environment) { envp.push_back(element.data()); }
            envp.push_back(nullptr);
        }
    } catch (const std::bad_alloc&) {
        // Preserve the supervisor's admission bookkeeping on allocation failure.
        return {false, 0, ENOMEM};
    }

    posix_spawnattr_t attributes{};
    auto native_error = posix_spawnattr_init(&attributes);
    if (native_error != 0) {
        return {false, 0, native_error};
    }

    posix_spawn_file_actions_t file_actions{};
    bool file_actions_initialized{false};
    if (tracked_child->stderr_capture != nullptr || spec_.redirect_stdin || spec_.redirect_stdout ||
        spec_.discard_stderr || spec_.input_fd >= 0 || spec_.restricted_environment) {
        native_error = posix_spawn_file_actions_init(&file_actions);
        file_actions_initialized = native_error == 0;
    }
    if (tracked_child->stderr_capture != nullptr) {
        if (native_error == 0) {
            native_error = posix_spawn_file_actions_adddup2(
                &file_actions,
                tracked_child->stderr_capture->write_fd(),
                STDERR_FILENO);
        }
        if (native_error == 0) {
            native_error = posix_spawn_file_actions_addclose(
                &file_actions,
                tracked_child->stderr_capture->read_fd());
        }
        if (native_error == 0) {
            native_error = posix_spawn_file_actions_addclose(
                &file_actions,
                tracked_child->stderr_capture->write_fd());
        }
    } else if (native_error == 0 && spec_.discard_stderr) {
        native_error = posix_spawn_file_actions_addopen(&file_actions, STDERR_FILENO,
            "/dev/null", O_WRONLY, 0);
    }

    if (native_error == 0 && spec_.input_fd >= 0) {
        native_error = posix_spawn_file_actions_adddup2(&file_actions, spec_.input_fd, STDIN_FILENO);
    } else if (native_error == 0 && spec_.redirect_stdin) {
        native_error = tracked_child->stdin_pipe.add_actions(file_actions, 0, STDIN_FILENO);
    }
    if (native_error == 0 && spec_.redirect_stdout) {
        native_error = tracked_child->stdout_pipe.add_actions(file_actions, 1, STDOUT_FILENO);
    }

    if (native_error == 0 && spec_.restricted_environment) {
#ifdef MSSV_HAVE_RESTRICTED_SPAWN
        native_error = posix_spawn_file_actions_addopen(&file_actions, STDIN_FILENO, "/dev/null", O_RDONLY, 0);
        if (native_error == 0) {
            native_error = posix_spawn_file_actions_addchdir_np(&file_actions, "/");
        }
        // Requires glibc >= 2.34 (Debian 12 baseline). The operation is in the
        // child, after stdio duplication, so concurrent opens in the daemon
        // cannot escape a parent-side descriptor enumeration.
        if (native_error == 0) {
            native_error = posix_spawn_file_actions_addclosefrom_np(&file_actions, STDERR_FILENO + 1);
        }
#endif
    }

    short spawn_flags = POSIX_SPAWN_SETPGROUP;
    if (native_error == 0 && spec_.restricted_environment) {
        sigset_t empty{}, defaults{};
        if (sigemptyset(&empty) != 0 || sigemptyset(&defaults) != 0 ||
            sigaddset(&defaults, SIGPIPE) != 0 || sigaddset(&defaults, SIGTERM) != 0 ||
            sigaddset(&defaults, SIGINT) != 0 || sigaddset(&defaults, SIGHUP) != 0 ||
            sigaddset(&defaults, SIGQUIT) != 0) {
            native_error = errno;
        } else {
            native_error = posix_spawnattr_setsigmask(&attributes, &empty);
            if (native_error == 0) {
                native_error = posix_spawnattr_setsigdefault(&attributes, &defaults);
            }
            spawn_flags |= POSIX_SPAWN_SETSIGMASK | POSIX_SPAWN_SETSIGDEF;
        }
    }
    if (native_error == 0) {
        native_error = posix_spawnattr_setflags(&attributes, spawn_flags);
    }
    if (native_error == 0) {
        native_error = posix_spawnattr_setpgroup(&attributes, 0);
    }

    pid_t process_id{-1};
    if (native_error == 0) {
        native_error = posix_spawn(
            &process_id,
            spec_.executable.c_str(),
            file_actions_initialized ? &file_actions : nullptr,
            &attributes,
            argv.data(),
            spec_.restricted_environment ? envp.data() : environ);
    }

    if (file_actions_initialized) {
        (void)posix_spawn_file_actions_destroy(&file_actions);
    }
    (void)posix_spawnattr_destroy(&attributes);

    if (tracked_child->stderr_capture != nullptr) {
        tracked_child->stderr_capture->close_parent_write();
    }

    // Parent must never retain the child-side endpoints (otherwise EOF can hang).
    tracked_child->stdin_pipe.close_end(0);
    tracked_child->stdout_pipe.close_end(1);

    if (native_error != 0 || process_id <= 0) {
        return {false, 0, native_error != 0 ? native_error : ECHILD};
    }

    const auto child_id = static_cast<ChildId>(process_id);
    tracked_child->child_id = child_id;
    tracked_children_.push_back(std::move(tracked_child));
    return {true, child_id, 0};
}

bool LinuxProcessBackend::request_terminate(const ChildId child_id)
{
    return signal_process_group(child_id, SIGTERM);
}

bool LinuxProcessBackend::wait_for_exit(
    const ChildId child_id,
    const std::chrono::milliseconds timeout)
{
    auto* tracked = find_tracked(child_id);
    if (tracked == nullptr
        || child_id == 0
        || child_id > static_cast<ChildId>(std::numeric_limits<pid_t>::max())) {
        return false;
    }

    const auto process_id = static_cast<pid_t>(child_id);
    const auto bounded_timeout = timeout < std::chrono::milliseconds::zero()
        ? std::chrono::milliseconds::zero()
        : timeout;
    const auto deadline = std::chrono::steady_clock::now() + bounded_timeout;

    while (true) {
        if (!tracked->leader_reaped) {
            int status{0};
            const auto wait_result = waitpid(process_id, &status, WNOHANG);
            if (wait_result == process_id) {
                tracked->leader_status = status;
                tracked->leader_reaped = true;
            } else if (wait_result < 0) {
                if (errno == EINTR) {
                    continue;
                }
                return false;
            }
        }

        if (tracked->leader_reaped && process_group_absent(process_id)) {
            return true;
        }

        const auto now = std::chrono::steady_clock::now();
        if (now >= deadline) {
            return false;
        }

        const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now);
        std::this_thread::sleep_for(remaining < wait_poll_interval ? remaining : wait_poll_interval);
    }
}

bool LinuxProcessBackend::force_kill(const ChildId child_id)
{
    return signal_process_group(child_id, SIGKILL);
}

bool LinuxProcessBackend::reap(const ChildId child_id)
{
    const auto tracked = std::find_if(
        tracked_children_.begin(),
        tracked_children_.end(),
        [child_id](const auto& child) { return child->child_id == child_id; });
    if (tracked == tracked_children_.end()
        || child_id == 0
        || child_id > static_cast<ChildId>(std::numeric_limits<pid_t>::max())) {
        return false;
    }

    const auto process_id = static_cast<pid_t>(child_id);
    if (!(*tracked)->leader_reaped) {
        int status{0};
        while (true) {
            const auto wait_result = waitpid(process_id, &status, WNOHANG);
            if (wait_result == process_id) {
                (*tracked)->leader_status = status;
                (*tracked)->leader_reaped = true;
                break;
            }
            if (wait_result == 0) {
                return false;
            }
            if (wait_result < 0 && errno == EINTR) {
                continue;
            }
            return false;
        }
    }

    if (!process_group_absent(process_id)) {
        return false;
    }

    tracked_children_.erase(tracked);
    return true;
}

int LinuxProcessBackend::take_stdin_fd(const ChildId child_id) noexcept
{
    auto* tracked = find_tracked(child_id);
    return tracked == nullptr ? -1 : tracked->stdin_pipe.take(1);
}

int LinuxProcessBackend::take_stdout_fd(const ChildId child_id) noexcept
{
    auto* tracked = find_tracked(child_id);
    return tracked == nullptr ? -1 : tracked->stdout_pipe.take(0);
}

std::size_t LinuxProcessBackend::tracked_child_count() const noexcept
{
    return tracked_children_.size();
}

std::optional<StderrSnapshot> LinuxProcessBackend::stderr_snapshot(const ChildId child_id) const
{
    const auto* tracked = find_tracked(child_id);
    if (tracked == nullptr || tracked->stderr_capture == nullptr) {
        return std::nullopt;
    }
    return tracked->stderr_capture->snapshot();
}

std::optional<std::int64_t> LinuxProcessBackend::stderr_duration_ms(const ChildId child_id) const noexcept
{
    const auto* tracked = find_tracked(child_id);
    return tracked == nullptr || tracked->stderr_capture == nullptr
        ? std::nullopt : tracked->stderr_capture->duration_ms();
}

bool LinuxProcessBackend::stderr_drain_finished(const ChildId child_id) const noexcept
{
    const auto* tracked = find_tracked(child_id);
    return tracked == nullptr || tracked->stderr_capture == nullptr
        || tracked->stderr_capture->drain_finished();
}

std::optional<int> LinuxProcessBackend::leader_wait_status(const ChildId child_id) const noexcept
{
    const auto* tracked = find_tracked(child_id);
    return tracked == nullptr ? std::nullopt : tracked->leader_status;
}

LinuxProcessBackend::TrackedChild* LinuxProcessBackend::find_tracked(const ChildId child_id) noexcept
{
    const auto tracked = std::find_if(
        tracked_children_.begin(),
        tracked_children_.end(),
        [child_id](const auto& child) { return child->child_id == child_id; });
    return tracked == tracked_children_.end() ? nullptr : tracked->get();
}

const LinuxProcessBackend::TrackedChild* LinuxProcessBackend::find_tracked(
    const ChildId child_id) const noexcept
{
    const auto tracked = std::find_if(
        tracked_children_.begin(),
        tracked_children_.end(),
        [child_id](const auto& child) { return child->child_id == child_id; });
    return tracked == tracked_children_.end() ? nullptr : tracked->get();
}

bool LinuxProcessBackend::is_tracked(const ChildId child_id) const noexcept
{
    return find_tracked(child_id) != nullptr;
}

bool LinuxProcessBackend::signal_process_group(
    const ChildId child_id,
    const int signal_number) const noexcept
{
    if (!is_tracked(child_id)
        || child_id == 0
        || child_id > static_cast<ChildId>(std::numeric_limits<pid_t>::max())) {
        return false;
    }

    const auto process_id = static_cast<pid_t>(child_id);
    return kill(-process_id, signal_number) == 0;
}

void LinuxProcessBackend::cleanup_tracked_children() noexcept
{
    for (const auto& child : tracked_children_) {
        const auto child_id = child->child_id;
        if (child_id == 0 || child_id > static_cast<ChildId>(std::numeric_limits<pid_t>::max())) {
            continue;
        }
        const auto process_id = static_cast<pid_t>(child_id);
        (void)kill(-process_id, SIGKILL);
    }

    for (const auto& child : tracked_children_) {
        if (child->leader_reaped) {
            continue;
        }

        const auto child_id = child->child_id;
        if (child_id == 0 || child_id > static_cast<ChildId>(std::numeric_limits<pid_t>::max())) {
            continue;
        }
        const auto process_id = static_cast<pid_t>(child_id);
        int status{0};
        while (waitpid(process_id, &status, 0) < 0 && errno == EINTR) {
        }
    }

    tracked_children_.clear();
}

} // namespace mssv::process
