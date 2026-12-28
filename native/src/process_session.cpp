#include "mssv/process_session.h"
#include "mssv/linux_process_backend.h"

#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstring>
#include <fcntl.h>
#include <memory>
#include <new>
#include <string>
#include <sys/wait.h>
#include <sys/stat.h>
#include <utility>
#include <vector>

using namespace mssv::process;
using namespace std::chrono_literals;

namespace {
constexpr std::size_t max_argument_bytes = 64U * 1024U;
constexpr uint32_t max_argument_count = 256;
constexpr uint32_t max_stop_ms = 10000;
constexpr uint32_t default_session_limit = 32;
constexpr uint32_t max_session_limit = 256;
constexpr uint32_t quota_retry_ms = 250;

// A single atomic word serializes admission and reconfiguration. Low bits
// count outstanding reservations; high bits hold the configured ceiling.
std::atomic<uint64_t> quota_state{static_cast<uint64_t>(default_session_limit) << 32};

uint32_t count_of(const uint64_t state) noexcept { return static_cast<uint32_t>(state); }
uint32_t limit_of(const uint64_t state) noexcept { return static_cast<uint32_t>(state >> 32); }

class SessionSlot final {
public:
    SessionSlot() noexcept
    {
        auto state = quota_state.load(std::memory_order_relaxed);
        while (count_of(state) < limit_of(state)) {
            if (quota_state.compare_exchange_weak(state, state + 1)) {
                held_ = true;
                break;
            }
        }
    }
    SessionSlot(SessionSlot&& other) noexcept : held_(std::exchange(other.held_, false)) {}
    SessionSlot(const SessionSlot&) = delete;
    SessionSlot& operator=(const SessionSlot&) = delete;
    ~SessionSlot() { release(); }
    [[nodiscard]] bool held() const noexcept { return held_; }
    void release() noexcept
    {
        if (std::exchange(held_, false)) { quota_state.fetch_sub(1); }
    }
    // Unknown cleanup must not create additional capacity. Retain the
    // reservation until process restart rather than falsely reporting safety.
    void abandon() noexcept { held_ = false; }
private:
    bool held_{false};
};

SpawnAdmissionGate& session_gate()
{
    static SpawnAdmissionGate gate;
    return gate;
}

int32_t map_status(const StartStatus status)
{
    switch (status) {
    case StartStatus::started: return MSSV_SESSION_STARTED;
    case StartStatus::admission_denied: return MSSV_SESSION_ADMISSION_DENIED;
    case StartStatus::resource_exhaustion: return MSSV_SESSION_RESOURCE_EXHAUSTION;
    case StartStatus::missing_executable: return MSSV_SESSION_MISSING_EXECUTABLE;
    case StartStatus::spawn_failed: return MSSV_SESSION_SPAWN_FAILED;
    }
    return MSSV_SESSION_SPAWN_FAILED;
}

void set_error(int32_t* out, const int32_t error)
{
    if (out != nullptr) { *out = error; }
}

bool append_argument(const char* value, std::size_t& remaining, std::string& out)
{
    if (value == nullptr || remaining == 0) { return false; }
    const auto length = strnlen(value, remaining);
    if (length == remaining) { return false; }
    // Independent range construction avoids newer alias-aware replace ABI.
    out = std::string(value, length);
    remaining -= length + 1;
    return true;
}
} // namespace

struct mssv_process_session {
    explicit mssv_process_session(ProcessSpec spec, SessionSlot&& reservation)
        : slot(std::move(reservation)), backend(std::move(spec)), supervisor(backend, session_gate(), true) {}

    ~mssv_process_session()
    {
        if (!finished && backend.tracked_child_count() != 0) { slot.abandon(); }
    }

    SessionSlot slot;
    LinuxProcessBackend backend;
    ProcessSupervisor supervisor;
    ChildId child{0};
    bool finished{false};
    std::int64_t duration_ms{-1};
    int32_t exit_kind{MSSV_SESSION_EXIT_UNKNOWN};
    int32_t exit_value{0};
    std::optional<std::chrono::steady_clock::time_point> group_exit_at;

    void refresh_duration() noexcept
    {
        if (const auto value = backend.stderr_duration_ms(child)) { duration_ms = *value; }
    }

    bool poll_exit()
    {
        if (finished) { return true; }
        if (backend.wait_for_exit(child, 0ms)) {
            // Give the stderr reader a bounded opportunity to drain after exit.
            // Never block a poll, and never wait indefinitely for an escaped
            // descendant that may still hold the pipe open.
            const auto now = std::chrono::steady_clock::now();
            if (!group_exit_at) { group_exit_at = now; }
            if (backend.stderr_drain_finished(child) || now - *group_exit_at >= 100ms) {
                refresh_duration();
                const auto status = backend.leader_wait_status(child);
                finished = backend.reap(child);
                if (finished) {
                    if (status && WIFEXITED(*status)) {
                        exit_kind = MSSV_SESSION_EXIT_CODE;
                        exit_value = WEXITSTATUS(*status);
                    } else if (status && WIFSIGNALED(*status)) {
                        exit_kind = MSSV_SESSION_EXIT_SIGNAL;
                        exit_value = WTERMSIG(*status);
                    }
                    slot.release();
                }
            }
        }
        return finished;
    }
};

extern "C" uint32_t mssv_session_abi_version(void)
{
    return MSSV_SESSION_ABI_VERSION;
}

extern "C" uint32_t mssv_session_active_count(void)
{
    return count_of(quota_state.load());
}

extern "C" int32_t mssv_session_configure_limit(const uint32_t limit)
{
    if (limit == 0 || limit > max_session_limit) { return EINVAL; }
    auto state = quota_state.load();
    while (count_of(state) == 0) {
        if (quota_state.compare_exchange_weak(state, static_cast<uint64_t>(limit) << 32)) {
            return 0;
        }
    }
    return EBUSY;
}

namespace {
int32_t open_session(
    const char* executable, const char* const* arguments, const uint32_t count,
    mssv_process_session** out, int32_t* native_error, uint32_t* retry_after_ms, bool quiet,
    int input_fd = -1, bool restricted_environment = false)
{
    if (out != nullptr) { *out = nullptr; }
    set_error(native_error, 0);
    if (retry_after_ms != nullptr) { *retry_after_ms = 0; }
    if (out == nullptr || executable == nullptr || executable[0] != '/'
        || count > max_argument_count || (count != 0 && arguments == nullptr)) {
        set_error(native_error, EINVAL);
        return MSSV_SESSION_INVALID_ARGUMENT;
    }
    try {
        ProcessSpec spec{};
        std::size_t remaining = max_argument_bytes;
        if (!append_argument(executable, remaining, spec.executable)) {
            set_error(native_error, EINVAL);
            return MSSV_SESSION_INVALID_ARGUMENT;
        }
        spec.arguments.reserve(count);
        for (uint32_t index = 0; index < count; ++index) {
            std::string value;
            if (!append_argument(arguments[index], remaining, value)) {
                set_error(native_error, EINVAL);
                return MSSV_SESSION_INVALID_ARGUMENT;
            }
            spec.arguments.push_back(std::move(value));
        }
        // Only a structured duration can leave the stderr capture.
        if (!quiet) { spec.stderr_capture = StderrCaptureOptions{4096, {}, true}; }
        spec.discard_stderr = quiet;
        spec.redirect_stdin = input_fd < 0 && !restricted_environment;
        spec.input_fd = input_fd;
        spec.redirect_stdout = true;
        spec.restricted_environment = restricted_environment;
        SessionSlot reservation;
        if (!reservation.held()) {
            if (retry_after_ms != nullptr) { *retry_after_ms = quota_retry_ms; }
            return MSSV_SESSION_ADMISSION_DENIED;
        }
        auto session = std::make_unique<mssv_process_session>(std::move(spec), std::move(reservation));
        const auto result = session->supervisor.start();
        set_error(native_error, result.native_error);
        if (retry_after_ms != nullptr) {
            *retry_after_ms = static_cast<uint32_t>(result.retry_after.count());
        }
        if (result.status != StartStatus::started) {
            return map_status(result.status);
        }
        session->child = result.child_id;
        *out = session.release();
        return MSSV_SESSION_STARTED;
    } catch (const std::bad_alloc&) {
        set_error(native_error, ENOMEM);
        return MSSV_SESSION_SPAWN_FAILED;
    } catch (...) {
        set_error(native_error, EIO);
        return MSSV_SESSION_SPAWN_FAILED;
    }
}
} // namespace

extern "C" int32_t mssv_session_open(
    const char* executable, const char* const* arguments, const uint32_t count,
    mssv_process_session** out, int32_t* native_error, uint32_t* retry_after_ms)
{
    return open_session(executable, arguments, count, out, native_error, retry_after_ms, false);
}

extern "C" int32_t mssv_session_open_quiet(
    const char* executable, const char* const* arguments, const uint32_t count,
    mssv_process_session** out, int32_t* native_error, uint32_t* retry_after_ms)
{
    return open_session(executable, arguments, count, out, native_error, retry_after_ms, true);
}

extern "C" int32_t mssv_session_open_quiet_restricted(
    const char* executable, const char* const* arguments, const uint32_t count,
    mssv_process_session** out, int32_t* native_error, uint32_t* retry_after_ms)
{
    return open_session(executable, arguments, count, out, native_error, retry_after_ms, true, -1, true);
}

extern "C" int32_t mssv_session_open_quiet_file(
    const char* executable, const char* const* arguments, const uint32_t count, int input_fd,
    mssv_process_session** out, int32_t* native_error, uint32_t* retry_after_ms)
{
    const int flags = input_fd >= 3 ? fcntl(input_fd, F_GETFL) : -1;
    const int fd_flags = flags >= 0 ? fcntl(input_fd, F_GETFD) : -1;
    struct stat status{};
    if (flags < 0 || (flags & (O_ACCMODE | O_PATH)) != O_RDONLY || fd_flags < 0 ||
        !(fd_flags & FD_CLOEXEC) || fstat(input_fd, &status) != 0 || !S_ISREG(status.st_mode)) {
        if (out != nullptr) { *out = nullptr; }
        set_error(native_error, EINVAL);
        if (retry_after_ms != nullptr) { *retry_after_ms = 0; }
        return MSSV_SESSION_INVALID_ARGUMENT;
    }
    return open_session(executable, arguments, count, out, native_error, retry_after_ms, true, input_fd);
}

extern "C" int32_t mssv_session_take_stdin(mssv_process_session* session)
{
    return session == nullptr || session->finished ? -1 : session->backend.take_stdin_fd(session->child);
}

extern "C" int32_t mssv_session_take_stdout(mssv_process_session* session)
{
    return session == nullptr || session->finished ? -1 : session->backend.take_stdout_fd(session->child);
}

extern "C" int32_t mssv_session_poll_exit(mssv_process_session* session)
{
    if (session == nullptr) { return -1; }
    try { return session->poll_exit() ? 1 : 0; }
    catch (...) { return -1; }
}

extern "C" int32_t mssv_session_exit_result(
    mssv_process_session* session, int32_t* kind, int32_t* value)
{
    if (kind != nullptr) { *kind = MSSV_SESSION_EXIT_UNKNOWN; }
    if (value != nullptr) { *value = 0; }
    if (session == nullptr || kind == nullptr || value == nullptr || kind == value) { return -1; }
    if (!session->finished || session->exit_kind == MSSV_SESSION_EXIT_UNKNOWN) { return 0; }
    *kind = session->exit_kind;
    *value = session->exit_value;
    return 1;
}

extern "C" int32_t mssv_session_duration_ms(mssv_process_session* session, int64_t* out)
{
    if (out != nullptr) { *out = -1; }
    if (session == nullptr || out == nullptr) { return -1; }
    session->refresh_duration();
    *out = session->duration_ms;
    return *out >= 0 ? 1 : 0;
}

extern "C" int32_t mssv_session_stop(
    mssv_process_session* session, const uint32_t grace_ms, const uint32_t kill_ms)
{
    if (session == nullptr || grace_ms > max_stop_ms || kill_ms > max_stop_ms) {
        return EINVAL;
    }
    try {
        if (session->poll_exit()) { return 0; }
        session->refresh_duration();
        const auto stop = session->supervisor.stop(
            session->child, StopCause::cancellation,
            std::chrono::milliseconds{grace_ms}, std::chrono::milliseconds{kill_ms});
        // The Linux backend's reap succeeds only after leader and group are gone.
        // It can win a race with the preceding wait deadline; never signal an
        // already finalized group again merely because exit_observed was false.
        session->finished = stop.reaped;
        if (session->finished) {
            session->exit_kind = MSSV_SESSION_EXIT_CANCELLED;
            session->exit_value = 0;
            session->slot.release();
        }
        return session->finished ? 0 : ETIMEDOUT;
    } catch (...) {
        return EIO;
    }
}

extern "C" void mssv_session_destroy(mssv_process_session* session)
{
    if (session != nullptr) {
        (void)mssv_session_stop(session, 100, 1000);
        delete session;
    }
}
