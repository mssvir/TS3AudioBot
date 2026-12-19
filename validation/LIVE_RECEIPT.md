# Self-hosted live receipt verification

Source-only offline verification component, not a workflow dispatcher or
network client. Use only in an already approved self-hosted workflow.
No changes to runner permissions, sandbox, identity, network policy or
production services are needed by this component.

The existing reviewed native probe/playback client supplies its stage
markers. A reviewed runner must verify the artifact and executable hashes,
record the actual source, workflow, run/attempt, runner identity/environment,
endpoint, channel, exit code, timeout and cleanup result. The expectation
JSON must independently pin those values; do not generate expectations from
an untrusted receipt. The verifier checks consistency, not authenticity:
a fabricated receipt can pass if the caller also controls its provenance.
Do not treat stdout alone as proof that the runner executed anything.

Required expectation fields: source_sha (40 lowercase hex), artifact_sha256
and binary_sha256 (64 lowercase hex each), repository, workflow, runner,
run_id, run_attempt, endpoint, channel_id, mode (login, playback or receiver).
Receipt contains all these plus runner_environment ("self-hosted"),
exit_code (integer), timed_out (boolean), markers (ordered string array)
and cleanup_verified (boolean). Never include private identity or passwords.

Invoke in the authorized runner after it has captured the bounded test:

    python3 validation/verify_live_receipt.py --expected expected.json --receipt receipt.json

Exit 0 means the supplied receipt is consistent with the expected stage
markers and pins. Exit 1 means reject. This does not prove remote audible
reception and does not authorize deployment. Keep independent receiver-side
audio evidence and the port 10000 release gates separate.

Unit tests (authorized self-hosted runner only):

    python3 -m unittest discover -s validation -p test_verify_live_receipt.py

The self-hosted build runs the verifier fixtures. The live workflow still
checks the pinned artifact and stage markers directly.

## ClientInfo and independent receiver evidence

TeamSpeak's documented ClientInfo row contains `cid` and
`client_unique_identifier` and need not echo `clid`. The TeaSpeak 1.5.6
login observation returned one `notifyclientinfo` row with the matching client,
channel and UID before the tagged successful terminal response. The untagged
notification is a candidate only for the active one-client `clientinfo`
request on the normal authenticated command lane. An echoed `clid` must match
the session. Keep the receipt bound to that session and reject an observed
self move, leave or channel deletion before completion.

- [ReSpeak message declarations](https://github.com/ReSpeak/tsdeclarations/blob/master/Messages.toml)
- [ReSpeak UDP framing and reliable command lanes](https://github.com/ReSpeak/tsdeclarations/blob/master/ts3protocol.md)
- [TeamSpeak voice command response measurements](https://honeybbq.github.io/teamspeak-js/docs/measurements/voice-protocol-responses/)

Validate playback using a separately authenticated Native receiver in the
test channel. Match the decoded reference audio to the expected sender and
record reception and cleanup. Sender completion and UDP metadata establish
transport behavior.

The test receiver executable `mssv_native_voice_receiver` uses the same
Native login and self-channel proof as the login probe. It creates a fresh
in-memory identity or reuses a distinct run-scoped test identity for a reconnect
check. It accepts the expected sender only after an authenticated
client-enter notification matches the UID derived from the existing test
sender identity and the approved channel. Start the sender only after the
receiver emits `probe_channel_snapshot_verified`. For the receiver this
marker is deferred until the self-channel snapshot and a separate correlated
`channelsubscribe cid=<approved channel>` succeed. The scoped subscription
is an interoperability hypothesis motivated by the managed client subscribing
after channel enumeration; it does not subscribe to every channel or replace
sender UID/channel verification. A relevant authenticated unsubscribe
notification revokes the probe during pending or confirmed subscription;
malformed unsubscribe data, sender departure or movement also fail closed.
A revoked or closed receiver cannot resume admission or decode more packets.
Redacted admission counters distinguish
enter events, matching UID/channel and parsed voice candidates without
printing identities or payloads. Capture its stderr as
private binary stereo 48 kHz S16LE, and stdout as separate redacted receipts.
It requires the configured number of contiguous 20 ms Opus Music packets,
reports encrypted and cleartext packet counts separately, and closes the
transport and decoder before successful exit. The receipt verifier accepts a distinct `receiver` mode with the exact ordered
login, scoped subscription (`receiver_subscription_verified`), channel,
sender UID/channel, decode-complete and socket/decoder cleanup markers.
A legacy receiver receipt without explicit subscription evidence is no
longer accepted in this mode. It rejects sender-only playback receipts and requires zero exit,
no timeout and verified cleanup. It does not compare PCM, attest provenance,
or set `audible_reception_verified` to true. The runner must independently
compare this PCM to its generated reference, check process cleanup, and
repeat with the same independent receiver identity before live audio acceptance.
The runner must remove its own run-scoped receiver identity and lock after both
sessions have stopped and verify that the sender identity store is preserved.

TeaSpeak may send an authenticated `notifypermissionlist` catalog before
`initserver`. If this bootstrap catalog exceeds the bounded lexical row or
field storage, the Native receive gate consumes the already ordered command
without publishing it or advancing session confirmation. The gate continues
to require authenticated `initserver`; an oversized permission response after
confirmation and oversized unrelated messages retain the existing failure
behavior.
