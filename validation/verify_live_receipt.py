#!/usr/bin/env python3
"""Offline verifier for an authorized self-hosted live-test receipt.

Does not execute programs, open sockets, fetch artifacts or dispatch jobs.
A receipt must come from an independently trusted, reviewed workflow.
"""
import argparse
import json
import re
import sys
from pathlib import Path

MARKERS = {
    "login": [
        "probe_clientek_key_confirmed",
        "probe_clientinit_sent",
        "probe_initserver_authenticated",
        "probe_channel_snapshot_verified",
        "probe_login_only_complete",
    ],
    "receiver": [
        "probe_clientek_key_confirmed",
        "probe_clientinit_sent",
        "probe_initserver_authenticated",
        "receiver_subscription_verified",
        "probe_channel_snapshot_verified",
        "receiver_sender_uid_channel_verified",
        "receiver_decode_complete",
        "receiver_socket_decoder_cleanup_verified",
    ],
    "playback": [
        "session_confirmed",
        "channel_snapshot_verified",
        "playback_complete",
    ],
}
PIN_KEYS = {
    "source_sha", "artifact_sha256", "binary_sha256",
    "repository", "workflow", "runner", "run_id", "run_attempt",
    "endpoint", "channel_id", "mode",
}
RESULT_KEYS = {"runner_environment", "exit_code", "timed_out", "markers",
               "cleanup_verified"}


def load(path):
    def unique(pairs):
        out = {}
        for key, value in pairs:
            if key in out:
                raise ValueError("duplicate key")
            out[key] = value
        return out
    with Path(path).open("rb") as stream:
        raw = stream.read(65537)
    if len(raw) > 65536:
        raise ValueError("receipt exceeds maximum size")
    return json.loads(raw, object_pairs_hook=unique)


def verify(expected, receipt):
    if type(expected) is not dict or set(expected) != PIN_KEYS:
        return "invalid_expected_schema"
    if type(receipt) is not dict or set(receipt) != PIN_KEYS | RESULT_KEYS:
        return "invalid_receipt_schema"
    for key in ("source_sha", "artifact_sha256", "binary_sha256"):
        width = 40 if key == "source_sha" else 64
        if type(expected[key]) is not str or not re.fullmatch(
                "[0-9a-f]{%d}" % width, expected[key]):
            return "invalid_expected_digest"
    for key in ("repository", "workflow", "runner", "endpoint"):
        if (type(expected[key]) is not str or not expected[key]
                or len(expected[key]) > 256 or not expected[key].isascii()
                or any(not 33 <= ord(c) <= 126 for c in expected[key])):
            return "invalid_expected_text"
    for key in ("run_id", "run_attempt", "channel_id"):
        if type(expected[key]) is not int or expected[key] <= 0:
            return "invalid_expected_id"
    mode = expected["mode"]
    if type(mode) is not str or mode not in MARKERS:
        return "invalid_expected_mode"
    for key in sorted(PIN_KEYS):
        if type(receipt[key]) is not type(expected[key]) or receipt[key] != expected[key]:
            return "receipt_pin_mismatch:" + key
    if receipt["runner_environment"] != "self-hosted":
        return "not_self_hosted"
    if receipt["timed_out"] is not False:
        return "timeout_or_unknown"
    if type(receipt["exit_code"]) is not int or receipt["exit_code"] != 0:
        return "test_failed"
    if receipt["markers"] != MARKERS[mode]:
        return "stage_evidence_missing_or_unexpected"
    if receipt["cleanup_verified"] is not True:
        return "cleanup_not_verified"
    return None


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--expected", required=True, help="independently pinned JSON")
    parser.add_argument("--receipt", required=True, help="trusted runner JSON")
    args = parser.parse_args()
    try:
        expected, receipt = load(args.expected), load(args.receipt)
        reason = verify(expected, receipt)
    except (OSError, ValueError, UnicodeError, RecursionError):
        reason = "invalid_input"
    # Never echo arbitrary receipt data or credentials.
    result = {"receipt_valid": reason is None, "reason": reason,
              "audible_reception_verified": False,
              "deployment_authorized": False}
    if reason is None:
        result["login_evidence_present"] = True
        result["playback_transport_evidence_present"] = expected["mode"] == "playback"
        # Receiver markers establish receipt consistency only; independent
        # PCM/reference comparison and provenance remain runner obligations.
        if expected["mode"] == "receiver":
            result["receiver_decode_evidence_present"] = True
    print(json.dumps(result, sort_keys=True))
    return 0 if reason is None else 1


if __name__ == "__main__":
    sys.exit(main())
