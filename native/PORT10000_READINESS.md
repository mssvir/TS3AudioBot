# Native service: port 10000 release gates

Status: **NOT READY FOR DEPLOYMENT**. This document records source-derived
compatibility requirements and a release sequence. The latest isolated
Daemon build validated source `f7a664e26cbd9396210e6a68a853c3eb0e6cf00d`
on 2026-12-20 in private run 50671498250. The earlier live audio result
applies to source `3d7561fd20d580c55969c01443226d6db696ac68`.

## Incremental hybrid release track

The owner requests a staged C#/.NET + C++ migration rather than waiting
for complete standalone daemon parity. The standalone replacement remains
NOT READY; its missing managed features need not block an independently
qualified hybrid release.

Reuse the production-compatible .NET 6 / LiteDB 5.0.17 integration work
in draft PR #18, not a fresh port or wholesale merge of experimental
protocol work. Its current FfmpegProducer still selects Managed; the
native factory and verified library loader are experimental. The first
release candidate should be narrowly scoped to the FFmpeg process backend
behind explicit service-level selection, with Managed as the default and
rollback selection. Keep the existing API, panel, identity, rights, database,
playlist, history, presence and voice connection owner unchanged. Never
start a parallel voice connection using the same production identity.

Reuse prior exact-revision managed/native PCM parity and resource evidence
where fingerprints match. The older ABBA measurements did not establish
a repeatable overall CPU or RAM reduction. Before activation, qualify the
actual selected library and runtime dependencies, production-compatible
publishable managed package, real source compatibility, start/stop/seek/
reconnect and cleanup, rollback, and service/panel health. Do not retry
through the managed backend after an ambiguous native start; require
confirmed cleanup before a new process or restart. Measure full-service
resources including FFmpeg under matched workloads.

Subsequent independent steps may connect the native PCM/gain/Opus path,
then the native scheduler and shared reactor, and eventually the native
voice transport through a single-owner connection interface. Each step
requires its own managed compatibility and rollback evidence; passing
standalone CTests is not proof of integration. Keep the complete native
daemon as a parallel development target rather than a prerequisite for
the first hybrid release. This is a release strategy update only, not a
claim that a hybrid binary is published or activated.

## What exists

The standalone `mssv_native_playback_client` accepts a single IPv4 voice
endpoint, a handshake profile, FFmpeg and a local media file. It has no HTTP
listener, durable multi-bot management API or panel-compatible command
dispatcher. Its CLI voice destination port is not the HTTP service port.
Do not start this executable as a drop-in replacement for the existing API.

The pinned source passed 28 selected isolated CTest targets, eight
Python receipt tests and the Debian 12 ELF version gate. These include
modern key support, shared-worker audio, reconnect, fanout, authenticated
permission catalog handling and local Opus receiver admission.
No performance advantage over the existing full service has been established.

The earlier pinned live run 50515554659 confirmed both native sessions'
channel snapshots and sender transport completion in channel 401, but the
receiver decoded zero packets. The scoped receiver subscription and
fail-closed revocation candidate subsequently passed the independent
live PCM and reconnect proof on the approved TeaSpeak test channel.

**Live evidence, 2026-12-19:** private Actions run 50517790086, job
155876110548, source `3d7561fd20d580c55969c01443226d6db696ac68`,
playback artifact 17321123979, archive SHA-256
`9775ea4889184b4841c21103c4704d96bb657550439676460ad25e792ca1165e`.
Both attempts completed with 800 contiguous authenticated voice packets,
zero cleartext packets, 3,072,000 decoded PCM bytes per attempt, minimum
tone correlation 0.999923 and maximum silence RMS ratio 0.000000.
The decoded PCM SHA-256 matched across the two attempts. Sender and
receiver reconnect, expected sender UID/channel, process/socket cleanup
and run-scoped receiver identity cleanup all passed. This is measured
single-stream live audio evidence, not a human listening assessment or
a full-service deployment test.

The live workflow's existing log allowlist did not emit the new explicit
subscription marker. The pinned receiver's readiness marker is gated by
successful subscription in source; future receipt verification must
require the separate subscription marker too. No security gate may be
relaxed. No concurrent live multi-bot, full-service API, storage or
resource comparison is established by this result.

## Compatibility inventory (existing sources, not new guarantees)

Source references:
- `TS3AudioBot/Web/WebServer.cs`: maps the API at /api, configures address
  and port, serves WebInterface when configured.
- `TS3AudioBot/Web/Api/WebApi.cs`: command AST, authorization, errors,
  body and response serialization.
- `TS3AudioBot/MainCommands.cs`: bot lifecycle and playback commands.
- `WebInterface/src/ts/Api.ts`, `ApiObjects.ts`, and
  `Model/BotStatus.ts`: browser request grammar and expected data.

The bundled browser uses GET, including state-changing legacy commands.
It constructs path segments with encodeURIComponent, escapes parentheses
inside values and represents nested commands by literal parentheses.
Bot selection is /api/bot/use/{id}/(/command/...). Preserve decoding
boundaries, nested command semantics and per-bot authorization, rather
than introducing an incompatible new JSON-only endpoint.

| Operation or property | Baseline source behavior / client expectation |
|---|---|
| /api/bot/list | Array including configured offline and running bots; Id (nullable), Name (nullable), Server, Status |
| /api/bot/use/{id}/(/bot/info) | Selected bot info with the same fields |
| /api/bot/info/template/{name} | Running or offline template info |
| Status | Browser enum: Offline=0, Connecting=1, Connected=2 |
| /api/bot/use/{id}/(/song) | Title, Source, Length, Position, Paused; exact no-song representation and time units require baseline fixtures |
| Play and pause | Argumentless `play` resumes an existing playback or asks the playback manager to play the queue. `pause` toggles. `play` also accepts URLs or resolved resources with attributes. |
| Seek | Accepts seconds, minute/second notation and hour/minute/second notation. The player rejects positions outside zero through the current duration. |
| Repeat and random | Repeat modes are off, one and all. Random has on/off controls and string or integer seed inputs. |
| Stop and volume | Characterize response bodies, state transitions and volume permission limits with managed fixtures. |
| Lifecycle and settings | bot connect template/to, bot disconnect, bot move/name/save; settings get/set/create/delete; characterize actual panel use and rights |
| Nested commands | xecute and json merge are used by browser helper functions; characterize ordering, error and result semantics |
| Auth | BASIC user UID:token, anonymous requests governed by config and command rights; preserve authorization, not merely token parsing |
| Success | HTTP 200 JSON (or stream for DataStream), HTTP 204 with empty body when appropriate |
| Errors | ErrorCode, ErrorName, ErrorMessage, optional help fields; 401 unauthorized, 403 missing rights, 400 argument errors, 404 unknown function, 422 command errors, 500 internal errors; characterize exceptional paths separately |

Do not assume the bundled browser is the entire MSSV panel contract. Before
any switch, obtain a redacted inventory of actual panel calls and baseline
responses from an authorized isolated fixture. Never include real tokens,
passwords, server pins, customer identities or addresses in committed tests.
Preserve existing behavior that callers depend on while treating authentication,
rights, proxy trust, parsing limits and sensitive log handling as security
requirements, not permission to replicate unsafe defaults.

## Active bot directory (experimental control-plane seam)

The bounded NativeBotRegistry registers stopped transports in the existing
shared poll set, owns only non-secret display metadata, resolves active
numeric IDs and exact profile names, and requires a generation for deferred
operations. Releasing an ID requires a stopped, unleased transport, no
abandoned request, and the caller's verified media/binding cleanup. Closing
admission prevents new registrations and starts; callers still own shutdown
and cleanup. This seam exposes nullable name/server and the managed numeric
status values, but a worker lease produces unknown status rather than a false
Offline report. It is not a public API, profile store, daemon or auth layer;
offline templates and actual managed serialization parity remain open.
The existing driver test target exercises two registered loopback transports,
duplicate names, ID reuse, stale generation rejection and cleanup admission.

The read-only NativeBotCatalog projection now combines active snapshots with
caller-provided offline template metadata, following the source-derived
managed bot/list group order (named active, unshadowed templates, unnamed
active). Active bot metadata wins over a same-name template. The projection
supports active ID and template lookup, preserves nullable fields and numeric
status values, and rejects duplicate or malformed inputs, overflow and
unknown leased status without partial output. Names are exact and
case-sensitive; empty offline template names are rejected conservatively.
The template input is not yet a persistent profile store. No HTTP endpoint
is implemented, and no unauthenticated access or mutation path is introduced.
A bounded, two-pass NativeBot JSON serializer now emits list and individual
BotInfo bodies with Id, Name, Server and Status, preserving nulls and numeric
enum values. It escapes JSON strings without heap allocation and rejects
invalid metadata, unavailable snapshots and insufficient buffers before
writing any body bytes. The independent literal fixtures are based on
BotInfo and the Newtonsoft settings in Web/Api/JsonObject.cs; they are not
a captured panel response or a managed runtime differential test.
Inputs and output must be disjoint; no authorization, route parsing, HTTP
listener or persistence is introduced by this serializer.
Profile loading, actual panel-response fixtures and authorization remain
required.

The offline NativeBotRoute recognizer accepts only canonical GET forms
for bot/list, bot/use/{id}/(/bot/info), and bot/info/template/{name}.
It bounds the original raw origin-form target (1024 bytes), signed-int32
nonnegative ID and decoded UTF-8 name (128 bytes). Structural command
syntax is recognized before decoding a single template argument; encoded
delimiters remain literal data and are never reinterpreted as paths.
Malformed escapes, controls, invalid UTF-8, raw query/fragment, ambiguous
or extra syntax and unsupported commands cannot select a supported route.
This is a deliberately narrower subset than the managed generic AST
parser (no alternative quoting, encoded command tokens, arbitrary nesting,
query/body handling or mutations). A successful parse is not permission
to read data. No HTTP listener or dispatch is wired; actual authentication,
rights and managed error mapping must precede any exposure.

The offline NativeApiAuth component recognizes case-insensitive BASIC,
decodes canonical bounded base64 into a wiped local buffer, splits at
the first colon and verifies the token using a trusted active-token lookup
and constant-time equal-length comparison. The UID (not the token) is
returned in the principal. Header absence permits anonymous only when
explicitly configured; malformed or rejected credentials never fall back.
The token lookup must enforce expiry/revocation on every call; no database,
credential cache or rights engine is implemented. Canonical encoding,
nonempty credentials, byte limits (128 UID / 256 token), and rejecting
credential controls/whitespace are conservative restrictions compared to
the permissive managed parser. The HTTP adapter must reject duplicate
Authorization headers and require trusted encrypted/local transport.
Authentication is not authorization; do not expose catalog data until
command-level and bot-level rights have been checked. Tests use synthetic
tokens only; actual token store migration and rights parity remain open.

NativeBotReadApi now combines authentication, route recognition, catalog
projection and JSON serialization in an offline read-only dispatch seam.
The trusted rights adapter must allow the source-derived command names
(cmd.bot.list, cmd.bot.use, cmd.bot.info, cmd.bot.info.template) and the
resolved scope; active scopes carry the registration generation. Listing
requires a global grant and every emitted scope, otherwise the entire
response is denied. This intentionally conservative policy is not a port
of the managed rights rule/matcher engine and can deny otherwise valid
legacy calls. Template lookup cannot bypass an active bot's scope. Missing
policy denies by default, unauthorized requests never project metadata,
and denied/invalid requests leave output untouched. The result is a
typed internal status, not a finalized HTTP status or error body. The
owner must supply real token and rights providers and trusted transport,
keep the snapshot stable, and consider existence-hiding error mapping
before exposing the listener. No production config is changed.

The experimental NativeHttpReadRequest parser recognizes one bounded
HTTP/1.1 header-only origin-form request, preserving the raw target for the
route parser. It accepts fragmented prefixes, requires one Host, rejects
duplicate Authorization/Content-Length, folded or malformed headers,
nonzero body lengths, transfer encoding, upgrades and trailing/pipelined
bytes. Limits are 8192 request bytes and 64 headers. It returns borrowed
views only after complete valid framing; an empty Authorization stays
present. It intentionally supports no HTTP/1.0, request body, connection
reuse or proxy identity headers. The eventual transport must enforce
trusted TLS/local peer, deadline, one response then close, and private
request-buffer wiping; this parser does not perform those actions.
The request parser remains offline; no listener is introduced.

The NativeHttpReadResponse writer now frames a successful dispatcher JSON
body or fixed, redacted error JSON with a byte-accurate Content-Length,
application/json, no-store, nosniff and Connection: close. It measures
capacity before writing, omits the body for a parsed HEAD request and
never forwards raw request data or arbitrary exception messages.
401 includes a Basic challenge; 405 includes Allow: GET. Missing and
forbidden bot targets deliberately share an identical 403 response to
avoid existence disclosure, unlike the managed missing-bot 422 path.
Other experimental mappings include 431 for oversized headers, 503 for
temporarily unavailable snapshots and 500 for internal/capacity errors.
These are conservative initial mappings, not verified managed response
parity. No socket listener, trusted transport or actual rights/token
providers are implemented. The first request-framing build failed under
-Werror=missing-field-initializers; explicit empty defaults for borrowed
request views correct that diagnostic without weakening warnings.
The corrected request and response framing passed the pinned isolated
build 50523140268 (source e6a3f6283a343a4dd674eda6eb511f2bbd7f3fa4,
28 CTest targets and eight Python tests).

NativeHttpReadConnection introduces a one-shot, nonblocking connected
AF_UNIX stream owner. It accepts only CLOEXEC/nonblocking connected
descriptors with an explicit trusted local-peer attestation from its
caller, uses one recv/send per readiness step, enforces an absolute
deadline, wipes request/body/response storage, and closes after a single
response. It is not a listener; the eventual acceptor must independently
verify SO_PEERCRED and never treat forwarded headers as authentication.
The new socketpair fixtures exercise fragmented requests, authenticated
JSON, unauthorized response and deadline cleanup using synthetic tokens.
No public TCP socket, TLS, listener integration or production binding
is introduced. Fixed per-connection buffers default to 64 KiB for
body and response each; capacity and memory budget need measurement
before choosing service-wide defaults.
The pinned local connection build 50523954895 passed 28 selected CTests
and eight Python tests.

NativeHttpLocalPool adds a bounded owner for an externally created
nonblocking CLOEXEC AF_UNIX listener and accepted connections. It verifies
the configured peer UID using SO_PEERCRED, uses slot generations to reject
stale readiness, suppresses listener polling at capacity, clamps wait time
to the earliest connection deadline and closes all owned descriptors on
shutdown. Its default capacity is eight connections (not a measured
production sizing). A local abstract-socket test exercises two concurrent
connections, an independent stalled peer, slot reuse and expiry.
RuntimePoll now accepts additional borrowed poll descriptors so a future
service owner can combine HTTP and existing UDP/worker/media readiness
in one wait. The owner must use the pool's clamped timeout, dispatch only
a successful round after control handling, and supply actual token/rights
providers. No production listener, proxy or daemon is configured.
The local pool and auxiliary wait source 73ce5c26eb54aede5dc0bf566f8539a6c316b67c
passed 28 selected CTests and eight Python tests in private run 50527552943.

NativeServicePoll now composes RuntimePoll and NativeHttpLocalPool in a
two-phase owner-thread wait. It clamps the wait to HTTP deadlines, refuses
overlapping rounds and suppresses HTTP dispatch on control/error. The owner
must apply returned UDP/worker policy before consuming the single pending
HTTP round with fresh time and metadata, or explicitly discard it.
The shared connection driver fixture combines actual UDP readiness, a
media pipe and an AF_UNIX listener in the same wait, then exercises
control priority and an authorized HTTP response. This is a local
integration fixture, not a fully owned service or live concurrent
audio/HTTP load benchmark. The unified wait passed the pinned isolated
run 50530094875 (source d76968ff2ecedc6e88a9c821a890c2568f65a898,
28 selected CTests and eight Python tests).

The experimental mssv_native_daemon executable now owns a poll set,
worker queue, playback reactor, registry and local HTTP pool. It requires
an inherited nonblocking AF_UNIX listener and a separate inherited
read-only owner-private credential file descriptor; no token in argv,
no TCP bind, no anonymous access, no implicit admin. The single static
credential authorizes only the global empty bot/list catalog, not real
bot access or mutation. It is not the managed token/rights store and
does not load or start bots. SIGTERM/SIGINT are handled with signalfd in
the shared wait; shutdown closes HTTP and joins workers. A separate
process smoke test uses synthetic credentials and an abstract local
socket to exercise authentication, JSON, denied scope and shutdown.
The executable is an isolated control-plane bootstrap, NOT a replacement
for the existing service and not yet included in release artifacts.
Actual bot ownership, storage, media policy and compatible API remain
release blockers.

The pinned Daemon bootstrap (`9ca61814a7a83ed666c2045a06c986e31e96e234`,
private run 50577153208) passed 30 CTest targets, including the executable
usage and local process tests, and eight Python receipt tests. The ELF
version gate covered the playback bundle and probe in that run.

The Daemon accepts an optional `--templates-fd FD` pointing to an inherited
owner-private, read-only regular file containing at most 32 offline template
records. Each UTF-8 line is a name (1–128 bytes), optionally followed by
a tab and a redacted display server (1–256 bytes). An absent server is
serialized as JSON null. Names are case-sensitive and unique. An invalid
file aborts startup before readiness. With this file, the local credential
grants read-only list and lookup of those records. Without it, the existing
empty catalog and deny-by-default behavior remain. The snapshot is read
once before the event loop. It has no launch parameters or secrets and
does not read or modify the managed service's profile store.

The Daemon now owns a NativeBotLifecycle with one poll set, reactor and
worker queue. The owner can create a bounded registration with a prepared
identity, connect with trusted launch parameters, retry against the
captured epoch, disconnect and erase. Disconnect and erase return busy
while a worker has the connection. Erase checks transport and media
cleanup before making the numeric ID reusable. Shutdown closes admission,
joins the workers, collects their completions and retires all registrations.
The local two-peer integration fixture drives the owner through guarded
playback, reconnect, generation reuse and shutdown. HTTP still exposes
only read operations on the offline metadata. Provisioning live bots,
move commands, and routing operational requests to this owner remain open.

Private run 50580468204 validated the lifecycle at
`561225f8ac88267bad3672293ab416ee11b578b1`. Its independent loopback
receivers observed 20/20 packets after retry and 100/100 on the second
stream, with zero missing, duplicate or reordered packets. All 30
selected CTest targets, eight Python receipt fixtures and the Daemon's
Debian 12 ELF version gate passed.

The Daemon applies worker, transport and media policy before dispatching
HTTP from a poll round. It drains ordered commands, commits verified
session confirmation, requests channel membership proof and dispatches
eligible media on the shared reactor. Retries require an explicit
owner-supplied launch. A failed membership proof or authenticated channel
revocation retires the affected transport and media before the next poll.
The two-peer fixture exercises this same owner path. The HTTP listener
still uses the read-only credential and accepts no bot mutations.
Socket dispatch and media ticks share the nonblocking poll. When a bot
disconnects or loses channel proof, the owner immediately detaches its
media and closes its socket. Bounded decoder termination and reaping
use the existing shared worker queue and wake the same poll descriptor.
The cleanup lease fences the slot and suppresses its retry deadline
until the owner observes completion. Shutdown joins workers before
reaping any cancelled cleanup jobs. Decoder startup and the remaining
media management operations still need an owner-thread latency review.

Private run 50581193062 passed all 30 selected CTest targets and eight
Python receipt tests. The two-peer fixture confirmed that authenticated
channel revocation closes the matching transport and media while the
second bot retains its channel proof. Both local receive counts matched
the prior lifecycle run. The Daemon passed the ELF version gate and the
relocated local process test on the dedicated runner.

The Debian 12 x64 validation ZIP includes `mssv_native_daemon`,
`libmssv_process_session.so.1`, `SOURCE_COMMIT` and `SHA256SUMS`. Private
run 50580760101 tested the relocated executable beside its bundled
library with its `$ORIGIN` runpath and the same Unix socket process
fixture. The archive and member hashes for artifact 17348085189 were
verified against the run metadata and manifest. This archive is for
isolated validation. It includes no service unit or port 10000 setup.
The ZIP for the newer source is artifact 17347637348, archive SHA-256
`3c9dbfa1ea81e88b563b340a58f24c921861eb6eca6bca4463f420169430b2b5`.
The archive hash, individual file hashes and exact source pin were verified.

Run 50583814604 validated worker-based decoder cleanup, including the
blocked reconnect and deletion during the lease, continued playback by
the second bot, and shutdown with decoder cleanup outstanding. It passed
30 selected CTest targets, eight Python receipt tests, the Debian 12 ABI
gate and the relocated Daemon smoke test. The validation bundle is
artifact 17348756934, archive SHA-256
`fa0f9b9fa427a0d9fc82e1a0f1bd7cef92a7b524c3ad3611122a5d44563e41f4`.
The archive and member digests and the pinned source file were verified.

The Daemon has an opt-in single-track startup path via an inherited
`--autoplay-fd FD`. The launcher supplies nine LF-terminated lines in an
owner-private, read-only regular file: bot name, numeric IPv4 address, UDP
port, `modern` or `legacy` handshake mode, expected numeric channel,
hex-encoded server public key, encoded bot identity, serialized
`clientinit` command, and either an absolute local audio path or a public
HTTP/HTTPS audio URL. An optional tenth line, `radio`, selects continuous
HTTP/HTTPS playback with bounded FFmpeg I/O waits and reconnect delays.
Regular files and finite HTTP sources retain natural EOF. The launcher
controls the source. Keep media credentials and signed URLs out of this
configuration.

For the structured form, put `fields` in place of the serialized
`clientinit` command and append seven LF-terminated lines after the
source: nickname, client version, platform, version signature, default
channel, channel password hash, and server password hash. The two hash
lines may be empty. Put the optional `radio` line after these fields.
The Daemon builds the command with the selected identity's UID and key
offset using the shared Native serializer. The launcher keeps private
input in the inherited file.

FFmpeg probes the input format and sends the first audio stream to the
existing Opus pipeline. Local sources use file/pipe protocols. HTTP and
HTTPS use their corresponding network protocols, with certificate
verification and the Debian CA bundle for HTTPS. A trusted service
launcher may set `SSL_CERT_FILE` to an absolute, regular CA bundle file.
The isolated HTTPS fixture exercises the Daemon with a trusted
certificate, a certificate for a different hostname, and an untrusted
certificate. The production package
must use a Debian FFmpeg build with hostname validation and verify the
actual Master Server radio endpoint. Cross-protocol redirects require
specifying the final URL in the launch configuration.

The Daemon verifies the authenticated session and channel before
starting playback. Its fixed stdout events record connecting, connected,
channel verified, playing, completion, failure and cancellation. The
existing Unix socket credential can read the single registered bot.
The process fixture decodes the Opus output independently and exercises
a denied channel, plus local WAV, local MP3, finite HTTP, and a radio
source that delivers audio while its HTTP connection stays open. During
long playback the owner periodically requests fresh channel proof.
FFmpeg startup still runs on the owner thread. The production transition
needs the same code tested on
TeaSpeak 1.5.6 and a verified service/rollback configuration.

The managed radio checkpoint records that `onconnect` and `onparty`
enable Channel Commander, start the Radio playlist, and select Repeat
All. `onalone` stops playback. Confirm the effective configuration of
10000 before the cutover. The Native startup events cover connection and
playback progress. Presence-driven playback needs an admitted snapshot
of channel clients, ordered member changes, and cancellable event
delays. Validate the first-join and last-leave transitions before
switching the listener.

Run 50645218974 passed 31 selected CTest targets, eight Python receipt
tests, the Debian 12 ABI gate and the relocated Daemon smoke test.
The actual Daemon process produced the expected events and independently
decoded Opus output for WAV, MP3, finite HTTP, and a radio source that
kept its HTTP connection open. The wrong-channel case sent zero voice
packets. Artifact 17373373264 is the validated Daemon bundle, archive
SHA-256 `b2a86c991c327b3086676ac2480fc211aab043a0a8f2466cf30324072b93b8fe`.
The archive digest, member hashes and exact source pin were verified.
Run 50646492484 passed 32 selected CTest targets, eight Python receipt
tests, the Debian 12 ABI gate and relocated Daemon startup. Its HTTPS
fixture decoded Opus with the trusted certificate and rejected both a
wrong hostname and an untrusted CA before requesting audio. Daemon
artifact 17374860872 and its SHA-256 manifest and source pin were verified.
The current Master Server radio URLs and the exact Daemon candidate on
TeaSpeak 1.5.6 still need verification in the authorized test environment.

The initial channel 401 Daemon run, 50650876812, stopped before opening
the test sessions because the runner had no `/usr/bin/ffmpeg`. A trusted
launcher can supply an absolute, executable decoder path through
`MSSV_NATIVE_FFMPEG`, so the test can use the existing hash-pinned
decoder in its run directory. The default Debian path remains
`/usr/bin/ffmpeg`.

The Daemon accepts up to eight separate inherited autoplay profiles.
Each profile carries a bot's existing identity, signed client fields,
nickname, default channel and independently configured expected channel
ID. The local API credential can read each owned registration. A
multi-profile run tags playback events with the registration ID.
No live identity or profile is imported automatically. Before cutover,
verify the effective configuration of every bot assigned to 10000 and
prove that each replacement login preserves its public UID, nickname and
default channel. Abort on any mismatch.

Run 50647821298 also passed 32 selected CTest targets and eight Python
receipt tests. The structured startup fixture verified the assembled
clientinit fields, identity offset and channel proof. The Daemon passed
the Debian 12 ABI and relocated startup checks. All three artifact
uploads completed using the pinned Node.js 24 upload action. Daemon
artifact 17375445972 has verified archive SHA-256
`da9ec16f363e4ea98ebf8a85d3ffcbf54e8bfdc5a23a717b10ae753bdf58cc02`,
member hashes and its exact source pin.

### Verified multi-profile build and remaining live gate

Private run 50652689357 (job 156297595894) completed for source
`e8648859dbecfdce177e66935f2adf86513da4db`: 32/32 selected CTest
targets, 8/8 Python receipt tests, Debian 12 ABI and relocated local
Daemon startup passed. The log explicitly reports distinct identities,
nicknames, channels and selected FFmpeg passing in the local
multi-profile fixture. Fanout fixtures for 1, 4 and 8 bots passed.
The Node.js 24 upload action completed without a Node.js 20 deprecation
warning in this run.

The Daemon validation artifact 17376873653 is available; GitHub reports
archive SHA-256
`ea5946406a29ca9c8ec78e14ec572efa3d49824a29339a1e3ad86b60c8c4cedf`.
The recorded Daemon member SHA-256 is
`de39392e46d4e8f677ecc86901b1a310c7d313ce6776c09b1e4d52960209aaca`.
These are runner and artifact metadata observations, not a fresh download
and independent verification of the bytes.

The prior live run 50650876812 failed before connection because the
configured system FFmpeg path did not exist. No subsequent live result
for this candidate is established by the successful offline build.
The next approved live validation must use a verified decoder selected
by the trusted launcher, without weakening any existing preflight or
endpoint trust gates. Require independent decoded audio for each test
profile and verify expected public UID, nickname and channel. Confirm
cleanup on both success and failure. Do not reuse active production
identities in parallel test sessions.

The development increment `e79274b3` moves decoder selection into one
service-wide preflight before constructing the runtime or starting any
autoplay connection. Invalid relative, missing, non-regular or
non-executable paths produce a fixed diagnostic without exposing the
configured path. Read-only startup without autoplay remains independent
of the decoder. Local process regression cases (including an accepted
executable path followed by invalid profile data) are added in
`df324a74` and corrected in `6c84e490`. This is a path/executability
check, not verification of the decoder's hash, version or runtime
dependencies. The trusted launcher still owns those checks.
These source/test changes subsequently passed the pinned build in
run 50671498250 (see the exact-source receipt below).

The next startup admission increment `c491d0b` derives the public UID
from each imported identity and rejects a repeated UID on the same
numeric IPv4/UDP endpoint among configured autoplay profiles. Different
profile names or identity offsets do not bypass this check. Distinct
endpoints are not rejected by this rule. This is a conservative local
configuration check; it does not detect aliases or identities already
connected by other processes. No identity is regenerated or modified.
The synthetic loopback regression in `90e1bc2` uses a second profile
with the same identity and endpoint but different name and offset,
requiring an exit before the daemon advertises readiness or playback.
The existing distinct-profile fixture remains in the suite. This new
source and regression passed the selected daemon autoplay test in
run 50671498250.

The two-phase startup increment `39b785b` registers stopped profiles
and validates the entire configured batch before opening any voice
transport. Startup-only copies of serialized clientinit commands are
cleansed when leaving the admission scope; inherited profile descriptors
are closed after preparation. On admission or transport-start failure,
the owner explicitly shuts down its registered bots and returns a
failure status before publishing readiness. The duplicate-profile
loopback regression in `b0856fc` additionally requires zero datagrams
at the first fixture peer. This is not a live migration or a
transactional remote login: transport-start failures after admission
can still occur, and production identities, configuration, and
rollback require independent verification. The subsequent pinned run 50671498250 compiled this source and passed
the daemon autoplay target, whose duplicate-profile case includes the
zero-datagram assertion. This does not prove live production cleanup.

### Exact-source isolated build receipt — 2026-12-20

GitHub Actions run 50671498250, job 156356487058, completed successfully
at 19:52:43 UTC. The actual checkout and OBSERVER_SOURCE both identify
`f7a664e26cbd9396210e6a68a853c3eb0e6cf00d`. The build/test phase was
network-isolated. Reviewed runner logs establish:

- 32/32 selected CTest targets and 8/8 Python receipt tests passed.
- Decoder path preflight, local-only startup, multi-profile startup,
  WAV/MP3/HTTP/open-radio/HTTPS decoded audio, wrong-channel rejection,
  and relocated daemon startup passed. The pinned autoplay test source
  includes the duplicate identity rejection and zero first-peer datagrams.
- Debian 12 playback ABI gate passed. Daemon requirements reported:
  GLIBC 2.34, GLIBCXX 3.4.30, CXXABI 1.3.9.
- All three uploads used actions/upload-artifact pinned at
  `cf430e030ddbb5b0abf93d22962f4752f3646cd9`; no Node.js 20 deprecation
  warning was observed in this job. Other workflows are not certified.

| Validation artifact | GitHub archive SHA-256 |
|---|---|
| 17384616637 (session probe) | `5c6dba366fe94cbf9f6065a8f277327138150e1ce353f539d28b36707cda72d0` |
| 17384671424 (playback) | `45727b5a0ca164f183f6cf0b05e51c2bb2b547c66321b25a022aed056496b50a` |
| 17383684295 (daemon) | `44684d6dff7458b7723d72d7a9a7ae1bc8d1906c7e63e07020ba2d17693008a3` |

Runner-reported daemon member SHA-256:
`77b1121c83760daea574ff1749246836889f9eb7e8e6798828b3333c90721453`.
These digests match the upload log/metadata where applicable; independent
download and archive/member-byte verification have not been completed.
These are validation bundles, not stable releases.

Measured local fanout (100 packets per bot):

| Bots | Elapsed us | Owner CPU us | Reaped child CPU us | Owner peak RSS KiB | Largest child peak RSS KiB |
|---:|---:|---:|---:|---:|---:|
| 1 | 2117429 | 37918 | 132489 | 5000 | 49712 |
| 4 | 2364402 | 136893 | 536509 | 5256 | 49904 |
| 8 | 2972960 | 202812 | 1194814 | 5384 | 49840 |

All three reported fd cleanup PASS. Largest child peak is not total
concurrent FFmpeg RSS; no matched managed baseline, PSS or full-service
resource comparison is established. Shared local voice delivery reported
20/20 restarted and 100/100 uninterrupted packets, zero missing, duplicate
or reordered packets. No new live TeaSpeak result was established.

Do not replay this successful isolated build simply to update documentation.
The next runtime gate remains the approved non-customer live fixture
using a verified launcher-selected FFmpeg and this exact artifact; panel,
persistent data, rights, presence behavior, actual profile parity and
rollback remain mandatory. No service switch or release was performed.

**Port 10000 remains a no-go.** The current local daemon has only a
read-only API subset, not the existing panel-compatible command API.
Presence-driven playback, effective profile inventory, managed data and
rights compatibility, live multi-bot operation and a tested rollback
remain unresolved. Keep the existing service and all other listeners
unchanged until all gates below pass; do not treat artifact availability
as a release or as a live test receipt.

## Managed data to migrate

| Data | Current storage contract | Compatibility fixture |
|---|---|---|
| Bot profiles | `ConfRoot` enumerates directories under `configs.bots_path`. Each `bot.toml` inherits root bot defaults and takes its name from the directory. | Compare effective profile metadata when values are inherited, overridden or absent. |
| Connection identity | `ConfConnect.Identity` stores the private key, offset and requested security level. Server and channel passwords are separate fields. | Use synthetic identities to verify that import preserves the derived public UID and offset. Keep keys, passwords and endpoint trust data out of output and logs. |
| Tokens | `TokenManager` uses LiteDB `apiToken` with UID, token and expiration. UID and token indexes are unique. | Verify UID association, expiry and rotation using temporary data. Opening the existing managed manager can create indexes and delete expired tokens. |
| History | `HistoryManager` uses LiteDB `audioLogEntries` and the `dbmeta` schema version. Opening the managed manager can restore or upgrade data. | Compare IDs, playback timestamps, resource data and search using a consistent copy with legacy and current versions. |
| Playlists | `PlaylistIO` resolves list IDs in the bot's playlist directory. File version 3 uses `rsj` resource records, and the reader also recognizes older `rs` records. | Preserve list metadata, entry order and resource references from both formats. |
| Rights | Managed rule parsing and matchers live in `TS3AudioBot/Rights` and use API identity, command rights and bot scope. | Cover authorization and denial across anonymous, active, expired and rotated credentials. Exercise panel calls through the intended proxy configuration. |

Use a consistent, disposable copy for migrations. The offline template
snapshot is an initial metadata input, with credential, history, playlist
and rights import still pending.

## Implementation and verification sequence

1. **Session and audio gate**: approved single-stream independent PCM and
   reconnect proof passed for the pinned runtime source above. Preserve it
   as a regression gate for future runtime candidates; validate additional
   media and concurrent-bot cases before full-service acceptance.
2. **Control-plane gate**: implement the C++ service manager and API adapter
   with a bounded worker/event loop, per-bot state, cancellation and graceful
   shutdown. Start with offline contract tests; compare response status, JSON
   field names/types/nullability, nested requests, denied requests, malformed
   input and authorization boundaries against the current baseline.
3. **Storage gate**: enumerate existing bot profiles, identities, configuration,
   playlists/history and token/rights state. Validate migration on a disposable
   copy. Do not write to the existing database from an experimental process;
   verify rollback compatibility and preservation of data.
4. **Packaging gate**: exact source pin and hashes, Debian 12 dependency and
   ABI verification, startup and shutdown, runtime library resolution, no
   production .NET dependency in the replacement. Validate the complete
   daemon rather than just the playback executable.
5. **Compatibility and resource gate**: confirm actual panel requests and
   end-to-end playback (including media sources supported by the existing
   service), restart recovery, multiple bots, process/fd cleanup and bounded
   resource use. Measure the full service, including FFmpeg children, under
   matched conditions. No production resource claim from local fanout alone.
6. **Canary gate**: only the authorized port 10000 instance. Inventory the
   current listener, service/config and dependencies read-only; verify
   backups and a tested rollback before switching. Keep other listeners and
   production instances untouched. Preserve the current instance if any
   previous gate is missing. On failure restore the exact previous service
   and verify its health and panel behavior.

All build/test execution follows the existing MSSV CI policy. This document
does not authorize an alternate runner, live testing outside approved
boundaries, deployment, or a release tag.
