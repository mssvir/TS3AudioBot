#!/usr/bin/env python3
"""Actual native local daemon with separate read grant and token snapshot."""
import base64
import pathlib
import runpy
import time

fixture = runpy.run_path(str(pathlib.Path(__file__).with_name("native_daemon_local_test.py")))
daemon, ready, stop = (fixture[key] for key in ("daemon", "ready", "stop"))
get, json_response, LIST = (fixture[key] for key in ("get", "json_response", "LIST"))
HEADER = b"MSSV_API_TOKENS_V1\n"
MAX = 3155378975999999999
EPOCH = 621355968000000000

def auth(uid, token):
    return b"Authorization: Basic " + base64.b64encode(uid + b":" + token) + b"\r\n"

def assert_status(response, code):
    assert response.startswith(b"HTTP/1.1 " + str(code).encode() + b" "), response[:64]

def main():
    # Long-lived token of a different UID does not acquire read authority.
    data = HEADER + f"test\ttoken\t{MAX}\nother\tsecond\t{MAX}\nexpired\told\t0\n".encode()
    with daemon(b"fixture\n", token_snapshot=data) as (address, proc):
        ready(proc)
        assert json_response(get(address, LIST)) == [
            {"Id": None, "Name": "fixture", "Server": None, "Status": 0}
        ]
        assert_status(get(address, LIST, auth(b"other", b"second")), 403)
        assert_status(get(address, LIST, auth(b"expired", b"old")), 401)
        assert_status(get(address, LIST, auth(b"test", b"wrong")), 401)
        assert_status(get(address, LIST, auth(b"unknown", b"token")), 401)
        assert_status(get(address, LIST, b""), 401)
        stop(proc)
    # Check that auth samples actual wall time per request rather than
    # caching the result at startup. No real credentials or voice sessions.
    expiry = EPOCH + time.time_ns() // 100 + 7 * 10_000_000
    finite = HEADER + f"test\ttoken\t{expiry}\n".encode()
    with daemon(token_snapshot=finite) as (address, proc):
        ready(proc)
        assert json_response(get(address, LIST)) == []
        remaining = (expiry - EPOCH) / 10_000_000 - time.time()
        assert 0 < remaining <= 7
        time.sleep(remaining + 0.1)
        assert_status(get(address, LIST), 401)
        stop(proc)
    # Malformed credential input must prevent admission, not silently use
    # the legacy fixture token or grant all identities.
    cases = [
        {"token_snapshot": HEADER + b"test\ttoken\t-1\n"},
        {"token_snapshot": HEADER + b"test\ttoken\t1\ntest\tsecond\t2\n"},
        {"token_snapshot": data, "read_uid": b"test:token\n"},
        {"token_snapshot": data, "read_uid": None},
        {"token_snapshot": data, "snapshot_mode": 0o644},
    ]
    for kwargs in cases:
        with daemon(**kwargs) as (_, proc):
            out, err = proc.communicate(timeout=5)
            assert proc.returncode == 2 and not out
            assert err in (b"Invalid local daemon token snapshot or read grant\n",
                           b"Invalid local daemon arguments\n")
    print("NATIVE_DAEMON_TOKEN_AUTH_PASS")

if __name__ == "__main__":
    main()
