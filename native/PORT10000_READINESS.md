# Native service: port 10000 release gates

Status: **NOT READY FOR DEPLOYMENT**. This document records source-derived
compatibility requirements and a release sequence, not a new HTTP API or a
production configuration. The latest isolated-build-validated native runtime source is
`3d7561fd20d580c55969c01443226d6db696ac68` (2026-12-19, private Actions
run 50516420317). Subsequent source changes need their own validation.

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
channel snapshots and sender transport completion in channel 401. The
independent receiver exited with zero decoded packets; process/socket and
test identity cleanup passed. The newer candidate adds a scoped receiver
subscription and fail-closed revocation, with live PCM comparison and
reconnect still requiring independent evidence. Local regressions are not
a substitute for that evidence. Keep the independent server pin and
correlated UID/channel proof mandatory for guarded playback.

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
| Playback commands | play, pause, stop, seek, volume, repeat, random; characterize overloads and output before porting |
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

## Implementation and verification sequence

1. **Session and audio gate**: current pinned candidate must pass the approved
   single-bot login, channel/UID proof and audible playback checks. Validate
   reconnect and cleanup. An inconclusive live test blocks this gate.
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
