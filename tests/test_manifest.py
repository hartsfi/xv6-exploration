#!/usr/bin/env python3
"""Keep generated syscall assembly out of the source-input manifest."""
from contextlib import chdir
from pathlib import Path
import tempfile
import unittest

from compare import source_hashes


class SourceManifestTest(unittest.TestCase):
    def test_generated_syscall_stub_is_not_a_source_input(self):
        with tempfile.TemporaryDirectory() as directory, chdir(directory):
            Path("Makefile").write_text("# source fixture\n")
            Path("user").mkdir()
            Path("user/usys.pl").write_text("# syscall generator\n")
            Path("user/usys.S").write_text("# generated build output\n")
            hashes = source_hashes()
            self.assertIn("Makefile", hashes)
            self.assertIn("user/usys.pl", hashes)
            self.assertNotIn("user/usys.S", hashes)


if __name__ == "__main__":
    unittest.main()
