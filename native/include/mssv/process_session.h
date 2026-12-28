#ifndef MSSV_PROCESS_SESSION_H
#define MSSV_PROCESS_SESSION_H

#include <stdint.h>

#if defined(__GNUC__)
#define MSSV_SESSION_API __attribute__((visibility("default")))
#else
#define MSSV_SESSION_API
#endif

#ifdef __cplusplus
extern "C" {
#endif

typedef struct mssv_process_session mssv_process_session;

enum mssv_session_start_status {
    MSSV_SESSION_STARTED = 0,
    MSSV_SESSION_ADMISSION_DENIED = 1,
    MSSV_SESSION_RESOURCE_EXHAUSTION = 2,
    MSSV_SESSION_MISSING_EXECUTABLE = 3,
    MSSV_SESSION_SPAWN_FAILED = 4,
    MSSV_SESSION_INVALID_ARGUMENT = 5
};

#define MSSV_SESSION_ABI_VERSION 1u

MSSV_SESSION_API uint32_t mssv_session_abi_version(void);

/* Process-wide session quota, default 32, configurable 1..256 only with
 * zero outstanding reservations. Return 0, EINVAL or EBUSY. Active count
 * includes in-flight starts and any quarantined unconfirmed cleanup.
 * Quota denial returns ADMISSION_DENIED and a bounded retry delay. */
MSSV_SESSION_API int32_t mssv_session_configure_limit(uint32_t limit);
MSSV_SESSION_API uint32_t mssv_session_active_count(void);

/* Linux experimental ABI. executable must be an absolute path, arguments
 * are NUL-terminated UTF-8 strings (excluding argv[0]), count <= 256.
 * The caller owns the returned session on success only. native_error and
 * retry_after_ms are always initialized when supplied.
 * No shell interpretation, automatic fallback, or process retry. */
MSSV_SESSION_API int32_t mssv_session_open(
    const char* executable, const char* const* arguments, uint32_t count,
    mssv_process_session** out, int32_t* native_error, uint32_t* retry_after_ms);

/* Same process and quota ownership, with stderr redirected to /dev/null.
 * No capture thread or duration diagnostics. Suitable for nonblocking EOF
 * polling where destroying a stderr reader could otherwise join a thread. */
MSSV_SESSION_API int32_t mssv_session_open_quiet(
    const char* executable, const char* const* arguments, uint32_t count,
    mssv_process_session** out, int32_t* native_error, uint32_t* retry_after_ms);

/* Quiet subprocess with a fixed environment, cwd /, stdin /dev/null and
 * no inherited descriptors above stderr. Intended for trusted external
 * adapters. Executable/dependency admission and OS egress isolation are
 * separate requirements. Existing session modes retain their environment. */
MSSV_SESSION_API int32_t mssv_session_open_quiet_restricted(
    const char* executable, const char* const* arguments, uint32_t count,
    mssv_process_session** out, int32_t* native_error, uint32_t* retry_after_ms);

/* Quiet session with an admitted read-only regular file on stdin. The
 * CLOEXEC descriptor must be >= 3 and remain open through this call.
 * Its current file offset is shared with the child. No stdin pipe is returned. */
MSSV_SESSION_API int32_t mssv_session_open_quiet_file(
    const char* executable, const char* const* arguments, uint32_t count, int input_fd,
    mssv_process_session** out, int32_t* native_error, uint32_t* retry_after_ms);

/* Transfer a blocking CLOEXEC descriptor once; -1 if unavailable.
 * The recipient closes it and handles SIGPIPE/EPIPE on writes.
 * Calls on one session must be externally serialized; fd I/O may be
 * performed separately by its owner. No API closes transferred fds. */
MSSV_SESSION_API int32_t mssv_session_take_stdin(mssv_process_session* session);
MSSV_SESSION_API int32_t mssv_session_take_stdout(mssv_process_session* session);

/* Return 1 only when the owned process group is quiescent and reaped,
 * 0 while not confirmed, -1 on invalid input/internal error. */
MSSV_SESSION_API int32_t mssv_session_poll_exit(mssv_process_session* session);

enum mssv_session_exit_kind {
    MSSV_SESSION_EXIT_UNKNOWN = 0,
    MSSV_SESSION_EXIT_CODE = 1,
    MSSV_SESSION_EXIT_SIGNAL = 2,
    MSSV_SESSION_EXIT_CANCELLED = 3
};
/* Additive ABI diagnostic, no polling or blocking. Return 1 only once
 * cleanup has completed and the result is known; 0 before finalization,
 * -1 for invalid arguments. On EXIT_CODE, value is the actual exit code;
 * on EXIT_SIGNAL, the signal number. Explicit stop before natural
 * finalization yields CANCELLED and value=0, not a fabricated exit code.
 * The result remains available until destroy. Both outputs are initialized. */
MSSV_SESSION_API int32_t mssv_session_exit_result(
    mssv_process_session* session, int32_t* kind, int32_t* value);

/* Return 1 with observed duration in milliseconds, 0 if unavailable, or
 * -1 for invalid arguments. Output initialized to -1 when unavailable.
 * First valid FFmpeg Duration line wins; no raw stderr is exported.
 * Natural exit retains the last observed value; cancellation is best effort. */
MSSV_SESSION_API int32_t mssv_session_duration_ms(mssv_process_session* session, int64_t* out);

/* Return 0 when cleanup is complete, otherwise a positive Linux errno.
 * Each timeout is limited to 10 seconds. Repeated stop after success is safe.
 * Destroy releases the handle; call stop first to observe cleanup outcome. */
MSSV_SESSION_API int32_t mssv_session_stop(
    mssv_process_session* session, uint32_t grace_ms, uint32_t kill_ms);
MSSV_SESSION_API void mssv_session_destroy(mssv_process_session* session);

#ifdef __cplusplus
}
#endif

#endif
