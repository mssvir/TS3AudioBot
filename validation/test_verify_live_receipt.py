import copy
import unittest

from verify_live_receipt import MARKERS, verify


class ReceiptTests(unittest.TestCase):
    def setUp(self):
        self.expected = dict(source_sha="a"*40, artifact_sha256="b"*64,
                             binary_sha256="c"*64, repository="example/repo",
                             workflow="approved.yml", runner="test-runner",
                             run_id=123, run_attempt=1, endpoint="test.invalid:9987",
                             channel_id=42, mode="login")
        self.receipt = dict(self.expected, runner_environment="self-hosted",
                            exit_code=0, timed_out=False, cleanup_verified=True,
                            markers=copy.deepcopy(MARKERS["login"]))

    def test_login(self):
        self.assertIsNone(verify(self.expected, self.receipt))

    def test_playback(self):
        self.expected["mode"] = self.receipt["mode"] = "playback"
        self.receipt["markers"] = copy.deepcopy(MARKERS["playback"])
        self.assertIsNone(verify(self.expected, self.receipt))

    def test_receiver(self):
        self.expected["mode"] = self.receipt["mode"] = "receiver"
        self.receipt["markers"] = copy.deepcopy(MARKERS["receiver"])
        self.assertIsNone(verify(self.expected, self.receipt))
        marks = self.receipt["markers"]
        for invalid in (MARKERS["login"], MARKERS["playback"], marks[:-1],
                        marks[:4] + marks[5:], marks[:4] + [marks[5], marks[4], marks[6]],
                        marks + [marks[-1]]):
            with self.subTest(markers=invalid):
                self.assertIsNotNone(verify(self.expected, dict(self.receipt, markers=invalid)))
        self.assertIsNotNone(verify(self.expected, dict(self.receipt, cleanup_verified=False)))
        self.assertIsNotNone(verify(self.expected, dict(self.receipt, exit_code=1)))
        self.assertIsNotNone(verify(self.expected, dict(self.receipt, timed_out=True)))

    def test_every_pin(self):
        for key, value in self.expected.items():
            with self.subTest(key=key):
                changed = dict(self.receipt)
                changed[key] = value + 1 if type(value) is int else value + "x"
                self.assertIsNotNone(verify(self.expected, changed))

    def test_hosted_and_failed_and_timeout_and_cleanup(self):
        for key, value in (("runner_environment", "github-hosted"),
                           ("exit_code", 1), ("exit_code", False),
                           ("timed_out", True), ("cleanup_verified", False)):
            with self.subTest(key=key, value=value):
                self.assertIsNotNone(verify(self.expected, dict(self.receipt, **{key: value})))

    def test_incomplete_reordered_duplicate_and_extra_markers(self):
        marks = self.receipt["markers"]
        for invalid in (marks[:-1], list(reversed(marks)), marks + marks[-1:],
                        marks + ["unknown"]):
            self.assertIsNotNone(verify(self.expected, dict(self.receipt, markers=invalid)))

    def test_schema_and_boolean_ids(self):
        self.assertIsNotNone(verify(self.expected, dict(self.receipt, extra=True)))
        self.assertIsNotNone(verify(self.expected, dict(self.receipt, run_attempt=True)))

    def test_invalid_expected(self):
        self.assertIsNotNone(verify(dict(self.expected, mode=[]), self.receipt))
        self.assertIsNotNone(verify(dict(self.expected, source_sha="a"), self.receipt))
        self.assertIsNotNone(verify(dict(self.expected, channel_id=True), self.receipt))


if __name__ == "__main__":
    unittest.main()
