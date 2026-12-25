#!/usr/bin/env python3
"""Isolated local process smoke test; no public socket or real credentials."""
import json
import os
import select
import signal
import socket
import subprocess
import sys
import tempfile
from contextlib import ExitStack, contextmanager


AUTH = b"Authorization: Basic dGVzdDp0b2tlbg==\r\n"
LIST = b"/api/bot/list"

def request(address, text):
    with socket.socket(socket.AF_UNIX) as s:
        s.settimeout(3)
        s.connect(address)
        s.sendall(text)
        result = bytearray()
        while True:
            part = s.recv(4096)
            if not part:
                return bytes(result)
            result += part
            assert len(result) <= 8192

def get(address, target, authorization=AUTH):
    return request(address, b"GET " + target + b" HTTP/1.1\r\nHost: test.invalid\r\n"
                   + authorization + b"\r\n")


@contextmanager
def daemon(templates=None, mode=0o600, autoplay=None, decoder=None,
           token_snapshot=None, read_uid=b"test\n", snapshot_mode=0o600, token_store_dir=None):
    address = "\0mssv-daemon-fixture-" + str(os.getpid())
    with tempfile.TemporaryDirectory() as root, socket.socket(socket.AF_UNIX) as listener:
        listener.bind(address)
        listener.listen(4)
        listener.setblocking(False)
        filename = os.path.join(root, "fixture")
        with open(filename, "wb") as file:
            file.write(b"test:token\n" if token_snapshot is None else token_snapshot)
        os.chmod(filename, 0o600 if token_snapshot is None else snapshot_mode)
        with ExitStack() as stack:
            if token_store_dir is not None:
                assert token_snapshot is None
                credential_fd = os.open(token_store_dir, os.O_RDONLY | os.O_DIRECTORY)
                stack.callback(os.close, credential_fd)
                option = "--token-store-dir-fd"
            else:
                credential = stack.enter_context(open(filename, "rb"))
                credential_fd = credential.fileno()
                option = "--credential-fd" if token_snapshot is None else "--token-snapshot-fd"
            cmd = [sys.argv[1], "--listener-fd", str(listener.fileno()),
                   option, str(credential_fd)]
            fds = [listener.fileno(), credential_fd]
            if (token_snapshot is not None or token_store_dir is not None) and read_uid is not None:
                path = os.path.join(root, "grant")
                with open(path, "wb") as file:
                    file.write(read_uid)
                os.chmod(path, 0o600)
                file = stack.enter_context(open(path, "rb"))
                fds.append(file.fileno())
                cmd.extend(["--read-uid-fd", str(file.fileno())])
            if templates is not None:
                path = os.path.join(root, "templates")
                with open(path, "wb") as file:
                    file.write(templates)
                os.chmod(path, mode)
                file = stack.enter_context(open(path, "rb"))
                fds.append(file.fileno())
                cmd.extend(["--templates-fd", str(file.fileno())])
            if autoplay is not None:
                path = os.path.join(root, "autoplay")
                with open(path, "wb") as file:
                    file.write(autoplay)
                os.chmod(path, 0o600)
                file = stack.enter_context(open(path, "rb"))
                fds.append(file.fileno())
                cmd.extend(["--autoplay-fd", str(file.fileno())])
            env = os.environ.copy()
            if decoder is not None:
                env["MSSV_NATIVE_FFMPEG"] = decoder
            with subprocess.Popen(cmd, pass_fds=fds, stdout=subprocess.PIPE,
                                  stderr=subprocess.PIPE, env=env) as proc:
                try:
                    yield address, proc
                finally:
                    if proc.poll() is None:
                        proc.kill()
                        proc.communicate()


def ready(proc):
    assert select.select([proc.stdout], [], [], 5)[0]
    assert proc.stdout.readline() == b"MSSV_NATIVE_DAEMON_LOCAL_READY\n"


def stop(proc):
    proc.send_signal(signal.SIGTERM)
    output, error = proc.communicate(timeout=5)
    assert proc.returncode == 0 and not error
    assert output == b"MSSV_NATIVE_DAEMON_LOCAL_STOPPED\n"


def json_response(response):
    head, body = response.split(b"\r\n\r\n", 1)
    assert head.startswith(b"HTTP/1.1 200 OK\r\n")
    return json.loads(body)


def main():
    with daemon() as (address, proc):
        ready(proc)
        assert get(address, LIST, b"").startswith(b"HTTP/1.1 401 Unauthorized\r\n")
        assert json_response(get(address, LIST)) == []
        assert get(address, b"/api/bot/use/0/(/bot/info)").startswith(b"HTTP/1.1 403 Forbidden\r\n")
        # An incomplete client must not delay graceful shutdown.
        with socket.socket(socket.AF_UNIX) as stalled:
            stalled.connect(address)
            stalled.sendall(b"GET ")
            stop(proc)
    print("Native daemon local process: auth, JSON, denied scope and graceful signal shutdown PASS")

    expected = [
        {"Id": None, "Name": "music (one)", "Server": "fixture.invalid:9987", "Status": 0},
        {"Id": None, "Name": "رادیو", "Server": None, "Status": 0},
    ]
    with daemon("music (one)\tfixture.invalid:9987\nرادیو".encode()) as (address, proc):
        ready(proc)
        template = b"/api/bot/info/template/music%20%28one%29"
        assert json_response(get(address, LIST)) == expected
        assert json_response(get(address, template)) == expected[0]
        assert get(address, template, b"").startswith(b"HTTP/1.1 401 Unauthorized\r\n")
        missing = get(address, b"/api/bot/info/template/unknown")
        assert missing == get(address, b"/api/bot/use/0/(/bot/info)")
        assert get(address, b"/api/bot/connect/template/music").startswith(b"HTTP/1.1 404 ")
        stop(proc)

    invalid = [b"a\na\n", b"a\t\n", b"a\tserver\textra", b"\n", b"\xff", b"n" * 129,
               b"a\t" + b"s" * 257, b"\n".join(str(i).encode() for i in range(97)),
               b"x" * (96 * 386 + 1)]
    for metadata, mode in [(value, 0o600) for value in invalid] + [(b"one", 0o644)]:
        with daemon(metadata, mode) as (_, proc):
            output, error = proc.communicate(timeout=5)
            assert proc.returncode == 2 and not output
            assert error == b"Invalid local daemon template metadata\n"
    print("Native daemon offline templates: authorized list and lookup, rejected invalid startup metadata PASS")

    # Decoder selection must fail before profile parsing or connection.
    # An executable fixture is only inspected, never launched.
    with tempfile.TemporaryDirectory() as root:
        missing = os.path.join(root, "missing")
        non_executable = os.path.join(root, "not-executable")
        with open(non_executable, "wb") as file:
            file.write(b"fixture")
        os.chmod(non_executable, 0o600)
        for decoder in ("relative-decoder", missing, root, non_executable):
            with daemon(autoplay=b"invalid\n", decoder=decoder) as (_, proc):
                output, error = proc.communicate(timeout=5)
                assert proc.returncode == 2 and not output
                assert error == b"Invalid local daemon FFmpeg executable\n"
        with daemon(autoplay=b"invalid\n",
                    decoder=os.path.abspath(sys.executable)) as (_, proc):
            output, error = proc.communicate(timeout=5)
            assert proc.returncode == 2 and not output
            assert error == b"Invalid local daemon autoplay configuration\n"
        with daemon(decoder=missing) as (address, proc):
            ready(proc)
            assert json_response(get(address, LIST)) == []
            stop(proc)
    print("Native daemon decoder preflight: invalid paths rejected, local-only startup preserved PASS")


if __name__ == "__main__":
    main()
