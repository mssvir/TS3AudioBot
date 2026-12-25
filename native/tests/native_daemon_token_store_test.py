#!/usr/bin/env python3
"""Actual native daemon startup, writer exclusion, rotation and revoke restart."""
import base64
import os
import pathlib
import runpy
import subprocess
import sys
import tempfile

fixture = runpy.run_path(str(pathlib.Path(__file__).with_name("native_daemon_local_test.py")))
daemon, ready, stop = (fixture[key] for key in ("daemon", "ready", "stop"))
get, json_response, LIST = (fixture[key] for key in ("get", "json_response", "LIST"))
HEADER = b"MSSV_API_TOKENS_V1\n"
MAX = 3155378975999999999

def auth(token):
    return b"Authorization: Basic " + base64.b64encode(b"test:" + token) + b"\r\n"

def code(response, expected):
    assert response.startswith(b"HTTP/1.1 " + str(expected).encode() + b" ")

def put(path, data):
    fd = os.open(path, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600)
    with os.fdopen(fd, "wb") as file:
        file.write(data)
        file.flush()
        os.fsync(file.fileno())

def mutate(root, action, expected):
    fd = os.open(root, os.O_RDONLY | os.O_DIRECTORY)
    try:
        # Capture synthetic generated token privately. Never echo subprocess
        # output or include token text in assertion errors.
        p = subprocess.run([sys.argv[2], str(fd), action], pass_fds=(fd,),
                           stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=5)
        assert p.returncode == expected and not p.stderr
        return p.stdout
    finally:
        os.close(fd)

def main():
    with tempfile.TemporaryDirectory() as root:
        path = pathlib.Path(root) / "api-tokens.v1"
        put(path, HEADER + f"test\ttoken\t{MAX}\n".encode())
        with daemon(token_store_dir=root) as (address, proc):
            ready(proc)
            assert json_response(get(address, LIST)) == []
            assert mutate(root, "rotate", 3) == b""
            stop(proc)
        new = mutate(root, "rotate", 0)
        assert len(new) == 64 and new != b"token"
        with daemon(token_store_dir=root) as (address, proc):
            ready(proc)
            code(get(address, LIST), 401)
            assert json_response(get(address, LIST, auth(new))) == []
            stop(proc)
        assert mutate(root, "revoke", 0) == b""
        with daemon(token_store_dir=root) as (address, proc):
            ready(proc)
            code(get(address, LIST, auth(new)), 401)
            stop(proc)

        # Simulate an out-of-contract replacement only in this synthetic
        # fixture. Do not retain old authority or auto-adopt new credentials.
        new = mutate(root, "rotate", 0)
        with daemon(token_store_dir=root) as (address, proc):
            ready(proc)
            assert json_response(get(address, LIST, auth(new))) == []
            replacement = pathlib.Path(root) / "replacement"
            put(replacement, HEADER + f"test\texternal\t{MAX}\n".encode())
            os.replace(replacement, path)
            code(get(address, LIST, auth(new)), 401)
            code(get(address, LIST, auth(b"external")), 401)
            stop(proc)
        with daemon(token_store_dir=root, read_uid=None) as (_, proc):
            out, err = proc.communicate(timeout=5)
            assert proc.returncode == 2 and not out
            assert err == b"Invalid local daemon arguments\n"
        os.chmod(root, 0o755)
        with daemon(token_store_dir=root) as (_, proc):
            out, err = proc.communicate(timeout=5)
            assert proc.returncode == 2 and not out
            assert err == b"Invalid local daemon token store or read grant\n"
        os.chmod(root, 0o700)
    print("NATIVE_DAEMON_TOKEN_STORE_PASS")

if __name__ == "__main__":
    main()
