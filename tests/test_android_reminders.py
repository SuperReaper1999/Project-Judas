"""Exercise the shipping session policy against a recording host."""
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest


class ReminderTests(unittest.TestCase):
    def test_local_reminder_session(self):
        root = Path(__file__).resolve().parents[1]
        home = os.environ.get("JAVA_HOME")
        javac = str(Path(home) / "bin/javac") if home else shutil.which("javac")
        if not javac or not Path(javac).is_file():
            self.skipTest("JDK unavailable")
        java = Path(javac).with_name("java")
        with tempfile.TemporaryDirectory() as out:
            subprocess.run([
                javac, "--release", "8", "-encoding", "UTF-8", "-d", out,
                root / "platform/android/java/org/projectjudas/runtime/ReminderSession.java",
                root / "tests/android/ReminderSessionTest.java",
            ], check=True, timeout=30)
            subprocess.run([java, "-cp", out, "org.projectjudas.runtime.ReminderSessionTest"],
                           check=True, timeout=30)
