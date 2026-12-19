"""Launcher tests with synthetic input. These do not require a game image."""
import contextlib
import hashlib
from pathlib import Path
import runpy
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import build


class LauncherTests(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        root = Path(tmp.name).resolve()
        self.parent = root / "My Games"
        self.image = root / "Track 03.iso"
        self.image.write_bytes(b"fake")
        self.dest = self.parent / "MSR-3DS"
        engine = root / "bin"
        engine.mkdir()
        digest = hashlib.sha256(b"sample").hexdigest()
        for name in build.ENGINE:
            (engine / name).write_bytes(b"sample")
        (engine / "SHA256SUMS").write_text("".join(f"{digest}  {n}\n" for n in build.ENGINE))
        self.stack = contextlib.ExitStack()
        self.addCleanup(self.stack.close)
        for item in (patch.object(build, "ROOT", root), patch.object(build, "say"),
                     patch.object(build.shutil, "which", return_value="/usr/bin/cc"),
                     patch.object(sys, "platform", "linux")):
            self.stack.enter_context(item)

    def convert(self):
        return build.build(self.image, self.parent, "starter", 2)

    def test_refuses_existing_destination(self):
        self.dest.mkdir(parents=True)
        save = self.dest / "saved game"
        save.write_bytes(b"precious")
        with self.assertRaises(FileExistsError):
            self.convert()
        self.assertEqual(save.read_bytes(), b"precious")

    def test_checksum_before_conversion(self):
        (build.ROOT / "bin" / build.ENGINE[0]).write_bytes(b"wrong")
        with self.assertRaisesRegex(ValueError, "Invalid engine"):
            self.convert()
        self.assertFalse(self.parent.exists())

    def test_bad_input_is_preserved(self):
        with self.assertRaises(build.disc.DiscError):
            self.convert()
        self.assertEqual(self.image.read_bytes(), b"fake")
        self.assertEqual(list(self.parent.iterdir()), [])

    def test_packer_failure_preserves_the_original_diagnostic(self):
        worker_error = subprocess.CalledProcessError(7, ["pack.py", "--source", "private"])
        with patch.object(sys, "argv", ["build.py", "--check", str(self.image)]), \
                patch.object(build.disc, "extract", side_effect=worker_error), \
                self.assertRaises(SystemExit) as result:
            runpy.run_path(build.__file__, run_name="__main__")
        self.assertEqual(result.exception.code, 7)

    def test_conversion_error_leaves_no_launcher(self):
        with patch.object(build.disc, "extract"), patch.object(build.subprocess, "run",
                side_effect=subprocess.CalledProcessError(2, "pack.py")):
            with self.assertRaises(subprocess.CalledProcessError):
                self.convert()
        self.assertEqual(list(self.parent.iterdir()), [])

    def test_incomplete_pack(self):
        with patch.object(build.disc, "extract"), patch.object(build.subprocess, "run"):
            with self.assertRaisesRegex(ValueError, "Missing required pack"):
                self.convert()
        self.assertFalse(self.dest.exists())

    def test_success_with_spaces(self):
        def pack(args, **kwargs):
            self.assertTrue(kwargs["check"])
            out = Path(args[args.index("--out") + 1])
            self.assertFalse(out.exists())
            for name in build.REQUIRED:
                (out / name).parent.mkdir(exist_ok=True, parents=True)
                (out / name).write_bytes(b"sample")

        with patch.object(build.disc, "extract") as read, patch.object(build.subprocess, "run", side_effect=pack):
            self.assertEqual(self.convert(), self.dest)
            self.assertEqual(read.call_args.args[0], self.image)
        self.assertEqual(list(self.parent.iterdir()), [self.dest])
        for name in build.REQUIRED + build.ENGINE:
            self.assertEqual((self.dest / "3ds/msr3ds" / name).read_bytes(), b"sample")


if __name__ == "__main__":
    unittest.main()
