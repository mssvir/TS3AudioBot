# MSSV Native C++ Migration Roadmap

This file is the public, repository-resident roadmap for migrating the MSSV TS3AudioBot fork from the inherited C#/.NET implementation toward a native C++ runtime.

It intentionally contains no private deployment topology, customer configuration, credentials, access tokens, identities, or production-only values.

## End state

The preferred end state is a fully native C++ TS3AudioBot runtime for the feature set required by this fork, with no .NET runtime dependency.

Migration is compatibility-first and incremental. The current C# implementation remains the behavioral reference until each native seam passes automated conformance, failure-mode, resource, canary, and rollback gates. A flag-day rewrite is not an accepted migration strategy.

## Non-negotiable engineering rules

- Preserve the upstream OSL-3.0 license and attribution requirements.
- Keep source changes reviewable and bounded.
- Do not commit secrets, private topology, customer data, or deployment credentials.
- Every native replacement must have deterministic tests before it can replace the managed path.
- Prefer explicit ownership and RAII for processes, sockets, files, buffers, and cancellation state.
- Prefer C++20 or newer where supported by the selected production toolchain.
- Use sanitizer-enabled CI and reproducible Linux builds for native components.
- Language change alone is not success; acceptance requires equal or better correctness, reliability, observability, and resource behavior.

## Phase 0 — freeze the compatibility contract

Before replacing components, capture machine-verifiable behavior for the existing fork:

1. configuration parsing, defaults, upgrades, and required command/plugin behavior;
2. TeamSpeak connection, identity, reconnect/disconnect, and session semantics;
3. audio timing, buffering, Opus behavior, and FFmpeg/external-process behavior;
4. Web/control API requests, responses, authentication/session semantics, and error categories required by integrations;
5. lifecycle behavior for start, clean stop, restart, drain, and child-process cleanup;
6. stable health/status/error signals that can be compared across implementations.

Golden fixtures and conformance tests should live in this repository and be runnable against both the managed reference implementation and native replacements.

## Official upstream modernization bridge

Native migration and managed-runtime modernization are separate tracks.

At the 2026-10-16 recheck, official upstream `Splamy/TS3AudioBot` still has `develop` at `142e4e2fab19f75b8bd00068134992263b6f0c1c`. That reviewed snapshot is substantially ahead of upstream `master` and targets `net10.0`.

After the current reliability baseline is accepted, upstream `develop` should be evaluated before adopting unrelated third-party C# forks. A bounded compatibility branch may port this fork's required fixes and tests onto that upstream line so inherited legacy-runtime risk can be reduced while C++ work proceeds.

This is not a substitute for the current reliability patches: at the reviewed upstream `develop` snapshot, FFmpeg process-start handling still maps a generic `Win32Exception` to a missing-FFmpeg message and does not include this fork's Linux EAGAIN/resource-exhaustion admission behavior. Any move to upstream `develop` therefore requires re-porting and revalidating the fork-specific reliability contract rather than switching bases blindly.

## Phase 1 — native process and FFmpeg supervision

The first preferred native seam is external-process supervision because it has high reliability value and relatively low coupling to TeamSpeak protocol behavior.

The native component should own or mediate:

- child-process admission and bounded concurrency;
- spawn failure classification, including Linux resource exhaustion such as EAGAIN;
- bounded cooldown/backoff and single recovery probes where appropriate;
- process-tree ownership and deterministic cleanup;
- cancellation/timeouts;
- bounded stderr capture/redaction suitable for diagnostics;
- health counters for active children, denied starts, start failures, exits, and cleanup failures.

Acceptance gates:

- behavior matches the existing tested EAGAIN classification/admission contract;
- no orphan FFmpeg children after stop, restart, track change, or failure paths;
- concurrency cannot grow without a configured bound;
- failure paths do not create retry storms;
- process ownership remains friendly to Linux cgroups/systemd;
- rollback to the managed path is immediate and explicit.

### Phase 1 bootstrap status — 2026-10-16

A non-shipping C++20 process-supervision library now defines the first native seam. It implements the managed reference contract for missing-executable classification, Linux EAGAIN/resource-exhaustion classification, bounded exponential cooldown, one half-open recovery probe, success reset, and non-resource probe release. The seam is documented in `native/PROCESS_SUPERVISION_CONTRACT.md`.

The native target is built with CMake + Ninja and is tested under both GCC and Clang with AddressSanitizer and UndefinedBehaviorSanitizer. It is not linked into the shipping TS3AudioBot runtime and therefore does not change production behavior.

The first cross-implementation contract is machine-readable in `conformance/process_supervision_v1.tsv`. Both the managed C# tests and native C++ tests consume the same classification and admission-policy values, so drift in EAGAIN classification, cooldown timing, half-open probe behavior, success reset, or non-resource failure handling is detected by CI instead of relying on duplicated hand-maintained expectations.

A narrow injectable `ProcessBackend`/`ProcessSupervisor` lifecycle boundary covers spawn, terminate, bounded wait, force-kill, and final ownership release. Deterministic failure injection covers EAGAIN, missing executable, generic spawn failure, cancellation, timeout escalation, failed terminate, and incomplete cleanup.

A real Linux backend implements direct `posix_spawn` execution with no shell interpolation and dedicated process-group ownership. Linux cleanup requires whole-group quiescence rather than direct-leader exit alone: the direct leader may be reaped during the bounded wait, but tracked ownership is not finalized while descendants remain in the process group. A stubborn descendant fixture proves that if the leader exits on SIGTERM while a same-group descendant ignores SIGTERM, the supervisor escalates to group SIGKILL instead of reporting a false graceful cleanup. This remains non-shipping and is not yet connected to the production TS3AudioBot path.

Lifecycle observability is represented by an optional thread-safe `ProcessSupervisionMetrics` sink. It exposes active children, successful starts, admission denials, categorized start failures, observed exits, forced kills, and cleanup failures without changing existing callers. Unfinalized child/group ownership remains visible as active, and incomplete cleanup is counted explicitly.

Optional stderr diagnostics are captured through a continuously drained pipe with a hard 64 KiB per-child ceiling. The backend returns only redacted snapshots, caps literal redaction configuration, fails invalid capture settings before spawn, reports truncation/completeness, and removes a partial configured secret if truncation cuts through it. High-volume integration fixtures verify that a small retained diagnostic prefix does not cause the child to block on a full stderr pipe.

Controlled systemd/cgroup validation runs in native CI on an Ubuntu 24.04 cgroup v2 runner. A transient service uses `KillMode=control-group`, a bounded stop timeout, and SIGKILL escalation. Its test descendant calls `setsid()`, leaves the service leader's process group/session, and ignores SIGTERM while remaining in the unit cgroup. CI verifies that `systemctl stop` removes that descendant and empties the service cgroup. This validates the intended service envelope in controlled CI, while the eventual production unit configuration still must be checked during canary rollout.

Real FFmpeg integration now also runs in CI against the packaged FFmpeg executable using only local synthetic `lavfi` sine sources. The native backend is exercised through natural FFmpeg completion and explicit cancellation cleanup. A separate six-process synthetic playback fan-out records aggregate CPU percentage, peak RSS, peak thread/task count, child start/finalization counts, and cleanup status from Linux `/proc`. Numerical values are informational hosted-runner baselines rather than production capacity limits; the correctness gate is that the measurements are obtainable and every child finalizes cleanly.

### Phase 1 selection groundwork — 2026-12-14

The managed FFmpeg producer now consumes an internal process-session interface rather than directly owning a .NET Process. An internal selector distinguishes managed, native-only canary, and native canary with explicit pre-spawn managed fallback. Production still selects managed unconditionally. No native adapter or user-visible selection flag is shipped; the native backend must first expose compatible PCM stdout, ICY stdin, stderr line delivery, and exit/ownership semantics. A native creation or start failure must not trigger a second managed start. The next step is that stream-capable native adapter with parity tests, followed by actual production systemd/cgroup policy validation and comparative native/managed measurements.

## Phase 2 — native audio pipeline

Move timing, buffering, Opus/audio flow, and related hot paths behind a stable interface.

Acceptance should include deterministic fixtures where possible, long-running playback tests, stream drop/reconnect behavior, cancellation, leak checks, and CPU/RSS/thread comparisons against the managed reference.

## Phase 3 — native TeamSpeak transport and session layer

Port TeamSpeak transport/session behavior only after packet/session contracts and replay/conformance fixtures exist.

The native implementation must preserve the required identity, connection, reconnect, timeout, crypto/state-machine, voice/audio, and error semantics before it becomes the default path.

## Phase 4 — native control and Web/API surface

Port the remaining runtime control, API, and session behavior while keeping compatibility required by existing integrations.

Authentication/session boundaries must remain explicit. Persistent secrets must never be introduced into URLs, ordinary logs, or source-controlled configuration.

## Phase 5 — native default and .NET retirement

The .NET implementation can be retired only after the native path passes all required compatibility, canary, resource, soak, failure-injection, and rollback tests.

The final release gate should prove that the required service can run entirely from native artifacts without a .NET runtime dependency.

## CI structure

Native work should begin without changing the shipping runtime:

1. add a minimal native build/test target;
2. compile with warnings treated seriously and sanitizer configurations in CI;
3. run native unit tests;
4. run cross-implementation conformance fixtures;
5. publish provenance/checksums for native test artifacts where useful;
6. add benchmarks only after correctness contracts are stable.

Recommended initial toolchain direction:

- CMake + Ninja;
- GCC and Clang coverage on Linux where practical;
- C++20 baseline;
- AddressSanitizer/UndefinedBehaviorSanitizer test jobs;
- ThreadSanitizer for targeted concurrency tests where compatible;
- `clang-tidy`/static analysis as a quality gate once noise is controlled.

Exact dependencies must be selected deliberately and kept minimal.

## Third-party forks

Do not wholesale merge unrelated TS3AudioBot forks.

Potentially useful individual fixes may be reviewed and ported selectively with attribution/license review and tests. A fork being newer or having more commits is not sufficient evidence that it is a safer base.

The authoritative public source remains this repository. Private deployment and customer/runtime state do not belong here.

## Ordered near-term tasks

- [x] Add machine-readable compatibility/conformance fixtures for current C# behavior.
- [ ] Evaluate the reviewed official upstream `develop` modernization line in a separate compatibility track after the current reliability canary is accepted.
- [x] Document the process-supervision seam and its protocol/interface.
- [x] Add a minimal C++ build/test skeleton without changing the shipping runtime.
- [x] Implement native process-spawn classification and bounded admission behavior.
- [x] Add cross-implementation conformance tests for the first seam.
- [x] Add deterministic failure-injection tests for EAGAIN, missing executable, cancellation, timeout, and child cleanup policy.
- [x] Add a real Linux process backend plus process-group/orphan cleanup integration tests.
- [x] Add lifecycle health counters for active children, denied starts, categorized failures, exits, forced kills, and cleanup failures.
- [x] Add bounded stderr capture/redaction.
- [x] Verify same-process-group shutdown against a stubborn descendant; leader exit alone must not complete cleanup.
- [x] Verify controlled systemd/cgroup v2 unit shutdown behavior against a descendant that changes session/process-group membership.
- [x] Measure CPU, RSS, thread/task count, and child-process behavior under representative synthetic FFmpeg playback fan-out.
- [x] Add FFmpeg-specific native integration fixtures without production/customer data.
- [ ] Canary the native seam behind an explicit managed fallback path before making it default, including actual production unit-policy validation and native/managed comparison.
- [ ] Expand migration seam-by-seam only after each prior phase reaches parity.

## Definition of done

Migration is complete when the required TS3AudioBot feature set runs on the native C++ implementation, conformance tests pass, resource/failure behavior is accepted, rollback history is no longer needed for the managed runtime, and the service no longer requires .NET at runtime.

### Phase 1 experimental audio transport

The Linux backend now exposes optional, one-time-transfer stdin/stdout descriptors for a native process session. The first PCM transport test uses real FFmpeg and exact local synthetic PCM bytes. Managed interop, stderr event semantics, safe concurrent cancellation, and production selection remain open gates. CI execution follows `MSSV_CI_POLICY.md`.

### Experimental native session boundary

Added a Linux-only versioned C ABI and shared library for explicit process ownership and PCM descriptor handoff. Its test covers argument validation, ENOENT, exact pipe bytes, EOF, ownership transfer, natural exit, cancellation and repeated stop. Managed P/Invoke adapter, argument-vector compatibility, stderr line events, concurrent disposal and the canary acceptance policy remain open. No production selection is enabled.

### Experimental managed interop

The standalone managed `NativeFfmpegSession` wrapper marshals a bounded UTF-8 argument vector, owns the opaque native handle via SafeHandle, transfers fd ownership to managed streams and exposes exit, duration and explicit stop. It is not selected by `FfmpegProducer` or the default factory. Explicit managed integration tests require a trusted native library and `MSSV_TEST_NATIVE_SESSION=1`. The managed build/test gate is still open pending an isolated SDK; runtime library pinning and concurrent stream cancellation must be verified before wiring the canary.

### Explicit native process adapter

The experimental `NativeFfmpegProcess` implements the internal `IFfmpegProcess` boundary over the managed SafeHandle wrapper. It forwards only the numeric duration line consumed by the existing producer, provides the owned PCM streams, and stops the native process group before disposing transferred streams. Factory selection remains explicit and the production constructor is unchanged. The new managed tests cover explicit factory selection, exact stream bytes, structured duration and disposal during a blocked read. They have not yet been executed because the authorized runner has no managed SDK. A production canary still requires a trusted library path, executable-path resolution, confirmed managed parity and the runtime cleanup envelope.

### Retiring the earlier host-boundary experiment

The unmerged `mssv/ffmpeg-host-boundary-v1-20261016` head `054a12ae3fc50950a566ca8f459e3a84105e214f` introduced an alternate host/handle abstraction and tests for default managed selection, native availability, explicit fallback, fail-closed selection and Linux stream/stderr parity. The current `IFfmpegProcess`/`FfmpegProcessFactory` work replaces that abstraction, and `FfmpegProcessFactoryTests` covers the same selection and managed stream contract. `NativeFfmpegProcessTests` extends it with explicit native selection and cancellation. The newer ABI deliberately exports structured duration rather than raw stderr; arbitrary diagnostic callbacks are not claimed equivalent. Keep the older branch until the current replacement is accepted or its unique contents are otherwise durably reconciled, then remove it under `MSSV_BRANCH_POLICY.md`. The separate production-compatible baseline is not superseded by this experiment.

### Production-compatible integration checkpoint

The legacy master-line experiment and the retained `mssv/prod-baseline-377f3b7e` line must not be conflated. The reviewed compatibility head `e7057ef07b1cbfb517c856aebc3963b38e4ba1bd` targets net6.0 and LiteDB 5.0.17; the current master-line project targets netcoreapp3.1 and LiteDB 4.1.4. The admission gate source blob is identical in both lines (`6e20ce3f5be40098799f1fec5b134647f00b94f3`), but their FFmpeg producers diverge substantially. The compatibility line also has HLS-specific option construction, seek/reconnect logic, cookie/header handling, playback-position tracking and a fail-closed database compatibility probe. Never replace that producer wholesale with the master-line version or use a legacy database stack as a production downgrade.

Port sequence after master-line test results:
1. Reuse unchanged native source blobs and shared process-session interfaces; preserve the compatible runtime, plugins, database/API contracts and HLS behavior.
2. Port managed argument-vector construction with explicit HLS options, post-input seek placement, literal header arguments and separately validated custom options; do not log URLs, headers, cookies or raw custom option values. Keep managed selection default.
3. Add local synthetic HLS/ICY and seek/reconnect parity fixtures, preserve the existing database compatibility tests, and validate both backends and cleanup against the compatible line on the authorized runner.
4. Address dependency findings with a separately verified upgrade path rather than changing the LiteDB schema by inference. The .NET 10 SDK restore of the legacy experiment reported critical LiteDB 4.1.4 (GHSA-3x49-g6rc-c284), high-severity Newtonsoft.Json 12.0.3 (GHSA-5crp-9r3c-p9vr) and multiple ImageSharp 1.0.0 advisories. Build success does not resolve these findings. Do not treat the older master-line build as a release candidate.
5. The existing production-compatible branch is intentionally retained until its distinct source and compatibility contract are reconciled. Use the private release/control-plane policy for any later activation; do not repurpose live instances as test fixtures.

The temporary .NET 10 SDK runner built the earlier master-line revision `def2b10` with zero compiler errors and 24 warnings. VSTest could not start because its TCP loopback socket was disallowed by the original AF_UNIX-only sandbox. The next run pins `7af3fc0`, permits local TCP only within an isolated network namespace, and runs two disjoint test filters concurrently. A successful SDK10 compatibility run is not an exact legacy-runtime acceptance result.

### Verified non-shipping integration — 2026-12-14

The isolated authorized Linux runner completed the pinned `7af3fc0` solution build using SDK 10.0.405 (0 compiler errors, 24 warnings). In a private loopback-only network namespace, 28/28 FFmpeg tests and 39/39 other managed tests passed concurrently (67 total, zero skipped), including actual C#/C++ interop, native cancellation of a blocked read, and ICY regression fixtures. The seven native CTest targets previously passed with GCC ASan/UBSan on the same runner; native source is unchanged. This is a source integration checkpoint, not production release acceptance. Exact old runtime testing, the separate production-compatible line, trusted native library resolution, systemd envelope acceptance and measured canary remain outstanding.

The superseded host-boundary experiment at `054a12ae3fc50950a566ca8f459e3a84105e214f` is preserved as an explicit historical parent of this integration; its four unique files were reviewed. The replacement covers its selection and stream tests, and its InternalsVisibleTo declaration is identical to the existing one. The alternative implementation is not compiled or copied into the current tree. Retire the redundant branch ref only after this parent is reachable from master. Keep the separate production-compatible baseline.
