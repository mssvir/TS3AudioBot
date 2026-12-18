"""Offline unit tests for the cgroup collector (no real cgroup mutations).

Run on the authorized self-hosted runner:
    python3 -m unittest discover -s validation -p test_measure_resource_cgroup.py
"""

import os
from pathlib import Path
import tempfile
import unittest

from measure_resource_cgroup import limits, parse_sample, require_sole_member


class SampleTests(unittest.TestCase):
    def setUp(self):
        self.sample = ("MSSV_RESOURCE_SAMPLE backend=managed runtime=6.0.36 "
                       "fanout=4 pcm_bytes=1536000 sha256=" + "a" * 64
                       + " elapsed_ms=2100.0 host_cpu_ms=30.0\n")

    def test_valid_sample(self):
        fields = parse_sample(self.sample, "managed", "6.0.36")
        self.assertEqual(fields["sha256"], "a" * 64)

    def test_accepts_exact_indented_console_echo(self):
        fields = parse_sample(self.sample + "Standard Output:\n " + self.sample,
                              "managed", "6.0.36")
        self.assertEqual(fields["sha256"], "a" * 64)

    def test_requires_exactly_one_sample(self):
        for log in ("no sample", self.sample * 2, self.sample + " " + self.sample.replace("2100.0", "2101.0"),
                    self.sample + " " + self.sample + " " + self.sample):
            with self.subTest(log=log):
                with self.assertRaises(RuntimeError):
                    parse_sample(log, "managed", "6.0.36")

    def test_rejects_mismatched_identity(self):
        cases = [
            ("backend=managed", "backend=native"),
            ("runtime=6.0.36", "runtime=10.0.0"),
            ("fanout=4", "fanout=1"),
            ("pcm_bytes=1536000", "pcm_bytes=0"),
            ("sha256=" + "a" * 64, "sha256=invalid"),
        ]
        for old, new in cases:
            with self.subTest(new=new):
                with self.assertRaises(RuntimeError):
                    parse_sample(self.sample.replace(old, new), "managed", "6.0.36")


class IsolationTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.group = Path(self.temp.name)
        self.write("cgroup.procs", str(os.getpid()))
        self.write("pids.current", "1")
        self.write("cpu.max", "200000 100000")
        self.write("memory.max", "536870912")
        self.write("pids.max", "128")

    def write(self, name, value):
        (self.group / name).write_text(value + "\n", encoding="ascii")

    def test_valid_leaf_and_limits(self):
        require_sole_member(self.group)
        self.assertEqual(limits(self.group), {
            "cpu_quota_us": 200000, "cpu_period_us": 100000,
            "memory_max_bytes": 536870912, "tasks_max": 128})

    def test_rejects_shared_group(self):
        self.write("cgroup.procs", str(os.getpid()) + "\n" + str(os.getpid() + 1))
        with self.assertRaises(RuntimeError):
            require_sole_member(self.group)

    def test_rejects_nested_group(self):
        (self.group / "child").mkdir()
        with self.assertRaises(RuntimeError):
            require_sole_member(self.group)

    def test_rejects_extra_tasks(self):
        self.write("pids.current", "2")
        with self.assertRaises(RuntimeError):
            require_sole_member(self.group)

    def test_rejects_unbounded_limits(self):
        for name, bounded, unbounded in [
                ("cpu.max", "200000 100000", "max 100000"),
                ("memory.max", "536870912", "max"),
                ("pids.max", "128", "max")]:
            with self.subTest(name=name):
                self.write(name, unbounded)
                with self.assertRaises(RuntimeError):
                    limits(self.group)
                self.write(name, bounded)


if __name__ == "__main__":
    unittest.main()
