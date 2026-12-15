#!/usr/bin/env python3
"""Measure a synthetic ResourceBenchmark in a fresh, runner-owned cgroup v2.

Run ONLY on the authorized isolated self-hosted runner. The runner must create
a new, dedicated leaf cgroup for each sample, with finite CPU, memory and task
limits, a hard external deadline and guaranteed whole-cgroup teardown. Start
this script as the sole process in that leaf. Never use a production service
cgroup or the runner's shared cgroup. This helper does not create, modify or
kill cgroups, nor does it build, deploy or acquire dependencies.

Example command INSIDE the already isolated cgroup (use the actual pinned
runtime and prebuilt test DLL, and the runner's existing FFmpeg/native paths):

  python3 validation/measure_resource_cgroup.py --backend managed -- \
    dotnet vstest /absolute/path/TS3ABotUnitTests.dll \
    /TestCaseFilter:TestCategory=ResourceBenchmark /Logger:console;verbosity=detailed

Quote the logger argument when invoking from a shell. Repeat with native in a
fresh cgroup with identical limits, environment and test binaries; alternate
order and compare repeated valid samples with matching PCM bytes and SHA-256.
Keep MSSV_TEST_EXPECT_RUNTIME set to 6.0.36 for the exact-runtime comparison.

CPU usage is cumulative for the entire cgroup (including exited FFmpeg
children). Memory is cgroup-charged memory, NOT aggregate process RSS; kernel
memory and cache can be included. Task count includes threads and processes.
The measurement covers the entire command including testhost startup, warmup
and teardown, plus the small wrapper overhead, unlike the inner host sample.
Neither metric is a measurement of live production service performance.
"""

import argparse
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import time

ROOT = Path("/sys/fs/cgroup")
INTERVAL = 0.1
LOG_LIMIT = 4 * 1024 * 1024


def read(cgroup, name):
    return (cgroup / name).read_text(encoding="ascii").strip()


def counters(cgroup, name):
    return {key: int(value) for key, value in
            (line.split() for line in read(cgroup, name).splitlines())}


def current_cgroup():
    paths = [line[3:] for line in Path("/proc/self/cgroup").read_text().splitlines()
             if line.startswith("0::")]
    if len(paths) != 1 or paths[0] == "/":
        raise RuntimeError("A dedicated non-root cgroup v2 is required")
    root = ROOT.resolve(strict=True)
    group = (root / paths[0].lstrip("/")).resolve(strict=True)
    if root not in group.parents or not (root / "cgroup.controllers").is_file():
        raise RuntimeError("Unsupported cgroup mount")
    return group


def require_sole_member(group):
    if any(entry.is_dir() for entry in group.iterdir()):
        raise RuntimeError("Benchmark cgroup must be a leaf")
    members = {int(pid) for pid in read(group, "cgroup.procs").split()}
    if members != {os.getpid()}:
        raise RuntimeError("Benchmark cgroup is shared or has surviving children")
    if int(read(group, "pids.current")) != 1:
        raise RuntimeError("Benchmark wrapper must be the sole task")


def limits(group):
    cpu = read(group, "cpu.max").split()
    memory = read(group, "memory.max")
    tasks = read(group, "pids.max")
    if len(cpu) != 2 or cpu[0] == "max" or memory == "max" or tasks == "max":
        raise RuntimeError("Explicit finite CPU, memory and task limits are required")
    result = {"cpu_quota_us": int(cpu[0]), "cpu_period_us": int(cpu[1]),
              "memory_max_bytes": int(memory), "tasks_max": int(tasks)}
    if min(result.values()) <= 0 or result["tasks_max"] <= 1:
        raise RuntimeError("Invalid benchmark limits")
    return result


def snapshot(group):
    return {"cpu_usage_usec": counters(group, "cpu.stat")["usage_usec"],
            "memory_current_bytes": int(read(group, "memory.current")),
            "tasks_current": int(read(group, "pids.current")),
            "memory_events": counters(group, "memory.events"),
            "pids_events": counters(group, "pids.events")}


def optional_peak(group, name):
    try:
        return int(read(group, name))
    except FileNotFoundError:
        return None


def parse_sample(log, backend, expected_runtime):
    # VSTest detailed console output repeats NUnit stdout once in its
    # indented Standard Output block. Accept that exact echo, not a second
    # distinct sample or two independent unindented sample records.
    matches = re.findall(r"^([ \t]*)MSSV_RESOURCE_SAMPLE[ \t]+([^\r\n]+)\r?$",
                         log, re.MULTILINE)
    if (len(matches) not in (1, 2)
            or (len(matches) == 2 and (matches[0][1] != matches[1][1]
                or bool(matches[0][0]) == bool(matches[1][0])))):
        raise RuntimeError("Expected exactly one inner ResourceBenchmark sample (optional console echo)")
    fields = dict(re.findall(r"(\w+)=([^\s]+)", matches[0][1]))
    if (fields.get("backend") != backend or fields.get("fanout") != "4"
            or fields.get("pcm_bytes") != str(4 * 2 * 48000 * 2 * 2)
            or not re.fullmatch(r"[a-f0-9]{64}", fields.get("sha256", ""))
            or fields.get("runtime") != expected_runtime):
        raise RuntimeError("Inner benchmark backend, runtime or PCM identity mismatch")
    return fields


def measure(args):
    group = current_cgroup()
    require_sole_member(group)
    bounds = limits(group)
    affinity = sorted(os.sched_getaffinity(0))
    env = os.environ.copy()
    env["MSSV_BENCH_BACKEND"] = args.backend
    runtime = env.get("MSSV_TEST_EXPECT_RUNTIME")
    if not runtime:
        raise RuntimeError("MSSV_TEST_EXPECT_RUNTIME must pin the comparison runtime")

    with tempfile.TemporaryFile() as output:
        before = snapshot(group)
        memory_peak = before["memory_current_bytes"]
        tasks_peak = before["tasks_current"]
        lifetime_memory_peak_before = optional_peak(group, "memory.peak")
        lifetime_tasks_peak_before = optional_peak(group, "pids.peak")
        started = time.monotonic()
        # No shell, no production service commands, and no cgroup writes.
        proc = subprocess.Popen(args.command, env=env, stdin=subprocess.DEVNULL,
                                stdout=output, stderr=subprocess.STDOUT)
        try:
            while proc.poll() is None:
                if time.monotonic() - started > args.timeout:
                    raise RuntimeError("Benchmark deadline exceeded; runner must clean the cgroup")
                if os.fstat(output.fileno()).st_size > LOG_LIMIT:
                    raise RuntimeError("Benchmark log exceeded its limit")
                memory_peak = max(memory_peak, int(read(group, "memory.current")))
                tasks_peak = max(tasks_peak, int(read(group, "pids.current")))
                time.sleep(INTERVAL)
        finally:
            # Only the direct child belongs to this Popen object. Native
            # descendants can have separate process groups; the outer runner
            # MUST enforce full cgroup teardown even on errors or interruption.
            if proc.poll() is None:
                proc.kill()
                proc.wait(timeout=5)

        after = snapshot(group)
        elapsed = time.monotonic() - started
        memory_peak = max(memory_peak, after["memory_current_bytes"])
        tasks_peak = max(tasks_peak, after["tasks_current"])
        lifetime_memory_peak_after = optional_peak(group, "memory.peak")
        lifetime_tasks_peak_after = optional_peak(group, "pids.peak")
        if os.fstat(output.fileno()).st_size > LOG_LIMIT:
            raise RuntimeError("Benchmark log exceeded its limit")
        output.seek(0)
        log = output.read(LOG_LIMIT).decode("utf-8", errors="replace")
        print(log, end="" if log.endswith("\n") else "\n", flush=True)

    require_sole_member(group)
    if proc.returncode != 0:
        raise RuntimeError("Benchmark command failed: " + str(proc.returncode))
    if limits(group) != bounds or sorted(os.sched_getaffinity(0)) != affinity:
        raise RuntimeError("Cgroup limits or CPU affinity changed during measurement")
    for key in ("max", "oom", "oom_kill", "oom_group_kill"):
        if after["memory_events"].get(key, 0) != before["memory_events"].get(key, 0):
            raise RuntimeError("Memory limit or OOM event invalidated the sample")
    if after["pids_events"].get("max", 0) != before["pids_events"].get("max", 0):
        raise RuntimeError("Task limit event invalidated the sample")
    cpu_delta = after["cpu_usage_usec"] - before["cpu_usage_usec"]
    if cpu_delta < 0:
        raise RuntimeError("CPU accounting counter regressed")
    inner = parse_sample(log, args.backend, runtime)
    result = {
        "backend": args.backend, "runtime": inner["runtime"],
        "fanout": int(inner["fanout"]), "pcm_bytes": int(inner["pcm_bytes"]),
        "sha256": inner["sha256"], "elapsed_ms": round(elapsed * 1000, 3),
        "cgroup_cpu_usage_usec": cpu_delta,
        "cgroup_initial_memory_bytes": before["memory_current_bytes"],
        "cgroup_sampled_peak_memory_bytes": memory_peak,
        "cgroup_lifetime_peak_memory_before_bytes": lifetime_memory_peak_before,
        "cgroup_lifetime_peak_memory_after_bytes": lifetime_memory_peak_after,
        "cgroup_initial_tasks": before["tasks_current"],
        "cgroup_sampled_peak_tasks": tasks_peak,
        "cgroup_lifetime_peak_tasks_before": lifetime_tasks_peak_before,
        "cgroup_lifetime_peak_tasks_after": lifetime_tasks_peak_after,
        "sample_interval_ms": int(INTERVAL * 1000), "limits": bounds,
        "cpu_affinity": affinity,
    }
    print("MSSV_CGROUP_RESOURCE_SAMPLE " + json.dumps(result, sort_keys=True), flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--backend", choices=("managed", "native"), required=True)
    parser.add_argument("--timeout", type=int, default=60)
    parser.add_argument("command", nargs=argparse.REMAINDER)
    args = parser.parse_args()
    if args.command and args.command[0] == "--":
        args.command.pop(0)
    if not args.command or not 1 <= args.timeout <= 120:
        parser.error("Provide a benchmark command and a timeout from 1 to 120 seconds")
    try:
        measure(args)
    except (OSError, ValueError, KeyError, RuntimeError, subprocess.SubprocessError) as error:
        print("MSSV_CGROUP_RESOURCE_INVALID: " + str(error), file=sys.stderr, flush=True)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
