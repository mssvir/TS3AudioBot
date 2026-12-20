#!/usr/bin/env python3
"""Isolated local process smoke test; no public socket or real credentials."""
import os
import signal
import socket
import subprocess
import sys
import tempfile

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

def main():
    address = "\0mssv-daemon-fixture-" + str(os.getpid())
    with tempfile.TemporaryDirectory() as root, socket.socket(socket.AF_UNIX) as listener:
        listener.bind(address)
        listener.listen(4)
        listener.setblocking(False)
        filename = os.path.join(root, "fixture")
        with open(filename, "wb") as file:
            file.write(b"test:token\n")
        os.chmod(filename, 0o600)
        with open(filename, "rb") as credential:
            cmd = [sys.argv[1], "--listener-fd", str(listener.fileno()),
                   "--credential-fd", str(credential.fileno())]
            with subprocess.Popen(cmd, pass_fds=(listener.fileno(), credential.fileno()),
                                  stdout=subprocess.PIPE, stderr=subprocess.PIPE) as proc:
                try:
                    import select
                    assert select.select([proc.stdout], [], [], 5)[0]
                    assert proc.stdout.readline() == b"MSSV_NATIVE_DAEMON_LOCAL_READY\n"
                    prefix = b"GET /api/bot/list HTTP/1.1\r\nHost: test.invalid\r\n"
                    denied = request(address, prefix + b"\r\n")
                    assert denied.startswith(b"HTTP/1.1 401 Unauthorized\r\n")
                    auth = b"Authorization: Basic dGVzdDp0b2tlbg==\r\n\r\n"
                    ok = request(address, prefix + auth)
                    assert ok.startswith(b"HTTP/1.1 200 OK\r\n") and ok.endswith(b"\r\n\r\n[]")
                    forbidden = request(address, b"GET /api/bot/use/0/(/bot/info) HTTP/1.1\r\nHost: x\r\n" + auth)
                    assert forbidden.startswith(b"HTTP/1.1 403 Forbidden\r\n")
                    # An incomplete client must not delay graceful shutdown.
                    with socket.socket(socket.AF_UNIX) as stalled:
                        stalled.connect(address)
                        stalled.sendall(b"GET ")
                        proc.send_signal(signal.SIGTERM)
                        output, error = proc.communicate(timeout=5)
                        assert proc.returncode == 0 and not error
                        assert output == b"MSSV_NATIVE_DAEMON_LOCAL_STOPPED\n"
                finally:
                    if proc.poll() is None:
                        proc.kill()
                        proc.communicate()
    print("Native daemon local process: auth, JSON, denied scope and graceful signal shutdown PASS")

if __name__ == "__main__":
    main()
