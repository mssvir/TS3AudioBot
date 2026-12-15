# Production-compatible native session port

Source-only work, based on the separate net6.0 / LiteDB 5.0.17 compatibility line. The native source, conformance fixture, standalone managed argument/session wrappers and focused tests are copied by exact blob identity from integrated master `f579d9894c48aa4379099154fb3787def93812e4`. The existing production-compatible FFmpeg producer, HLS logic, database probe, configuration, plugins and application startup are unchanged in this first tranche.

The standalone interop tests require `MSSV_TEST_NATIVE_SESSION=1` and a trusted test library. The application still uses its existing managed path. Build validation uses the explicit `MssvValidationBuild=true` property to avoid the inherited release script incrementing tracked build numbers or acquiring script dependencies inside the offline test boundary. Such binaries carry a validation identity and cannot be published with that property; the ordinary release build remains unchanged. Validation does not produce a deployable artifact.

Next gates: compile and run the compatibility tests on the authorized runner; preserve the HLS-specific behavior when adapting the producer; validate exact runtime and production-safe library resolution, then compare local synthetic playback/cancellation and resource measurements. No live database, customer configuration, credentials or runtime changes are part of this port.

## Producer and HLS parity tranche

The compatible producer now uses the shared process-session interface, with managed selection still unconditional in its public constructor. Its HLS segment options, literal HTTP header/cookie arguments, post-input seek, and existing reconnect/position tracking remain in place. Custom HLS option strings are parsed into bounded argv values with double-quote/backslash handling; malformed or oversized inputs use defaults. ICY startup and ownership fixes and the PCM destination-offset fix are ported from the verified master line. The stricter parser may reject malformed configurations previously accepted; it is not a general FFmpeg option allowlist.

The first compatible-line build (63b410e) compiled successfully, passed all 25 FFmpeg tests and 68 other tests; two pre-existing real-YouTube tests failed because yt-dlp was unavailable in the isolated runner. They remain external integration gates, not passing offline cases. A subsequent offline run must explicitly report these excluded tests and exercise the rest, including the new synthetic HLS parity fixture (start and seek) served on loopback only. No live YouTube test or production activation is implied.

The producer regression suite now also covers fragmented ICY metadata reads (previously each partial read overwrote the start of the buffer) and HLS completion without automatic reconnect. These changes do not alter the existing ICY EOF or HLS seek contracts. Revision `ad8e620` built with zero errors and passed all 34 focused tests and 68 other tests; the same two external YouTube tests failed from missing yt-dlp. The new regression cases and local real HLS fixture require their own pinned execution.

## Measured compatibility and resource comparison

Pinned revision `3d006d9` passed all 104 offline tests (36 FFmpeg, 68 other) under SDK10 runtime roll-forward. Both actual FFmpeg HLS parity cases (start and one-second seek) returned identical PCM between managed and native; two live YouTube cases were explicitly not run. Exact .NET 6.0.36 validation remains separate. The new `ResourceBenchmark` fixture uses four concurrent two-second synthetic FFmpeg sessions with identical decoded bytes and SHA-256, fresh testhosts per backend and an unmeasured warmup. It records wall time, testhost CPU, sampled RSS and thread counts. These metrics exclude FFmpeg child CPU/RSS and are not whole-service or production savings. Alternate backend order, keep benchmark groups sequential to avoid interference, and compare repeated samples without imposing a performance threshold before measurements exist.


## Whole-tree resource accounting (source-only follow-up)

The opt-in `validation/measure_resource_cgroup.py` collector extends the measurement boundary without changing the existing FFmpeg producer or its host-only benchmark. On the authorized runner, each sample must run inside a fresh dedicated cgroup v2 leaf with explicit finite CPU, memory and task limits, a hard external deadline and guaranteed whole-cgroup teardown. The collector does not configure or kill cgroups. It rejects shared/non-leaf groups, surviving tasks, changed limits, memory/task limit events, mismatched runtime/backend/PCM identity and failed benchmark commands. It reports cumulative cgroup CPU (including exited FFmpeg children), sampled memory and task peaks, optional kernel lifetime peaks, elapsed time and the existing PCM identity. Cgroup memory includes charged cache/kernel memory and is not aggregate RSS; measurements include the testhost startup, warmup and teardown. No production service resource savings are inferred.

Run the new offline collector unit tests on the same authorized self-hosted runner:
`python3 -m unittest discover -s validation -p test_measure_resource_cgroup.py`

For each sample, use the same prebuilt validation binaries, native library, FFmpeg executable, pinned runtime (`MSSV_TEST_EXPECT_RUNTIME=6.0.36`) and identical cgroup limits. Inside each isolated leaf, invoke the collector with `--backend managed` or `--backend native` and the existing benchmark test command, with the console logger detailed enough to emit exactly one `MSSV_RESOURCE_SAMPLE` line. The collector emits one `MSSV_CGROUP_RESOURCE_SAMPLE` JSON record on success. Alternate backend order, use a fresh leaf for every sample and compare repeated valid records only if runtime, PCM bytes, digest, fanout and resource limits agree. Keep the existing host metrics separate.

The collector and its unit tests are added but not executed or queued by this source-only follow-up. Previous runner results have not been independently recovered through the available GitHub Actions/status interface. No merge, release, production configuration or customer changes are authorized by this addition.


## Pinned native image loading (validation only)

The experimental C# adapter now explicitly requires two runner-controlled inputs before any native session is opened:

- `MSSV_TEST_NATIVE_LIBRARY`: normalized absolute path to the real, regular native shared object (not the CMake symlink).
- `MSSV_TEST_NATIVE_SHA256`: the independently recorded 64-character hexadecimal SHA-256 of that exact trusted artifact, from the pinned build/staging manifest. Do not compute a new digest from an untrusted replacement at validation time.

Stage the image and its dependencies in a runner-controlled immutable location inaccessible to customers, plugins and concurrent untrusted writers. The loader rejects final symlinks, non-regular or empty files, files over 64 MiB, unexpected owners, group/other writable mode, metadata changes during hashing and digest mismatch. The same verified descriptor is held for process lifetime and loaded via `/proc/self/fd`; a unique P/Invoke name resolves only to the pinned image and checks the eight ABI exports. The adapter checks ABI version 1 before opening a child. A failed initialization is cached for the testhost lifetime; changing settings requires a fresh testhost. A missing or invalid pin is an error, not a search-path fallback. The managed default is unchanged.

This is a source-only Linux x64/arm64 validation mechanism. The native integration test opt-in remains `MSSV_TEST_NATIVE_SESSION=1`; previous runner invocations relying on `LD_LIBRARY_PATH` alone now need the explicit image path and digest. Require Linux procfs and libc/kernel statx support; do not silently bypass these checks. All trusted dynamic dependencies and the process environment (including any LD_PRELOAD/LD_LIBRARY_PATH) are part of the trust boundary. The held fd prevents replacement of the pathname after verification but does not stop writes to the same inode, ACL-based permissions, or a privileged concurrent writer. An externally protected immutable staging location and controlled dependency resolution remain mandatory. No production canary configuration or activation is introduced.

Runner gates (only the authorized self-hosted runner, no hosted CI):
1. Build pinned source under the existing source-validation property; execute `NativeSessionLibraryTests` and the existing native C++ suite.
2. Run native integration and HLS parity tests under the exact 6.0.36 runtime with the trusted pin, then run all offline tests (external YouTube tests remain separately reported).
3. In fresh testhosts, verify missing/incorrect pins fail before spawn even with a search-path copy available; do not use any production configuration or live customer media.
4. Execute both host-only and dedicated-cgroup measurements under the same runtime and verified artifact, preserving PCM parity.
5. Before any production decision, independently validate immutable deployment staging, dependency resolution, actual loader compatibility, runner cleanup and all resource evidence.

The new loader and its 16 parameterized/unit cases are not compiled or executed by this follow-up. The current connector exposes no GitHub Actions runs for this development branch; the external runner's outcomes remain unverified. No production or customer settings changed.


## Independent PCM processing tranche (source-only)

Added an experimental versioned C ABI (`mssv_pcm_abi_version=1`) to the pinned native session library. It implements allocation-free in-place signed 16-bit little-endian gain adjustment (binary32 multiply, saturation, truncation) and mono-to-stereo expansion. No runtime .NET dependency exists inside these kernels. The existing managed player, VolumePipe, AudioTools and Opus pipeline remain unchanged. The new ABI refuses odd lengths, negative/nonfinite gain, insufficient capacity and oversized buffers (1 MiB maximum); these invalid-input semantics intentionally differ from the legacy helpers, which are only compared on valid inputs. Calls on independent buffers share no mutable state.

The native CTest target covers known PCM vectors, clipping, mute, large gains, rejection without mutation and parallel independent buffers. The opt-in `NativePcmParityTests` uses the independently pinned library and compares all 65,536 possible signed-16-bit sample values for each of 12 gain factors, plus three mono-to-stereo lengths, including trailing canaries. These are new tests, not passing results. Rebuild the native image and record its new digest before running existing integration and these parity tests on the authorized self-hosted runner. Neither the previous PCM parity evidence nor the new source work proves end-to-end equivalence of the eventual full native audio engine. No production integration, deployment, benchmark gain or merge is claimed.

Next: validate the new code on the exact runtime and runner, then implement bounded PCM frame accumulation and Opus encoding. Review existing `OpusEncoder.Encode`: it currently passes the input PCM byte count as libopus's output-capacity argument, even though the destination span can be smaller. The native implementation must pass the actual output capacity; any separate managed compatibility fix should be verified before deployment.


## Native audio framing and Opus stream (source-only)

Added a fixed-size 48 kHz PCM frame accumulator (960 samples/channel, 20 ms, mono 1920 bytes or stereo 3840 bytes) with arbitrary byte fragmentation, backpressure and discontinuity reset. The caller must retry only the unconsumed suffix. The accumulator exposes only full frames and never allocates heap memory or retains caller pointers.

The separately versioned experimental `mssv_opus_*` C ABI is built only with `-DMSSV_ENABLE_NATIVE_OPUS=ON` on Linux. It requires existing trusted libopus headers/library; CMake does not fetch dependencies. Use explicit `MSSV_OPUS_INCLUDE_DIR` and `MSSV_OPUS_LIBRARY` pins on the authorized runner when needed. The default build keeps the previous dependency set. One native stream owns its encoder and fixed PCM/sample buffers; calls on the same stream must be serialized. Independent streams have independent state. Voice uses mono/VoIP; music uses stereo/audio; bitrate is explicitly 1000..255000. The API accepts fragments and emits at most one packet per call with a 1275-byte ceiling, validates real destination capacity, has no wrapper heap allocation per frame and requires reset or destruction after a codec error. Reset discards pending PCM and resets codec prediction without changing bitrate.

CTest adds independent framing tests even without libopus and optional Opus integration tests: direct libopus packet comparison over 20 frames each for mono and stereo, bitrate change, fragmented inputs, boundary canaries, actual decode to 960 samples/channel and discontinuity reset. Direct reference uses the same libopus version and the same output-capacity argument; this is not yet a comparison to the full managed pipeline or a claim that different libopus versions generate identical bytes. Actual managed playback, timing, metadata, transport and legacy Opus wrapper are unchanged.

Run both default and opt-in builds only on the authorized self-hosted runner, re-pin each built image and record libopus version and binary digest. These new test sources are not executed yet. No production activation, performance claim or merge. Next gates: managed/native packet parity using the same codec build and capacity, independent multi-stream integration, lifecycle and clock scheduling tests, then controlled end-to-end migration.


### Managed reference safety and cross-runtime Opus parity

A follow-up corrects the source-only legacy `OpusEncoder.Encode` buffer contract: validate the requested PCM byte length and nonempty output, derive frame count from the requested length and pass the actual output span length to libopus. Normal EncoderPipe full-frame calls remain supported, but inconsistent length arguments now fail or use the explicitly requested prefix. This is a deliberate managed source change in the draft; no running binary is replaced. Correcting capacity can change codec output compared with the unsafe previous call, so do not equate old packet hashes with the new reference.

Four opt-in NUnit cases (`MSSV_TEST_NATIVE_OPUS=1` in addition to the pinned native session inputs) compare fragmented native packet output against the corrected managed wrapper at three configurations over 20 frames each, and exercise a small output span with canaries and invalid input lengths. Both wrappers must resolve the exact same trusted libopus binary under runner-controlled dependency resolution. The tests print the managed version for diagnostics, not proof of binary identity. Run on the authorized runner only. Neither compilation nor parity is verified yet.


## Experimental native audio packet scheduler (source only)

The header-only C++20 scheduling core accepts one 20 ms Opus packet at a time into a four-packet fixed FIFO (80 ms buffered, 1275 bytes maximum per packet). It owns no thread, socket or timer and allocates no heap memory. The future event loop must serialize each stream's operations, supply a single steady-clock nanosecond time domain, wait for the absolute returned deadline or input/control notification, and send each dequeued packet exactly once. Minor wake jitter retains the absolute timeline; lateness of at least 10 ms rebases rather than issuing a catch-up burst. Pause retains queued packets, resume starts a fresh schedule, seek/source replacement discards pending packets and requires upstream PCM/Opus reset, and stop clears and pauses. A full queue reports backpressure, never silently drops data. Underrun transitions to input waiting after the deadline rather than busy polling. These are explicit provisional native semantics, not yet full parity with the managed PreciseTimedPipe, mixing, playback position, transport or remote buffer. The queue is single-owner, not a thread-safe concurrent queue. A standalone CTest exercises FIFO wraparound, bounds, pause/resume, discontinuity, underrun, jitter, long-run absolute deadlines, invalid time and independent streams. It has not yet been compiled or run. No active playback change or deployment.


## Native PCM-to-scheduled-Opus pipeline (source only)

Added a single-owner C++20 pipeline composing bounded PCM assembly, the existing gain kernel, Opus wrapper and packet scheduler. Arbitrary fragments are accepted, including odd byte boundaries; backpressure returns the exact consumed prefix and the caller must retry the suffix. At most four complete packets plus one PCM frame are buffered, with no wrapper allocation per frame. Gain and bitrate changes apply at encoding, not retroactively to queued packets. EOF drains complete packets and explicitly reports a dropped incomplete final frame (provisional policy; no padding). Seek/stop reset partial PCM, the packet queue and codec state. The pipeline is independent of .NET, FFmpeg I/O and TeamSpeak transport; those event-loop and integration boundaries still need work. Tests compare all emitted packets against the existing gain/Opus path for mono and stereo across fragmentation, backpressure, EOS and reset. The tests have not been executed yet; no live player changes.


## Nonblocking FFmpeg PCM ingress (source only)

Added a Linux single-owner nonblocking adapter for the transferred FFmpeg stdout fd. It reads at most 4096 bytes per pump operation, retains the unconsumed suffix across backpressure, never reads while the packet queue is full, and signals readable-wait, EOF, or error to the owner. EOF finishes the pipeline; the owner remains responsible for decoder process stop/reap and transport. A synthetic native CTest uses actual FFmpeg to produce 0.4 seconds of stereo PCM, drives real monotonic deadlines, decodes all expected 20 Opus packets, checks byte count, backpressure and native session release. Separate pipe cases cover EAGAIN and terminal partial-frame reporting. This is a standalone integration test, not a deployed TS3AudioBot, TeamSpeak voice delivery, or multi-stream event loop. No build/test execution yet.


## Decoder completion result (source only)

The native session ABI previously confirmed only process-group cleanup; EOF alone could therefore be mistaken for successful playback. Added an additive exit-result diagnostic preserving the actual waitpid exit code or signal after natural finalization and reporting explicit cancellation separately. Unknown/unfinalized results are not success; status survives repeated stop calls after natural completion. The existing managed path and session ABI version remain unchanged. Unit fixtures cover normal exit, nonzero exit, signal death, cancellation and repeated query. This does not yet change the native player's completion handling; the next integration must check both PCM drain and confirmed decoder outcome. Not compiled or tested yet.


## Native playback session lifecycle (source only)

Composed native decoder ownership, nonblocking PCM ingress, audio pipeline and monotonic scheduling into a single-owner playback session. A tick returns at most one packet plus an optional absolute deadline, read interest or immediate work flag; the owner must hold any unaccepted packet and coordinate transport, control and shared event-loop scheduling. Start/stop are explicit lifecycle operations (stop can wait for bounded process cleanup), while ticks do not sleep or perform blocking reads. EOF completes only after packet drain and a confirmed zero decoder exit code; nonzero or unknown outcome reports failure. A stopped or completed decoder must be explicitly released before restart/seek. Pause retains queued audio and suspends reads. Seek currently requires stop plus new decoder arguments; no TeamSpeak connection or resource resolution is supplied. CTest fixtures cover two complete frames plus a terminal tail, decoder failure, duplicate start, pause/resume, repeat terminal tick, restart, and explicit cleanup. The caller must enforce an overall decoder timeout. After the queued packets drain, the provisional reap check interval is 10 ms with a 3 s timeout; expiry reports failure and requires explicit owner cleanup. A closed-stdout fixture verifies the timeout using virtual elapsed time. Not compiled or tested yet.


## Shared readiness dispatcher (source only)

Added a fixed-capacity single-owner playback reactor (default 32 slots, compile-time maximum 256) with rotating dispatch order and at most one tick/retry per attachment per pass. It borrows player and transport objects; generation-tagged tokens reject stale attachment notifications. Source reads and absolute deadlines are exposed as readiness interests. On transport backpressure one complete packet is retained and further ticks for that player suspend; other players proceed independently. A retry is allowed only on notified writable readiness, with a provisional 3 s timeout; pause retains the held packet and resume starts a fresh timeout. Failed transport pauses that player and requires explicit owner cleanup. The all-or-none nonblocking transport contract forbids retention of packet spans or reentrant calls. No worker, timer, socket or allocation is added by the reactor. The owner must detach and stop before replacing a decoder, enforce source timeout and supply a poll/control wake driver. Deterministic fake-player tests cover fairness, exact retry, timeout, pause/resume, fd notifications and stale tokens. This is not a running bot manager or TeamSpeak transport; uncompiled and untested until authorized runner validation.


## Linux shared poll driver (source only)

Added the owner-thread Linux poll adapter using fixed-size fd/metadata arrays and the earliest monotonic deadline. It waits on decoder input, blocked transport output or an optional caller-owned control wake fd, handles EINTR and invalid/error events, and returns idle instead of blocking without interests. After delayed transport acceptance the reactor waits at least one 20 ms packet period before another send, rather than issuing a catch-up burst. Real two-decoder fixtures exercise independent progress while one transport is blocked, exact packet count, cleanup and control wake; no actual TeamSpeak server is involved. poll uses rounded-up millisecond timeout; external owner supplies the shared monotonic time and serializes lifecycle/control. This does not yet remove the existing decoder stderr reader thread or provide a production daemon, and has not been built or tested.


## First native TeamSpeak wire primitives (source only)

Ported packet header layout and flag/type values directly from TSLib/Full/Packet.cs, PacketType.cs, PacketHandler.cs and TsCrypt.cs constants: 8-byte MAC prefix, 3-byte server-to-client header, 5-byte client-to-server header, big-endian IDs, nine independent outgoing packet types, fixed Init1 ID 101 and the legacy initial command skip. The bounded zero-copy parser returns an explicitly unauthenticated view; it must not be used to update receive state or send ACKs before authentication. ACK payload is two big-endian bytes. Outgoing sequence rollover increments generation; generation exhaustion fails closed instead of reusing an encrypted sequence. Reject unknown types/invalid header arguments and lengths over the managed 4096-byte receive buffer. Normal outgoing 500-byte limit is recorded, not a universal incoming limit (whisper exception). Tests cover fixed wire vectors, all type/flag combinations, bounds, 65536-packet rollover and independent counters. No UDP socket, handshake, crypto, reliability, compressed/fragmented command assembly or connection is implemented here. No live server contact. Source-only until authorized validation.


## Native receive windows and command reordering (source only)

Ported the managed GenerationWindow and RingQueue mapping for 16-bit packet IDs, using a fixed command window of 128 and separate voice windows of 32768. The queue retains out-of-order authenticated command fragments, rejects duplicates without overwriting, provides old/duplicate/new ACK eligibility and drains only contiguous items. No packet authentication or network ACK is performed by these types. The legacy voice SetAndDrag behavior accepts a wrapped ID without advancing its base; deliberately retained and documented for parity, not a security/replay guarantee. The managed classification of a large ID after rollover is also preserved. Generation exhaustion fails closed. Native tests cover holes, duplicates, bounds, 65536 rollover, reverse-order arrivals and legacy voice behavior. Command reassembly, crypto and actual ACK emission remain. No build/test execution yet.


## Bounded reliable command retransmission (source only)

Added storage for up to 128 already sealed outgoing command datagrams, preserving exact ciphertext across retries. The caller must authenticate ACKs and report actual transport acceptance. Normal and low command lanes use independent keys; this intentionally differs from the managed single dictionary and ignored incoming AckLow branch, pending live compatibility verification. Retry is a provisional fixed 1000 ms, absolute timeout 30 s; adaptive RTT/RTO, handshake retries and connection ping are not yet ported. Blocked writes do not advance retry deadlines; expired packets are reported to the owner rather than automatically removed. Tests cover capacity, lane separation, duplicate ACKs, exact bytes, fairness, retry and timeout. No network activity or compiled evidence yet.


## Native UDP client transport (source only)

Added Linux connected UDP socket ownership with IPv4/IPv6 endpoint support, nonblocking and close-on-exec flags, whole-datagram send, bounded receive and truncation detection. It filters other endpoints using the kernel's connected UDP behavior, not cryptographic authentication. DNS and peer selection remain external; no socket activity is performed until an explicit open. A loopback-only IPv4 fixture exercises exact payload, readiness, endpoint filtering, oversized input and cleanup. IPv6 behavior is not yet exercised; no real TeamSpeak server connection, protocol handshake or encryption. Not compiled/tested yet.


## Native command fragment assembly (source only)

Added bounded one-lane assembly of already authenticated command fragments, using managed first/last Fragmented markers and first-header/compressed-flag retention. Supports out-of-order arrival, duplicates, holes, generation rollover and atomic insufficient-output handling. The bound is 128 fragments of at most 489 bytes each (normal server-to-client datagram limit); the managed receive path can accept larger individual fragments, so this stricter provisional bound needs interoperability validation. A completely occupied window with no end marker reports failure rather than stalling forever. No automatic ACK transmission or decompression. Tests cover reversed arrivals, invalid generation, duplicate/old ACK eligibility, short output, exhausted window and wrap. Not yet compiled or executed.


## Bounded QuickLZ level-1 decoding (source only)

Ported the managed level-1 decoder to caller-owned nonoverlapping buffers with 4096-entry local hash scratch and a strict decompressed size below 1 MiB. Supports short/long headers, uncompressed blocks, control words, literal bytes and overlapping references; checks input/output bounds and rejects incomplete, unsupported or malformed input. Invalid compressed input may modify the output, which must be discarded. Declared compressed size must equal input length and control sentinels must be present, stricter than managed parsing. Native hand-constructed vectors cover raw, literal, match, tail and malformed lengths; managed-generated parity corpus, fuzzing, encoder and command integration remain. The command-fragment value type was moved outside its enclosing class to avoid incomplete nested type trait instantiation; zero-length copies are guarded. No build/test execution yet.


## QuickLZ level-1 encoding (source only)

Added the complementary level-1 encoder using caller-owned buffers and a conservative worst-case capacity function. Preserves managed header threshold, control words, hash/cache replacement, match length limits, uncompressed fallback and actual six-zero fast-path predicate. Tests exercise exact short literal bytes and roundtrips for zero, repeated and deterministic pseudo-random data across header and control-word boundaries up to 65536 bytes. Roundtrip is not cross-implementation parity; a managed/native shared corpus is still needed. Input is strictly below 1 MiB. No integration into outgoing fragmentation or authenticated protocol path yet; not compiled/tested.


## Managed/native QuickLZ cross-implementation gate (source only)

Added an additive native validation ABI and an NUnit parity test requiring the pinned native shared library. It compares exact encoded bytes and cross-decodes both implementations across 68 deterministic corpus cases (four input patterns, 17 lengths, including header/control and packet boundaries). No protocol integration or ABI version change. The test must actually execute rather than be skipped on the authorized runner; the existing managed source remains unchanged. Not yet validated.


## RTT/RTO estimator and connection clock (source only)

Added the managed SRTT/RTTVAR formula (alpha 1/8, beta 1/4, 100 ms clock floor, 1 s initial RTO and legacy retry cap) in bounded integer microseconds; not bit-exact to managed float/tick arithmetic. Added an authenticated-activity idle clock with 30 s timeout and 1 s post-crypto ping, transport-acceptance tracking and no catch-up burst. Exact deadline comparisons and no catch-up policy are deliberate deviations. Unit vectors cover initialization, smoothing, backoff, timeout and clock regression. These primitives are not yet wired into retransmission/UDP or handshake. Not yet compiled or executed.


## Optional adaptive retransmission (source only)

Wired the RTT estimator into an explicit adaptive mode of the command retransmission queue, preserving fixed-interval default behavior. Timestamped authenticated ACKs update RTT only for packets never retransmitted (Karn ambiguity avoidance, intentional difference from managed last-send RTT). Retry deadlines are derived from the connection-wide estimator; successful retransmission applies legacy capped backoff. Tests cover adaptive deadline, ACK sampling, ambiguous ACK suppression and reset. Not yet compiled or validated; no live protocol activation.


## Native cryptographic primitives (source only)

Added optional OpenSSL 3 Crypto component implementing AES-128 EAX with an 8-byte tag using library CMAC and CTR, checking tag in constant time before decrypting; no handwritten AES implementation. Session material follows managed alpha/beta/shared-secret XOR, SHA-1 fake signature and SHA-256 direction/type/generation derivation with packet-ID XOR. No caching yet, deliberately avoiding the managed cache-index collision; strict alpha length and explicit reset on invalid inputs. Known EAX vectors plus tamper/short-buffer and derivation separation fixtures added. This is not a secure channel: no packet integration, dummy handshake, server proof, identity, replay handling or negotiated keys yet. OpenSSL may allocate internally. No installed dependency changes allowed; optional CMake flag defaults off and must be explicitly enabled by authorized validation. Not yet compiled or tested.


## Session-encrypted wire packet codec (source only)

Composed EAX and key derivation with the existing wire header: MAC prefix, associated header and encrypted payload, typed success output only after authentication. Encrypted sends check matching packet ID/sequence, normal size limit and whisper exception. Explicitly excludes Init1 and Unencrypted fake-signature path, neither of which authenticates content. Caller must enforce unique outgoing sequences, authenticated receive-generation/replay checks and connection state. Tests exercise full wire layout and tamper of every byte, wrong generation/direction, invalid sequence and reset. No UDP integration or handshake yet; not compiled/tested.


## Native P-256 identity primitives (source only)

Added OpenSSL 3 provider-backed identity generation, validated 32-byte private scalar import with derived public point, public key DER layout matching TSLib and SHA1/base64 client UID, legacy P-256 ECDH with SHA1 of the padded X coordinate, and ECDSA SHA256 sign/verify. Private scalar is stored by OpenSSL, secure BIGNUM scratch is cleared; caller must protect and wipe input. The public key is validated before ECDH or verification. Tests cover scalar 1 generator, invalid scalar/point, public DER, stable UID, two-party ECDH and signature tampering. No persisted identity import/export, obfuscated official identity format, security level search, Ed25519 license-chain crypto or live handshake yet. Legacy ECDH does not authenticate a peer by itself. Uncompiled/untested until authorized runner validation.


## Strict TSLib identity DER compatibility (source only)

Added bounded canonical short-form DER parsing for the TSLib private-only, public and libtomcrypt combined key forms, private-only export, and public point validation. Combined public/private input is rejected if the public point does not match the derived scalar; malformed, nonminimal, negative, oversized or trailing ASN.1 data is rejected. Temporary scalar and private DER scratch are cleansed; callers own and must wipe their buffers. Fixture tests use scalar one and exact legacy DER bytes, roundtrip, combined mismatch and malformed cases. Official client's obfuscated base64 identity strings, offsets/security-level search and persistent config import remain separate. No live connection or execution yet.


## Identity fixture strengthening and recovered crypto validation

Run `49598720618` (job `152735779287`, source `0c6f54e51c087a563109d6b10e4cae8d4991208f`) was re-read: 24/24 CTests, 9/9 collector tests, 38/38 FFmpeg and 104/104 other managed tests on actual runtime 6.0.36, both managed groups with zero new task-limit events, four matching ABBA samples, and workspace cleanup with zero production service changes, host installs or Docker pulls. Two external YouTube tests remain excluded. This validates the earlier crypto revision, not the identity commits or standalone client.

Strengthened native identity fixtures with an exact UID and legacy ECDH digest for public scalar one, malformed and truncated DER cases, reset/clear behavior, positive sign padding and 44-byte private DER capacity, curve-order boundary, and malformed ECDSA signatures. Constants were derived from the public P-256 generator and the managed DER/base64/SHA1 contract. No production identity or new dependency is used. Tests are source-only; the latest identity revisions still need an authorized runner build and full regression. The private validation request remained pinned to the earlier crypto revision at inspection; no workflow change or new execution was attempted here. Do not treat these fixtures as managed/native runtime parity or live handshake evidence.


## Native identity text and offset compatibility (source only)

Added bounded canonical base64 private/public export and import for TSLib private-only and libtomcrypt combined DER, plus official decimal-offset V identity deobfuscation from TsCrypt.cs. Retains the managed first-zero tail SHA1 rule, including the zero-length sentinel behavior, and normalizes LastCheckedKeyOffset to at least ValidKeyOffset for plain imports; official format overrides supplied offsets. Uses fixed scratch buffers with cleansing for private material, resets identity and offsets on invalid input, and leaves output unchanged on insufficient capacity. Plain import accepts ASCII space/tab/CR/LF as in managed Convert.FromBase64String; deliberately rejects noncanonical padding bits, overlong raw text (>512 bytes), official offsets longer than 20 digits, and whitespace in official syntax. These stricter bounds and failed-import behavior require compatibility review. Tests include independent scalar-one base64 and obfuscated combined-key fixtures, UINT64_MAX offset, malformed inputs, and output canaries. No official-format export, persistent storage, security level search, managed/native runtime parity or live handshake yet. No new build/test run; prior identity validation gate remains open. No changes to private workflow or production.


## Bounded legacy identity security-level calculation (source only)

Ported the exact managed SHA1(public-key base64 + unsigned decimal offset) score with least-significant-bit-first counting inside each byte. Added resumable explicit-budget search with a hard 4096 candidate limit (+ one initial score) per call and std::stop_token cancellation checked per candidate. No dedicated thread, background worker, or automatic search on import/generation. The serialized owner must schedule this outside the shared event loop and stop on offset exhaustion. Progress updates the best offset and next candidate using managed strict-improvement semantics; UINT64_MAX saturates and reports exhaustion instead of wrapping. Offsets are externally owned and must stay associated with the same identity; cancelled-before-start leaves them unchanged. New deterministic tests cover independently computed score vectors, split search and resume, exact best offsets, pre-cancellation, invalid budgets and uint64 exhaustion. This is not a security guarantee, a measured throughput claim, managed/native runtime parity, or a persistent storage migration. No authorized validation run yet; do not activate this path before the outstanding identity gate.


## Combined and official identity export (source only)

Added the libtomcrypt combined public/private DER and canonical base64 export matching the managed ExportPublicAndPrivateKey structure, plus official offset-prefixed obfuscated export as the inverse of managed import. Shares the tail-hash and key-XOR helpers with import; uses fixed bounded scratch (114-byte DER, 152-byte inner base64, 225-byte maximum text) with cleansing and atomic short-buffer rejection. Obfuscation is a compatibility format, not encryption; callers must protect and wipe exported private material and persist offsets separately as needed. Tests assert exact scalar-one combined and official text, zero and maximum offset roundtrips, generated-key roundtrip and unchanged short-output buffers. The scalar-one UID, ECDH SHA1, base64, official text and score fixtures were independently recalculated from the public generator bytes and documented algorithms; no repository code was built or executed. Actual official-client interoperability and managed/native runtime parity remain unverified. No new runner request, no production changes.


## Managed identity reference gate (source only)

Added ten NUnit cases using the same public scalar-one reference corpus as the native identity CTest: three identity text forms with exact public/private/combined base64, UID and offset normalization; seven security score offsets. Calls the actual managed TSLib methods without modification, native ABI changes, skips, network, or unbounded security search. Both suites must pass on the same authorized source revision before claiming reference-vector parity. These are shared known-answer fixtures, not a direct randomized managed/native differential test, real official-client export verification, or live authentication. Not executed yet.


## Shared session cryptography wire reference gate (source only)

Added four fixed synthetic session vectors covering both directions, 20/64-byte IVs, nonzero packet ID and generation, maximum 16/32-bit values, empty payload, command/ack/ping/low-command types and multiblock plaintext. Each vector records independently calculated signature, SHA256-derived key/nonce and complete EAX wire bytes. Native CTest seals and opens the known wire; four managed NUnit cases independently reconstruct the TsCrypt.cs derivation and use the same BouncyCastle EAX implementation. Fixture values were calculated separately with SHA1/SHA256 and library AES-CMAC/CTR; no repository code was compiled or executed. This is a shared known-answer gate, not invocation of managed TsCrypt.GetKeyNonce/Encrypt, direct differential ABI testing, or evidence that the known managed cache collision is harmless. No protocol activation, early/dummy-key compatibility, replay handling, or live authentication. Identity gate still outstanding; no new runner request or production changes.


## Explicit legacy bootstrap EAX and early ACK matching (source only)

Added the fixed public dummy key/nonce EAX wire path from TsCrypt.cs, limited to command/command-low/normal ACK traffic. Bootstrap decode returns a distinct UntrustedHandshakePacket, never OpenedPacket: the public fixed material provides neither confidentiality nor peer authentication. No automatic fallback in the existing session codec. Explicit early ACK matcher is narrower than managed legacy fallback: server-to-client ACK header ID <=2, flags zero, exactly two payload bytes, acknowledges only outstanding clientek ID 1. Owner must first attempt session decryption, authorize the transitional ACK, consume permission once and never use this as authenticated activity or ordinary command dispatch. This is a provisional compatibility restriction requiring live verification, not a handshake or replay implementation. Added exact independently calculated synthetic bootstrap wire/ACK vectors, mutation, size/type/direction rejection and no implicit session downgrade cases. Recalculated the four previous synthetic session vectors independently with library CMAC/CTR and SHA1/SHA256; all matched. No repository code compiled or executed, no private runner changes, no live contact.


## Explicit Init1 and post-key cleartext prefix codecs (source only)

Added the exact TS3INIT1 fixed eight-byte prefix and the existing derived fake-signature wire path from TsCrypt.cs. Decode returns borrowed unauthenticated DatagramView; no peer identity, payload integrity, or replay guarantees. Tests deliberately confirm that header/payload mutations preserving the prefix can still pass, rather than mislabeling the prefix as a MAC. Outgoing Init1 requires fixed ID 101 and unencrypted flag; incoming Init1 matches managed type-based prefix behavior regardless of flags, leaving ID and payload checks to the forthcoming handshake state machine. The cleartext path is limited to voice, whisper, ping, pong and ACK-low (as emitted by PacketHandler), requires initialized material and unencrypted flag, and rejects commands and normal ACKs. Unlike managed generic FakeDecrypt, pre-key zero-prefix traffic and other unencrypted types are not supported; live compatibility must be assessed before activation. Added fixed wire fixtures, invalid prefix/flags/type, bounded output and reset checks. No transport dispatch or handshake yet, no build/test execution or production changes.


## Bounded license structure and ECDSA proof helpers (source only)

Ported TSLib/Full/License.cs version-1 structural parsing of intermediate (0), server (2), and ephemeral (32) blocks. Explicit limits are 4096 bytes and 16 blocks; input is length-checked before issuer/field access. Preserves raw issuer byte ranges, server type 0..10, 64-bit epoch-adjusted time values and exact SHA512 hash range (first 32 bytes, not clamped). Failed parse clears output; accepts the managed empty version-1 chain structurally, which is not an authorization decision. Added separate ECDSA/SHA256 proof helper for exact license bytes using supplied P-256 public DER; signature success is not trust in the supplied key. No Ed25519 point arithmetic, root/chain derivation, expiry-at-use policy, server identity verification, live handshake, or protocol activation. Added optional OpenSSL CTest for valid/truncated/malformed/bounded structures, exact hash ranges and synthetic signature mutations. This is source-only; new and previous tests remain unexecuted. No new runner request or production changes.


## Bounded resumable Init1 challenge arithmetic (source only)

Implemented the managed SolveRsaChallange formula x^(2^level) mod n using OpenSSL BIGNUM modular squaring instead of materializing an exponent with up to one million bits. Fixed 64-byte unsigned big-endian inputs/output; level 0..1,000,000 matches managed bounds, zero modulus rejected and modulus one supported. At most 4096 squarings per advance, explicit cancellation at each step, persistent cursor across calls and no incomplete result exposure. No thread or automatic restart; serialized owner must schedule outside the shared event loop with a global deadline and per-peer work budget before using this code. Tests cover known small arithmetic, bounded split/resume, pre-cancellation, level and modulus boundaries, full-width unsigned operands and reset. Added optional OpenSSL CTest. No full Init1 payload state machine, server contact, handshake activation, proof or license policy, build/test execution, or production changes.


## Independent Init1 payload and authenticated replay building blocks (source only)

Two independent work streams: client Init1 step 0/2/4 payload encoding and server echo/error/challenge/restart shape parsing; a separate per-direction/type authenticated 48-bit replay window with fixed bitset, read-only classification and explicit post-authentication commit. The Init1 codec preserves exact version, offsets, copied challenge and padded solution, checks modulus/level and the 500-byte outgoing wire bound, accepts only a one-byte restart (narrower than managed), and requires externally generated timestamp/randomness and serialized command. It does not bind a solution to a challenge or implement handshake lifecycle; the caller must enforce that association and phase. Replay tracking allows authenticated reordering within its window, rejects stale/duplicate numbers and does not wrap at maximum generation; it does not infer a candidate generation or replace the command reorder queue. Never commit on dummy EAX or cleartext traffic; reset only on teardown or authenticated rekey. Two CTest targets added, one optional OpenSSL-dependent payload/solver target and one header-only replay target. Both are source-only and not activated. No new runner request or production change.


## Managed license and challenge reference coverage (source only)

Added two NUnit license structure cases using the same synthetic byte corpus as native license tests, invoking actual Licenses.Parse and comparing issuer/type/time/key/hash fields and valid complete-block prefixes. Added seven BouncyCastle arithmetic cases for the managed challenge expression, covering levels 0..4, base reduction and modulus one. These do not call the private managed puzzle method, prove point validity, or exercise live authentication. Native and managed gates remain unexecuted. Runner registration metadata endpoint was unavailable through the connector; the readable workflow still has the mismatched runner label and old source pin. No change to private workflow or production.


## Client Init1 exchange state owner (source only)

Added a serialized, socket-free InitState for step 0/1/2/3/4, with fixed-size cached payload, captured challenge association, phase checks, resumable solver, monotonic deadline, explicit reset/restart and server-error handling. Duplicate/out-of-phase challenges cannot replace ongoing work. Reply prepared once and cached for bounded external retransmission; buffers cleared on reset/terminal states. Caller supplies random word, escaped command, peer filtering, monotonic timestamps, external retry/work policy and schedules solver away from event loop. A deadline is checked at call boundaries, not asynchronously during a bounded squaring batch. This exchanges unauthenticated Init1 payloads only: no identity trust, echo-cookie authentication, key activation, or live transport. New CTest exercises transitions, duplicate/replacement rejection, cancellation, exact reply binding, deadline, restart, error and clock rollback. Source-only, not built or run; private runner and production untouched.


## EAX-authenticated receive admission and replay integration (source only)

Added a serialized SessionReceiver owning one direction's session material and per-type replay windows. Uses only session EAX; rejects dummy-key and cleartext paths. Admission callback runs synchronously only for fresh authenticated data, and replay state commits only after admission succeeds, so a full queue does not consume a packet's sequence. Authenticated duplicate/old status is distinct from a failed tag, no redispatch, scratch plaintext is wiped after callback. Active reinitialization is rejected; owner must establish a distinct new key on teardown/reset, select valid candidate generation and peer endpoint, and choose reliable ACK policy outside this component. Callback must not reenter and must copy accepted data. No socket, retransmission, command assembly or live connection integration; no claim that full transport replay semantics are established. New CTest covers backpressure/retry, duplicate, forged tag, wrong generation, per-type lanes, old packets, bootstrap/plaintext separation and reset. No build/test execution or production changes.


## Staged session EAX sender (source only)

Added a serialized session sender with per-type outgoing sequences and explicit starting command ID (zero, legacy client 1, modern client 2 after clientek). Single bounded pending ciphertext, no resealing while transport is blocked, active reinitialization rejected, invalid sizes/flags rejected before reservation, terminal reset on crypto failure/exhaustion. Caller owns peer trust, distinct negotiated keys, transport and reliable queue reservation/copy before send; mark_sent only after acceptance. No automatic retries, no bootstrap or plain path, no UDP integration. Added CTest covering starting IDs, pending exact bytes, decrypt, sequence lanes, invalid input and reset. Also observed existing commit cd92d14 adding deterministic independent replay model coverage (24,576 trial iterations across six widths), preserved without modification. No tests run; runner gate unresolved.


## Reliable normal-command send owner (source only)

Composed SessionSender and RetransmitQueue with fixed queue capacity, one reserved pending slot, a synchronous non-reentrant transport callback, immutable initial/retry ciphertext and timer start only after accepted transport send. One datagram per poll, due retries prioritized, independent 30-second unsent and sent lifetimes, fail-closed on clock regression, transport fatal error or queue inconsistency. Only fresh session-EAX-authenticated normal ACKs may remove outstanding commands; ACK-low and bootstrap are excluded. Explicit conservative restriction: no command sequence generation >0 until 16-bit wire ACK cross-generation association is verified; session owner must reconnect with a distinct key before reuse. This limits long-lived compatibility and is not a permanent protocol solution. No actual UDP or full connection integration, no proof of peer trust, and caller must keep ACK dispatch on SessionReceiver's admission path. Added CTest with synthetic encrypted ACK, backpressure, exact retries, forged/duplicate ACK and timeout/reset. No build/test execution or production changes.


## Bounded single-row TeamSpeak command text codec (source only)

Independent header-only command escaping/unescaping and single-row serializer based on managed TsString and TsCommand. Preserves valid UTF-8 bytes and the nine managed ASCII escape mappings; caller validates UTF-8. Strict lowercase ASCII names and keys, rejects duplicate keys, NUL and unsupported control bytes, maximum 64 fields and 65536 encoded bytes; preflights output capacity and syntax before writing, without heap allocation or trailing NUL. Supports the clientinitiv parameter shape and escaped command values; multi-row, options, raw command and full parser are intentionally not implemented. New CTest covers exact escape table, synthetic clientinitiv, separator injection, byte preservation, malformed escapes and atomic short output. No crypto dependency, no command dispatch or live transport. Source-only; no build or test run, runner and production untouched.


## Source review corrections and runner evidence (source only)

Re-read actual managed TsCrypt identity load/export offset handling, security score and cursor behavior, InitVersion, packet counter startup and native headers/crypto interfaces. Confirmed the recent native bootstrap ACK helper and borrowed DatagramView names exist and managed official identity imports set both offsets to the encoded offset. Fixed a concrete packet boundary flaw: unknown Direction enum values could previously fall into the five-byte header path and encode a partially specified header or parse as a valid shape. Encode/parse now reject invalid directions before access or mutation; tests cover unchanged output and valid-shaped input rejection. CommandAssembly now rejects an unencrypted flag before queue/ACK mutation, with regression case. Added explicit offset-56 identity score fixture matching the managed reference. Source audit is not a compiler/test pass.

Runner evidence correction: existing successful private run 49598720618, job 152735779287, explicitly logs Runner name 'mssv-prod-radio' and passed the self-hosted name and IP (92.42.207.7) assertions before the offline build. The current workflow routes via label mssv-r57u-vps2-offline and separately asserts the runner name and IP; a routing label need not match a runner name. This reconciles the historical apparent naming discrepancy, not current registration or availability. The unchanged workflow blob f99cb665314e09bb6366e981ceb5bc39fc1052e4 and trigger blob 693127950710d04752ebf5f329e869e4bfb8d706 still pin source 0c6f54e51c087a563109d6b10e4cae8d4991208f. New execution remains blocked by the earlier tool security restriction on runner request writes; no alternate route, no workflow or trigger mutation, no new build/test, no production changes. An authorized operator must resolve that execution permission and use the exact reviewed source pin while retaining all existing isolation and resource gates.


## Optional modern Edwards key derivation backend (source only)

Selected libsodium's documented low-level Edwards25519 point/scalar API rather than writing secret-dependent curve arithmetic or substituting OpenSSL Ed25519 signature/X25519 APIs. Reference: https://doc.libsodium.org/advanced/point-arithmetic . New MSSV_ENABLE_TS_ED25519 is OFF by default and requires MSSV_ENABLE_TS_CRYPTO plus already installed pkg-config libsodium >=1.0.18; no automatic download, installation or fallback. Backend clamps then reduces raw 32-byte little-endian scalars before no-clamp multiplication, derives each license round as [hash]block point + parent, and hashes compressed shared point with SHA512. Canonical/non-small-order validation plus explicit [L-1]P+P=identity check guards older libsodium mixed-order validation behavior. Empty chains are refused for key derivation, and the backend is intentionally stricter than managed parsing. Temporary scalar is noncopyable and wiped; generation uses library RNG. Independently calculated public synthetic point/chain/shared-hash fixtures with elementary Edwards arithmetic (not a project build/test); public root checked to be in prime-order subgroup. Added optional native CTest and one managed NUnit case using actual Licenses.DeriveKey. No proof of parity, peer trust, expiry policy, or integration into handshake. Dependency presence on authorized runner is unknown; before activation, verify installed version and run both reference suites on authorized runner, retain isolation, and do not install dependencies without permission. No new runner request, private workflow change, or production modification.

## Pinned modern license proof and time gate (source-only)

`verify_pinned_license` checks the presented P-256 DER against an independently provisioned endpoint public point, parses the exact license bytes, rejects empty chains and blocks outside their inclusive validity interval using explicit caller-supplied Unix seconds, and verifies the ECDSA proof over those same bytes. Failure clears the chain. This deliberately tightens managed `CryptoInit2` (which verifies a proof under the presented key and does not check validity time). A pin must not be obtained from the same untrusted handshake. A trusted wall clock, provisioning/rotation policy, Edwards chain validation, peer possession/key confirmation and session lifecycle remain separate gates. The fixture covers a two-block validity intersection, bounds, mismatched pins, self-consistent substitute key/proof, tampering and signed empty chains. No build/test execution, live connection or release is claimed.
