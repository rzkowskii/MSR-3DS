"""Exercise the portable bootstrap without prompts, network access or program installs."""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
SCRIPT = ROOT / "builder/runtime.sh"

# Use an isolated cache and a simulated Linux desktop on any Unix host. Keep
# the real digest comparison. Only the picker and transfer tools are stubs.
HARNESS = r"""
set -eu
os=Linux
. "$1"
uname() { printf '%s\n' x86_64; }
ask_runtime() {
    printf 'asked\n'
    [ "$answer" = yes ]
}
runtime_message() { printf '%s\n' "$1" >&2; exit 1; }
curl() { printf 'transfer\n'; printf 'bad file' > "$archive"; }
wget() { exit 71; }
tar() { printf 'unpack\n'; exit 72; }
works() { printf 'execute\n'; return 1; }
prepare_runtime
echo launched
"""


@unittest.skipUnless(os.name == "posix", "uses the macOS and Linux bootstrap")
class RuntimeTests(unittest.TestCase):
    def trial(self, answer):
        with tempfile.TemporaryDirectory() as folder:
            dest = Path(folder) / "Local cache"
            env = dict(os.environ, HOME=folder, XDG_CACHE_HOME=str(dest), answer=answer)
            result = subprocess.run(["/bin/sh", "-c", HARNESS, "runtime", str(SCRIPT)],
                                    cwd=folder, env=env, capture_output=True, text=True, timeout=12)
            self.assertFalse([p for p in dest.rglob("*") if not p.is_dir() or p.name.startswith(".setup-")])
            return result

    def test_decline_does_not_download(self):
        result = self.trial("no")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(result.stdout.splitlines(), ["asked"])

    def test_damaged_download_cannot_reach_extraction(self):
        result = self.trial("yes")
        self.assertEqual(result.returncode, 1, result.stderr)
        self.assertEqual(result.stdout.splitlines(), ["asked", "transfer"])
        self.assertIn("Could not download or verify Python", result.stderr)


if __name__ == "__main__":
    unittest.main()
