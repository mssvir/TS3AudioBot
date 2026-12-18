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
run_id, run_attempt, endpoint, channel_id, mode (login or playback).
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

Current status: source and unit-test fixtures added, not run; receipt schema
is not yet wired into an authorized live workflow. Existing live workflows
and all execution restrictions remain unchanged.
