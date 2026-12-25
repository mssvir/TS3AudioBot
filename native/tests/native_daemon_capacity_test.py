#!/usr/bin/env python3
"""Functional capacity checks only. No voice transport, load or production data."""
import pathlib
import runpy

fixture = runpy.run_path(str(pathlib.Path(__file__).with_name("native_daemon_local_test.py")))
daemon, ready, stop = (fixture[key] for key in ("daemon", "ready", "stop"))
get, json_response, LIST = (fixture[key] for key in ("get", "json_response", "LIST"))


def metadata(count):
    return "\n".join(f"fixture-{i:02d}\tlocal.invalid:9987" for i in range(count)).encode()


def main():
    # 57 configured profiles are represented accurately by the real
    # daemon's local API. These are offline templates, not connected bots.
    with daemon(metadata(57)) as (address, proc):
        ready(proc)
        rows = json_response(get(address, LIST))
        assert rows == [
            {"Id": None, "Name": f"fixture-{i:02d}", "Server": "local.invalid:9987", "Status": 0}
            for i in range(57)
        ]
        stop(proc)
    # Verify the explicit admission boundary, including JSON escaping
    # for long names/servers. This is a fixed functional fixture, not load.
    names = [f"{i:02d}" + "\\" * 126 for i in range(96)]
    servers = ['"' * 256] * 96
    data = "\n".join(f"{n}\t{s}" for n, s in zip(names, servers)).encode()
    with daemon(data) as (address, proc):
        ready(proc)
        # Read a bounded larger response; inherited local socket only.
        import socket
        with socket.socket(socket.AF_UNIX) as s:
            s.settimeout(3)
            s.connect(address)
            s.sendall(b"GET /api/bot/list HTTP/1.1\r\nHost: fixture\r\nAuthorization: Basic dGVzdDp0b2tlbg==\r\n\r\n")
            body = bytearray()
            while True:
                block = s.recv(4096)
                if not block:
                    break
                body.extend(block)
                assert len(body) <= 160 * (2 * (128 + 256) + 96) + 2048
        rows = json_response(bytes(body))
        assert len(rows) == 96
        assert all(r == {"Id": None, "Name": n, "Server": v, "Status": 0}
                   for r, n, v in zip(rows, names, servers))
        stop(proc)
    with daemon(metadata(97)) as (_, proc):
        stdout, stderr = proc.communicate(timeout=5)
        assert proc.returncode == 2 and not stdout
        assert stderr == b"Invalid local daemon template metadata\n"
    print("NATIVE_DAEMON_CAPACITY_PASS")


if __name__ == "__main__":
    main()
