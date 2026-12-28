# MSSV native process-supervision contract

This directory begins Phase 1 of the MSSV native C++ migration. It is intentionally non-shipping: the production TS3AudioBot runtime still uses the managed implementation until explicit parity, failure-mode, Linux integration, observability, resource, canary, and rollback gates are satisfied.

## First seam

The first native seam covers process-start classification, admission policy, lifecycle observability, bounded diagnostic stderr, and a narrow child-process lifecycle contract. It includes a real Linux backend for integration testing, but it does not alter the shipping TS3AudioBot runtime and does not yet supervise production FFmpeg processes.

The managed reference behavior is `TS3AudioBot/Audio/FfmpegStartAdmissionGate.cs` plus the FFmpeg process-start classification in `TS3AudioBot/Audio/FfmpegProducer.cs`. Shared classification/admission expectations live in `conformance/process_supervision_v1.tsv` and are consumed by both managed and native tests.

The native contract currently requires:

- native error 2 remains the missing-executable category;
- Linux errno 11/EAGAIN is resource exhaustion, not a missing binary;
- unrelated native errors stay a separate category;
- before resource pressure, starts are admitted normally;
- the first resource-exhaustion failure opens a 250 ms cooldown;
- repeated resource failures use bounded exponential cooldown: 250 ms, 500 ms, 1 s, 2 s, 4 s, then 5 s maximum;
- after cooldown, only one half-open recovery probe is admitted;
- a successful process start resets the resource-pressure state;
- a non-resource failure releases the half-open probe but does not erase prior resource-pressure state;
- cancellation and timeout cleanup request termination first, wait for a bounded grace interval, escalate to force-kill if the owned process group is not quiescent, then finalize ownership;
- cleanup failure must remain visible and must never be reported as complete;
- Linux process creation uses direct argv execution rather than shell interpolation;
- every successfully spawned Linux child leads a dedicated process group owned by the backend;
- terminate and force-kill signals target the owned process group, not only the leader PID;
- leader exit alone is not sufficient for successful cleanup while descendants remain in the owned process group;
- backend destruction performs best-effort force cleanup of any still-tracked children and groups;
- injected backend failures must be testable without production credentials, customer data, mutable production state, or live FFmpeg children.

## Injectable lifecycle boundary

`ProcessBackend` is the narrow ownership boundary for the native seam. It exposes only spawn, terminate, bounded wait, force-kill, and reap/finalization operations. `ProcessSupervisor` composes that backend with the admission gate, error classifier, and an optional metrics sink.

`LinuxProcessBackend` is the first real backend. It uses `posix_spawn` with `POSIX_SPAWN_SETPGROUP`, inherits the current environment, and constructs argv directly. The Linux implementation treats `wait_for_exit` as a stronger ownership check: it opportunistically reaps the direct leader with `waitpid(..., WNOHANG)` once the leader exits, but does not report success until `kill(-pgid, 0)` confirms that the owned process group no longer exists. If a descendant survives the grace interval, `ProcessSupervisor` therefore escalates to process-group SIGKILL instead of falsely reporting graceful cleanup. `reap` finalizes tracked ownership only after both leader reaping and process-group quiescence are established.

Child tracking capacity and the tracked-child object are prepared before spawn so a successful child cannot become untracked because of a post-spawn container allocation.

## Lifecycle observability

`ProcessSupervisionMetrics` is a native, thread-safe in-memory metrics surface. The supervisor can update it without changing existing callers because the metrics sink is optional.

The current snapshot exposes active children, successful starts, admission-denied starts, total and categorized start failures, observed exits, successful forced-kill requests, and incomplete cleanup failures.

Counters use relaxed atomics because they are observability signals rather than synchronization primitives. Active-child decrement is saturating, so an unexpected finalization event cannot wrap the gauge below zero. An unfinalized child/group remains visible as active and incomplete cleanup increments the cleanup-failure counter.

## Bounded stderr diagnostics

`LinuxProcessBackend` can optionally capture child stderr for diagnostics. Capture is disabled unless `ProcessSpec::stderr_capture` is configured.

The diagnostic contract is deliberately fail-closed and bounded:

- capture uses a dedicated pipe and background drain thread, so storing only a small diagnostic prefix does not allow a noisy child to block after filling the pipe;
- exposed text is capped at the configured byte limit, with a hard implementation ceiling of 64 KiB per child;
- at most 32 explicit literal redaction values are accepted and each literal is capped at 4096 bytes;
- configured literals are replaced before any diagnostic snapshot is exposed;
- if truncation cuts through a configured secret literal, the matching partial suffix is removed rather than exposed;
- invalid capture bounds/configuration fail before the child is spawned;
- pipe descriptors are kept above stdin/stdout/stderr before `posix_spawn` file actions are installed, avoiding accidental standard-stream descriptor aliasing;
- the child receives only the pipe write end as stderr; the parent closes its write copy after spawn;
- raw captured text remains private to the backend and the public snapshot API returns only redacted text plus `truncated` and `complete` state.

This is diagnostic plumbing, not a general logging subsystem. No command-line arguments, environment values, credentials, or customer data are automatically emitted by this code.

## Controlled systemd/cgroup validation

CI includes a dedicated Ubuntu 24.04 systemd + cgroup v2 integration job. It starts the test fixture in a transient systemd service with `KillMode=control-group`, `SendSIGKILL=yes`, and a bounded stop timeout.

The fixture forks a descendant that calls `setsid()`, moves into its own process group/session, deliberately ignores SIGTERM, and records its PID. The test verifies that the descendant is no longer in the service leader's process group while `/proc/<pid>/cgroup` still places it in the transient service cgroup. `systemctl stop` must then remove the descendant and leave no processes in the unit cgroup. This demonstrates the service-envelope behavior required when process-group ownership alone cannot reach a descendant.

This controlled CI result is not a substitute for validating the eventual production unit definition and canary deployment. The production service must preserve equivalent cgroup ownership and stop policy before native supervision can become a default path.

## Synthetic FFmpeg integration and resource baseline

CI also runs the native backend against the real packaged FFmpeg executable using only local synthetic `lavfi` sine sources. No network input, customer media, production URLs, credentials, or private topology are used.

The FFmpeg lifecycle integration verifies:

- a short synthetic FFmpeg workload starts through `LinuxProcessBackend`, reaches natural completion within a bounded wait, and finalizes ownership cleanly;
- optional bounded stderr capture remains within its configured limit;
- a real-time synthetic FFmpeg workload can be cancelled through `ProcessSupervisor` and leaves no tracked process group, regardless of whether FFmpeg exits during the graceful interval or requires bounded force escalation.

A separate unsanitized hosted-runner baseline starts six real FFmpeg processes concurrently using throttled synthetic audio and samples Linux `/proc` data during the run. It reports aggregate CPU percentage over the measurement window, peak aggregate RSS, peak aggregate thread/task count, started/finalized child counts, and cleanup completeness. The job requires all children to start, all resource samples to be readable, all children to terminate within bounded waits, and all backend ownership to finalize.

The numerical CPU/RSS/thread values are informational baselines for that CI runner only. They are intentionally not hard pass/fail capacity thresholds because hosted runner hardware and FFmpeg builds vary. Production sizing and acceptance still require canary measurements on the actual service hosts.

## Safety boundary

The native library remains non-shipping. Nothing in this directory is linked into the shipping TS3AudioBot executable, and CI must not require production credentials, customer configuration, private topology, or mutable production data.

Passing the current Linux tests proves the lifecycle, diagnostic, controlled systemd/cgroup, and synthetic FFmpeg mechanics exercised by the fixtures; it does **not** yet prove actual production unit settings, representative customer-media behavior, long-running production playback, or safe canary rollback.

## Failure-injection coverage

Deterministic native tests cover Linux EAGAIN/resource exhaustion and admission cooldown, missing executable/native error 2, generic native spawn failure, graceful cancellation, timeout escalation, failed cleanup, failed terminate, and lifecycle metrics behavior.

## Linux integration coverage

Real Linux integration tests verify:

- a missing executable is surfaced as real `ENOENT` through the backend;
- a spawned child is the leader of its own process group and descendants inherit that group;
- graceful group termination leaves no tested orphan descendant behind;
- a leader that exits after SIGTERM does not make cleanup succeed while a descendant in the same process group deliberately ignores SIGTERM;
- such a stubborn descendant forces process-group SIGKILL escalation before cleanup can complete;
- a SIGTERM-ignoring leader is escalated to process-group SIGKILL;
- successful cleanup removes backend ownership and the process group disappears;
- a descendant that escapes into a new session/process group remains inside the transient systemd service cgroup and is removed by `KillMode=control-group` stop escalation;
- invalid stderr capture configuration fails before spawn;
- a fixture can emit more than the pipe capacity without deadlocking because stderr is continuously drained;
- exposed stderr stays within its configured bound and reports truncation;
- configured literal secrets are redacted even when emitted across separate writes;
- a secret prefix cut by the capture boundary is dropped rather than exposed;
- real FFmpeg can complete and cancel safely under the native ownership contract using non-sensitive synthetic sources;
- representative synthetic FFmpeg fan-out exposes measurable CPU/RSS/thread behavior and all children finalize without tracked leftovers.

The process-tree/stderr fixtures and synthetic FFmpeg workloads are test-only and contain no production data or credentials.

## Next acceptance work

Before this seam may become a default production path:

1. complete the managed/native selection boundary for a canary: the managed producer now has an internal process-session interface and pre-spawn selector, but a real stream-capable native adapter, compatibility tests, and explicit runtime opt-in are still required;
2. validate the actual production systemd/cgroup unit policy and rollback behavior during canary;
3. compare native and managed resource/lifecycle behavior on representative non-sensitive playback workloads before widening rollout.

## Experimental PCM pipe ownership

The non-shipping Linux backend optionally redirects stdin and stdout using CLOEXEC pipes with direct spawn file actions. Parent-only endpoints may be transferred once to a caller; unclaimed endpoints are closed by backend ownership. The caller must close transferred descriptors and define its own SIGPIPE/EPIPE and concurrent cancellation policy. The local FFmpeg integration now includes an exact stereo 48 kHz s16le stdin/stdout roundtrip and EOF/ownership checks. This is not yet a managed/native ABI or a runtime selection flag.

## Experimental session ABI v1

The Linux-only shared library `libmssv_process_session.so.1` exposes an opaque session handle, a fixed ABI version, explicit start status/errno/retry delay, one-time descriptor transfer, nonblocking owned-group exit polling, bounded stop requests and destruction. The API accepts only absolute executable paths and bounded argv arrays; it does not interpret shell strings. API calls for a session require external serialization. Callers must close transferred descriptors and explicitly handle SIGPIPE/EPIPE. A successful poll finalizes backend ownership; take descriptors before polling. Stop reports incomplete cleanup separately from destruction. No live stderr callback or production managed binding is shipped; stderr is drained but not exposed through v1. The underlying process-group cleanup still requires the separate cgroup acceptance gate for escaped descendants.

## Structured FFmpeg duration observation

The experimental session ABI exposes the first valid numeric `Duration: HH:MM:SS.cc` as milliseconds, independently of the bounded diagnostic capture. Parsing uses a fixed-size line prefix, supports fragmented writes and EOF without a newline, ignores N/A and malformed values, and never exposes raw stderr. Natural exit polling allows up to 100 ms for the stderr drain before finalizing ownership and retaining the observed duration; explicit cancellation remains best effort. The current managed consumer only uses duration; arbitrary stderr callbacks remain outside this ABI. This is not a production activation.

## Experimental session admission ceiling

The session ABI reserves a process-wide slot before spawn and enforces a default limit of 32. The limit can be configured from 1 to 256 only when no outstanding reservations exist. Concurrent admission and reconfiguration share an atomic state; an exhausted quota returns the existing admission-denied status with a 250 ms retry delay, independently of EAGAIN cooldown. Failed starts release reservations, confirmed reaps release them exactly once, and destruction with unconfirmed owned-group cleanup conservatively retains capacity until the hosting process restarts. The active count includes in-flight or quarantined reservations. These are experimental library defaults, not measured production capacity settings; no production consumer is enabled.
