# MSSV TS3AudioBot — Full Native C++20 release roadmap

Canonical living checklist for PR #18 / `mssv/prod-native-session-port`. Created 2026-12-26 at R123 source baseline.

## Rules of completion (mandatory)

- Source-first owner direction of 2026-12-25 governs: preserve managed references; complete source before isolated qualification; no hosted CI, production, workflow or runner changes during source work. No new branches without necessity. Final normal service and every deployable worker must be native C++20 without CLR/CoreCLR/dotnet/Mono. External native programs/libraries are allowed if explicitly inventoried and qualified; reference tools may run separately, never in the deployed normal path.
- A checked **source** milestone means its stated narrow source scope was reviewed, committed and branch HEAD verified, with fixture source and inventory updated where applicable. It does NOT mean compiled, tests passed, full parity or production-ready. Never check a qualification/release milestone on source evidence alone.
- For each future increment: read this file and the latest inventory; verify PR head; choose the next unchecked dependency-ready item; implement, review scope, add fixtures, record limitations, commit on this branch with exact-head lease; verify commit/head; update this checklist and inventory with evidence. If incomplete, leave box unchecked and record partial progress. A follow-up documentation commit may record the code commit SHA. Keep future stage IDs stable; use substeps or Rxxx.a if split, and record rationale. Never tick a stage merely because time passed.
- Qualification evidence must identify exact source SHA, artifact digest, environment, options, case counts, result, exclusions and run link. Any changed code must be requalified as required; stale evidence cannot close a new candidate. Reopen boxes if a regression invalidates their acceptance. Release gates cannot be bypassed by marking an issue done or changing scope without owner approval.
- Source checklist ticks are not a migration percentage. `MSSV_FULL_NATIVE_SOURCE_INVENTORY.md` is the authoritative 392-path audit; every original path must receive a documented native equivalent, reconciled non-runtime role, or explicitly approved retirement. Do not equate adding lines or removing managed source with progress. All tests must remain traceable.
- Release actions (merge, tags/releases, live data conversion, rollout, production changes) require explicit owner approval and passed dependency gates. No scheduled/background execution is implied. Any blockers remain visible. Exact performance budgets, target architecture/platform matrix, canary scope, observation window and version/tag are owner-approved before qualification/release; do not invent them.

## Baseline and evidence

- Code baseline: `427f1960609aa5a85dd47d86e2ed4555c9809c97` (R123); PR #18 open draft, unmerged; 364 commits, 483 changed files, +66,497 / -668 at that code baseline (before this documentation commit).
- 392/392 reference paths mapped, 0 unmapped; 123 standalone/source-reconciled, 132 partial, 137 older mixed requiring audit (31.38%, 33.67%, 34.95% respectively, NOT production readiness).
- [Latest recovered successful historical run 49881215034](https://github.com/mssvir/mssv_private/actions/runs/49881215034) pins `add81bb`, not R123: 35 native CTest targets, 9 collector tests, 38 FFmpeg and 128 other managed tests (210 total), 4 matching synthetic ABBA samples; 2 external YouTube tests excluded, Ed25519/sanitizers OFF. Job `managed` success verified 2026-12-26. No current-HEAD build/test evidence established. Prior performance evidence is not whole native daemon parity.
- Previous authorized runner registration access restriction and old source pin must be resolved at R164. No alternative hosted runner or deployment. Current source work remains unqualified. See [inventory](MSSV_FULL_NATIVE_SOURCE_INVENTORY.md) and [production port context](MSSV_PROD_NATIVE_PORT.md).

## Recorded source increments R112–R123 (narrow scope only)

- [x] **R112** — Local named playlist item rename/delete/clear. Source commit [`f5ac48f`](https://github.com/mssvir/TS3AudioBot/commit/f5ac48f952605e88bd115313767a5750f06da013); implementation record only, no current runtime qualification.
- [x] **R113** — Local playlist merge with bounded capacity and publication gate. Source commit [`c38f955`](https://github.com/mssvir/TS3AudioBot/commit/c38f955eb16197515a76552947d7538d50cd82a8); implementation record only, no current runtime qualification.
- [x] **R114** — Session/revision-bound playlist deletion confirmation. Source commit [`395617e`](https://github.com/mssvir/TS3AudioBot/commit/395617e023f3db779c93dc8e075cecd474e6e9d3); implementation record only, no current runtime qualification.
- [x] **R115** — Generation-bound pause/resume and fixture reconciliation. Source commit [`f620c39`](https://github.com/mssvir/TS3AudioBot/commit/f620c3923ad33df7471b6ff369cae320bfd5e19c); implementation record only, no current runtime qualification.
- [x] **R116** — Local next/previous with per-index grants. Source commit [`26c99ec`](https://github.com/mssvir/TS3AudioBot/commit/26c99ec34f4edef164b9926c121048f32031c626); implementation record only, no current runtime qualification.
- [x] **R117** — Bounded local seek (0–600 whole seconds). Source commit [`4681bba`](https://github.com/mssvir/TS3AudioBot/commit/4681bbad0b21b2c06df2f256d2aa18cde0b50c86); implementation record only, no current runtime qualification.
- [x] **R118** — Local volume (integer 0–100), retained in memory. Source commit [`f816a6f`](https://github.com/mssvir/TS3AudioBot/commit/f816a6f2e3a4d4a824eb9b66557abdce11e56667); implementation record only, no current runtime qualification.
- [x] **R119** — Finite pinned HTTPS descriptor admission. Source commit [`53dabfe`](https://github.com/mssvir/TS3AudioBot/commit/53dabfe5eb0c064ad08d2bf260df45be0857ec45); implementation record only, no current runtime qualification.
- [x] **R120** — Opt-in finite remote autoplay on shared worker. Source commit [`38b37f4`](https://github.com/mssvir/TS3AudioBot/commit/38b37f47cbc7fbed31bd291fb872ec4db2ea03fa); implementation record only, no current runtime qualification.
- [x] **R121** — Bounded ICY ingress, framing and backpressure. Source commit [`824e1a8`](https://github.com/mssvir/TS3AudioBot/commit/824e1a8ea3806fce468da60d50e7935a610d703b); implementation record only, no current runtime qualification.
- [x] **R122** — Pinned ICY shared poll and bounded retry; static follow-up. Source commit [`d2fc9da`](https://github.com/mssvir/TS3AudioBot/commit/d2fc9da02bb1af3ed8ecb8916a672be886c3bdcc); implementation record only, no current runtime qualification.
- [x] **R123** — Finite unencrypted pinned MPEG-TS HLS autoplay. Source commit [`427f196`](https://github.com/mssvir/TS3AudioBot/commit/427f1960609aa5a85dd47d86e2ed4555c9809c97); implementation record only, no current runtime qualification.

Earlier R1–R111 evidence is retained in the inventory and PR; no blanket retrospective checkmark for full migration or qualification. All remaining gaps from prior stages are explicitly carried forward.

## Remaining checklist — source, qualification and release

### A — Media and source routing

- [ ] **R124 — YouTube/yt-dlp.** Acceptance: Complete bounded native process invocation, output/schema, canonical IDs, search, audio-only selection, cancellation, errors, trusted executable and provider registration; no shell, arbitrary arguments or credential leakage. Evidence: partial; R124.a below. Parent remains unchecked.
  - [x] **R124.a — Metadata adapter and quiet capture (source scope).** Evidence: [`c4bd3a5`](https://github.com/mssvir/TS3AudioBot/commit/c4bd3a552c23ba679da9f6b1cc4cecd20633f9c1); `native_ytdl_backend.h`, `native_ytdl_capture.h`, offline `native_ytdl_backend_tests.cpp`, CMake and inventory. Source reviewed, committed and HEAD verified; no build or execution.
  - [ ] **R124.b — Trusted owner integration and remaining provider behavior.** Actual bounded resolver-worker registration, admitted executable/dependency and descendant egress enforcement, safe direct-download custody and thumbnail, cookie/JS and error compatibility; explicitly resolve Python/JS dependency against final native policy. Evidence: pending.
- [ ] **R125 — Live HLS and remote concurrency.** Acceptance: Rolling manifest/segment scheduling, sequence/discontinuity, bounded buffers, cleanup, retry, per-origin and global credits; multi-bot fairness and no dedicated network thread per bot. Add master variants, fMP4/encryption only as required by audited reference behavior and authorized policy. Evidence: pending.
- [ ] **R126 — Metadata and now playing.** Acceptance: ICY StreamTitle, ID3/audio tags, duration, artwork and Unicode; generation-bound event, safe channel/chat/API publication and bounded cache. Evidence: pending.
- [ ] **R127 — Resource cache.** Acceptance: Typed cache keys, expiry, negative cache, quota, eviction, isolation, cancellation; no stale signed URL reuse. Evidence: pending.
- [ ] **R128 — Remote source and egress policy.** Acceptance: Trusted provider discovery, DNS/IP/IPv6 rules, per-hop redirect and origin approval, TLS/cookies/headers/expiry, no private destination or untrusted FFmpeg URL bypass; explicit compatibility and egress restrictions. Evidence: pending.
- [ ] **R129 — Remaining resource providers.** Acceptance: SoundCloud, Bandcamp, Twitch, generic local/HTTP/radio, playlist and directory discovery, matching priority, search/thumbnail; compare every resolver and native registration. Evidence: pending.
- [ ] **R130 — Remote commands and queue integration.** Acceptance: Authenticated play/add/search, local and remote resolution, named lists, history, async tickets, revalidation, metadata, cancellation and ownership in one path. Evidence: pending.
- [ ] **R131 — Playback command parity.** Acceptance: Seek/duration, configured gain/defaults/max rights, mute, pause/idle resume, next/previous, loop/shuffle/random, queue operations, song info and hooks; retire temporary files safely; close R112–R123 narrow gaps. Evidence: pending.

### B — TeamSpeak, audio and core runtime

- [ ] **R132 — Transport negotiation parity.** Acceptance: Legacy/modern Init1, puzzle, fragmented/compressed negotiation, clientek retransmission, counters, trusted identity/pins and no downgrade; exact TSLib Full/generated protocol surface. Evidence: pending.
- [ ] **R133 — Reliable transport and recovery.** Acceptance: Normal/low ACK, retries, ordering/replay, fragments, ping/pong, deadlines, epoch isolation and reconnect/backoff; IPv4/IPv6/address resolution as reference requires. Evidence: pending.
- [ ] **R134 — Client and channel state.** Acceptance: Complete typed notifications, snapshots, cache invalidation/resync, connection metadata, authenticated channel/client/group commands and ServerQuery compatibility where required. Evidence: pending.
- [ ] **R135 — Voice and whisper.** Acceptance: Outgoing and incoming codecs, targets/group whisper, permission, consent, replay/identity, mixing/jitter, sender retirement, audio routing and strict epoch boundary. Evidence: pending.
- [ ] **R136 — Native audio engine parity.** Acceptance: PCM, Opus, volume/mix/encode/decode, framing, clock/position, EOF, backpressure, seek, HLS/ICY behaviors and cleanup; retain reference PCM conformance cases. Evidence: pending.
- [ ] **R137 — Shared scheduling and process lifecycle.** Acceptance: Bounded worker queues, fairness, timers, event readiness, FFmpeg/yt-dlp supervision, group/job cleanup, resource credits, graceful stop, cancellation races and failure handling. Evidence: pending.
- [ ] **R138 — Bot lifecycle and multi-bot management.** Acceptance: Full Core/Bot/BotManager, create/start/stop/restart/delete, automatic connect/reconnect, templates, dependency ownership, session isolation and shutdown. Evidence: pending.
- [ ] **R139 — Service entrypoint and configuration.** Acceptance: Native CLI, TOML/config precedence/defaults/reload, existing bot.toml compatibility, identity and secrets, localized diagnostics, logging, service startup and recovery; explicit supported platform abstractions. Evidence: pending.

### C — Commands, rights, persistence and API

- [ ] **R140 — Parser and command dispatcher.** Acceptance: Complete AST/errors, aliases/lazy/nesting, overload/type conversion, filters/tail strings, execution contexts, resource result handling and legacy text formatting. Evidence: pending.
- [ ] **R141 — Full rights engine wiring.** Acceptance: TOML rights/compiler, inheritance/groups, matching identity/channel/group evidence, session/API contexts, reload and deny by default; all side effects revalidate before commit. Evidence: pending.
- [ ] **R142 — MainCommands and command catalog.** Acceptance: Close remaining bot/admin/playback/playlist/history/config/session/help/version commands, aliases and exact result/error semantics; parity matrix per command. Evidence: pending.
- [ ] **R143 — Sessions and message routing.** Acceptance: Session ownership/timeouts, text/private/channel/server reply formatting, long-text behavior, language packs, confirmation and rate limit; no cross-user leak. Evidence: pending.
- [ ] **R144 — Native persistent store.** Acceptance: Schema/versioning, transactional writes, locks, recovery, corruption, concurrency, permissions, backup and restore, history and ranking atomicity. Evidence: pending.
- [ ] **R145 — Playlists and history parity.** Acceptance: Legacy playlist formats/JSPF, CRUD/rename/merge, reorder/shuffle/loop, history query/rank/time/metadata; migration round-trip and zero silent truncation. Evidence: pending.
- [ ] **R146 — LiteDB and legacy migration tooling.** Acceptance: Offline read/export/import on copies, schema/ID/UID/timestamp/credit/playlist/token mapping, checksums/counts, dry-run, idempotency, rejected rows and reverse/rollback format; no live data. Evidence: pending.
- [ ] **R147 — Native Web/API runtime.** Acceptance: HTTP lifecycle, exact routes and JSON/error/status/time formats, command dispatch, auth/token scopes, CORS, resource bounds, TLS or documented trusted proxy, request cancellation. Evidence: pending.
- [ ] **R148 — Dashboard and API compatibility.** Acceptance: Static UI, OpenAPI/command documentation, current song/queue/playlist models, panel/automation client contract, content types and safe file serving. Evidence: pending.
- [ ] **R149 — Secrets, config and data security.** Acceptance: Owner-only secret files, key storage/rotation, logging redaction, path confinement, access policy, startup fail-closed and atomic migration; threat review. Evidence: pending.

### D — Plugins, services and reference closure

- [ ] **R150 — Native plugin runtime.** Acceptance: Registration/discovery, static or native ABI lifecycle, permissions, isolated events/timers, unload/cleanup, migration of plugin configs and unsupported managed plugin behavior; no CLR. Evidence: pending.
- [ ] **R151 — Ranking and storage.** Acceptance: Rank/XP/time/credit, exact threshold and midpoint semantics, authorized atomic edits, daily statistics, groups and legacy LiteDB import. Evidence: pending.
- [ ] **R152 — Ranking moderation and onboarding.** Acceptance: AFK/admin/welcome/onboarding/localization, consent, channel/member actions, scheduling, reports and authorization. Evidence: pending.
- [ ] **R153 — Channel and user utilities.** Acceptance: AutoChannel, ChannelChecker, AloneMode, OnlineCounter, obsolete channel controls, activity/KB DB/welcome; retain compatible behavior or explicit owner-approved retirement. Evidence: pending.
- [ ] **R154 — External and media plugins.** Acceptance: Cryptoz, game server, Watchparty, external ChatGPT, BetterYT, nowPlaying/YouTube metadata; bounded HTTP, credentials, events and error handling. Evidence: pending.
- [ ] **R155 — Core helpers and service features.** Acceptance: Dependency injection replacement, scheduling, caches, system monitoring/stats, images, localization, utility algorithms and platform abstractions; check all remaining TS3AudioBot helpers. Evidence: pending.
- [ ] **R156 — Full C# path audit.** Acceptance: Reconcile every one of 392 reference rows incl. TSLib Generated/Query/compat, plugin, tests/conformance/validation. Record exact C++ replacement, owner wiring, compatibility evidence and any approved non-runtime-only disposition; no unknown rows. Evidence: pending.
- [ ] **R157 — All reference tests and fixtures.** Acceptance: Port/reconcile all managed tests, golden vectors, conformance tooling and external integrations; document test inventory, expected skips and coverage gaps before source freeze. Evidence: pending.
- [ ] **R158 — Source closure review.** Acceptance: Resolve all source partials, legacy mixed rows, TODOs that affect release, default-off experimental paths and incompatible provisional limits. Review native error, cleanup and security paths. Freeze candidate only when G1 passes. Evidence: pending.

### E — Build, packaging and qualification preparation (source first)

- [ ] **R159 — Linux portability and native packaging source.** Acceptance: CMake/toolchain, Linux x64 and required architectures, distro baseline Debian 12, pinned FFmpeg/libopus/OpenSSL/libsodium/libcurl and others, service unit, config/data layout, permissions and dependency manifest. Evidence: pending.
- [ ] **R160 — Windows native portability and packaging source.** Acceptance: C++20 MSVC/Clang, Winsock, process Job Objects, timers/events/filesystem, storage/locking, FFmpeg/Opus/crypto/curl equivalents, service/console installer and shutdown; no POSIX fallback pretending to be Windows. Evidence: pending.
- [ ] **R161 — Deployment/rollback tooling source.** Acceptance: Versioned immutable artifacts, upgrade/downgrade and offline migration tooling, backups, compatibility manifest, atomic switch, health checks and rollback scripts; no execution against production. Evidence: pending.
- [ ] **R162 — Qualification harness and reproducibility.** Acceptance: Isolated runner orchestration, exact commit and dependency pins, test manifest, managed-reference comparison tooling, synthetic endpoint fixtures, artifact hashing, SBOM, licenses and receipts; no hosted CI. Evidence: pending.
- [ ] **R163 — G1 — Source closure and freeze.** Acceptance: All R124–R162 source gates complete; all 392 rows reconciled, no hidden runtime reliance or default fallbacks, owner-reviewed exceptions only; exact candidate SHA and source review. No qualification dispatch before this gate. Evidence: pending.

### F — Isolated validation (only after G1)

- [ ] **R164 — Authorized runner preflight.** Acceptance: Resolve runner access and stale source pin using authorized self-hosted isolated environment only; record OS/arch/toolchain/FFmpeg/crypto/deps, isolation/no-prod attestation, cleanup and candidate SHA; do not modify production or private workflow without approval. Evidence: pending.
- [ ] **R165 — Linux build gate.** Acceptance: Clean C++20 Debug/Release, all intended options including modern Ed25519 ON and OFF rejection paths; warnings/errors, link, loader/ABI and exact artifact digests. Evidence: pending.
- [ ] **R166 — Windows build gate.** Acceptance: Clean native Windows release/debug builds with pinned deps, service packaging and OS lifecycle smoke; run on authorized isolated Windows environment. Missing runner blocks this gate. Evidence: pending.
- [ ] **R167 — Unit/conformance gate.** Acceptance: Run all mapped native tests and fixtures, managed reference oracle in isolated tooling only (exact 6.0.36 where needed), include external tests separately; record case counts/results and resolve failures. Evidence: pending.
- [ ] **R168 — Protocol and security qualification.** Acceptance: Synthetic and authorized isolated legacy/modern TS peers, real voice/whisper, handshake and recovery, rights/API/secret/path/SSRF review, negative cases, fuzzing and ASan/UBSan/TSan as applicable; no unresolved release-blocking findings. Evidence: pending.
- [ ] **R169 — Functional integration and external providers.** Acceptance: Multi-bot end-to-end lifecycle, commands, audio, playlists/history, web/panel and plugins, local/radio/ICY/HLS and actual YouTube/yt-dlp and other supported providers; qualified endpoint/credentials only; no silently skipped promised feature. Evidence: pending.
- [ ] **R170 — Data migration and restore qualification.** Acceptance: Representative anonymized/synthetic copies of legacy stores and configs; compare counts, IDs, money/credit, timestamps, auth and history; rehearsal backup, upgrade and rollback; corruption/failure injection. Evidence: pending.
- [ ] **R171 — Reliability and capacity qualification.** Acceptance: Target bot fanout, shared thread/fd limits, resource exhaustion, soak (24h/72h proposed), disconnect storms, media failures, graceful restart, cleanup, no growth/leaks/orphans or stale audio. Evidence: pending.
- [ ] **R172 — Performance and optimization.** Acceptance: Compare whole native service versus managed baseline with equivalent work, PCM/packet identity, same fanout/limits, dedicated cgroup/job accounting incl. child processes; CPU, RAM, p95/p99 latency, glitches, thread/fd counts and startup; ABBA repeats. Owner agrees on measurable targets, no unsupported savings claims. Evidence: pending.
- [ ] **R173 — Regression remediation and final candidate.** Acceptance: Fix all blocking issues; repeat affected and required full suites on exact final code; record candidate digest, run IDs and reproducible evidence, not merely previous-SHA success. Evidence: pending.
- [ ] **R174 — G2 — Qualification signoff.** Acceptance: All R164–R173 pass on intended platforms, no unresolved critical/high release risks; supported features match approved matrix. Explicit acceptance of any scoped exclusions. Freeze qualified commit/artifact inputs. Evidence: pending.

### G — Release candidate, rollout and publication

- [ ] **R175 — G3 — Native dependency and artifact gate.** Acceptance: Produce reproducible Linux and Windows packages from qualified SHA; verify SBOM/licenses/hashes/signature, native dependencies, clean install on hosts with no CLR/Mono/dotnet installed, no managed worker/hidden dynamic load, process-tree inspection and runtime smoke. Evidence: pending.
- [ ] **R176 — G4 — Upgrade and rollback rehearsal.** Acceptance: Install/upgrade/restore/downgrade in isolated staging with representative data, health checks and outage budget; immutable rollback version + tested backup; protect old store until approved migration. Evidence: pending.
- [ ] **R177 — Release approval and PR merge.** Acceptance: Provide owner with evidence, residual risk, migration runbook, release notes, change scope and rollback criteria; explicit approval before merge/tag/production actions; PR #18 fast-forward/merge policy and final SHA verified. Evidence: pending.
- [ ] **R178 — Controlled rollout / canary.** Acceptance: Only after owner approval, stage exact artifact on limited production scope, preserve rollback and existing data, monitor voice/API/errors/CPU/RAM, stop or roll back on agreed thresholds; record approval, scope and outcome. Evidence: pending.
- [ ] **R179 — Stable publication.** Acceptance: After canary acceptance, owner-approved stable tag/release, signed/hash-verified artifacts, changelog, upgrade/rollback guides and approved rollout to remaining scope; independently verify released artifact matches qualified code. Evidence: pending.
- [ ] **R180 — Post-release acceptance and closure.** Acceptance: Verify operational stability, monitoring and incident/rollback readiness during agreed observation window; record final acceptance. Managed references may only be removed or archived with separate approval after parity, data migration and rollback gates; not required to run native. Close roadmap only when all gates pass. Evidence: pending.

## Active checkpoint

- Next: **R124.b** (parent R124 remains open). Continue source-only on existing PR; first read current HEAD and inventory.
- R124–R163: 40 planned source/preparation milestones. R164–R180: 17 validation/release milestones. 57 remaining as of R123. IDs are planning checkpoints, not estimates of effort or dates.
- Completion record template: `ID | source SHA | checked scope | fixture files | qualification run/artifact (if applicable) | limitations | next unchecked item`.
- Status change log: 2026-12-26 — initial roadmap created at R123; source-only records R112–R123 checked, all 57 future milestones unchecked. No code change, build, workflow/runner dispatch, production action or release.
- Status change log: 2026-12-26 — R124.a committed and HEAD verified at `c4bd3a552c23ba679da9f6b1cc4cecd20633f9c1`; scoped source substep checked, parent R124 and all 57 remaining top-level milestones unchecked. No qualification, workflow dispatch or production action.
