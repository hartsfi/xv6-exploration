#!/usr/bin/env python3
"""Check that a timed-out real QEMU run leaves its console evidence on disk."""
from pathlib import Path
import tempfile
import subprocess
import sys
import unittest


class RunnerEvidenceTest(unittest.TestCase):
    def test_timeout_keeps_partial_console(self):
        # The two workers need at least twelve 100-ms CPU ticks each.
        # A one-second deadline must interrupt this test, not finish it.
        with tempfile.TemporaryDirectory() as directory:
            output = Path(directory) / "console.txt"
            result = subprocess.run([sys.executable, "tests/run.py", "schedemo 4",
                                     "--timeout", "1", "--output", str(output)],
                                    text=True, capture_output=True, timeout=15)
            self.assertNotEqual(result.returncode, 0)
            self.assertIn("did not return to the shell prompt", result.stderr)
            self.assertTrue(output.exists(), "Timeout discarded the console evidence")
            text = output.read_text()
            self.assertIn("xv6 kernel is booting", text)
            self.assertIn("$ schedemo 4", text)


if __name__ == "__main__":
    unittest.main()
