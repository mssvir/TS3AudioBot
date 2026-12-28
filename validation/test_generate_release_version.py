import subprocess
import tempfile
import unittest
from pathlib import Path
from generate_release_version import generate, render


class ReleaseIdentityTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.git('init', '-q')
        self.git('config', 'user.name', 'Fixture')
        self.git('config', 'user.email', 'fixture@example.invalid')
        (self.root / 'build_number.txt').write_text('275\n')
        self.git('add', 'build_number.txt')
        self.git('commit', '-qm', 'fixture')
        self.commit = self.git('rev-parse', 'HEAD')
        self.output = self.root / 'TS3AudioBot/obj/Release/net6.0/Version.g.cs'

    def git(self, *args):
        return subprocess.check_output(['git', '-C', str(self.root), *args], text=True).strip()

    def test_exact_identity_and_reproducibility(self):
        first = generate(self.root, self.output, self.commit, 'Release')
        self.assertIn('0.13.276-' + self.commit[:12], first)
        self.assertIn(self.commit, first)
        self.assertEqual(self.output.read_text(), first)
        self.assertEqual(generate(self.root, self.output, self.commit, 'Release'), first)
        self.assertEqual((self.root / 'build_number.txt').read_text(), '275\n')

    def test_wrong_commit_and_invalid_configuration(self):
        for commit, config in [('0' * 40, 'Release'), (self.commit, 'Debug'), ('bad', 'Release')]:
            with self.subTest(commit=commit, config=config), self.assertRaises(ValueError):
                generate(self.root, self.output, commit, config)
        self.assertFalse(self.output.exists())

    def test_dirty_tracked_checkout_rejected(self):
        (self.root / 'build_number.txt').write_text('276\n')
        with self.assertRaises(ValueError):
            generate(self.root, self.output, self.commit, 'Release')

    def test_bad_output_path_rejected(self):
        with self.assertRaises(ValueError):
            generate(self.root, self.root / 'Version.g.cs', self.commit, 'Release')

    def test_invalid_version_and_commit(self):
        for commit, number in [('x' * 40, 1), ('0' * 40, 0), ('0' * 40, 65535)]:
            with self.subTest(commit=commit, number=number), self.assertRaises(ValueError):
                render(commit, number)


if __name__ == '__main__':
    unittest.main()
