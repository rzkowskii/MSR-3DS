"""Synthetic ISO, raw data track and descriptor tests. No game files needed."""
import hashlib
import json
import struct
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "builder"))
import disc

BLOCK = 2048
PAYLOAD = bytes(range(256)) * 9 + b"last byte"


def record(name, extent, length, folder=False):
    raw = bytearray(33 + len(name) + (len(name) % 2 == 0))
    raw[0] = len(raw)
    for offset, n in [(2, extent), (10, length)]:
        struct.pack_into("<I", raw, offset, n)
        struct.pack_into(">I", raw, offset + 4, n)
    raw[25] = 2 if folder else 0
    raw[32] = len(name)
    raw[33:33 + len(name)] = name
    return raw


def fixture(path, base=45000, raw=False, padded=False, name=b"SAMPLE.DAT;1", duplicate=False):
    blocks = [bytearray(BLOCK) for _ in range(24)]
    pvd = blocks[16]
    pvd[:7] = b"\x01CD001\x01"
    pvd[128:132] = b"\x00\x08\x08\x00"
    root = record(b"\0", base + 20, BLOCK, True)
    pvd[156:190] = root
    sub = record(b"\0", base + 21, BLOCK, True)
    root_row = root + record(b"\1", base + 20, BLOCK, True) + record(b"DIR", base + 21, BLOCK, True)
    blocks[20][:len(root_row)] = root_row
    data = record(name, base + 22, len(PAYLOAD))
    sub_row = sub + record(b"\1", base + 20, BLOCK, True) + data * (2 if duplicate else 1)
    blocks[21][:len(sub_row)] = sub_row
    blocks[22][:] = PAYLOAD[:BLOCK]
    blocks[23][:len(PAYLOAD) - BLOCK] = PAYLOAD[BLOCK:]
    with path.open("xb") as out:
        if padded:
            out.seek(45000 * BLOCK)
        for block in blocks:
            if raw:
                out.write(disc.SYNC + b"\x00\x00\x00\x01" + block + bytes(288))
            else:
                out.write(block)
    return path


class ImageTests(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.root = Path(directory.name)
        fields = b"DIR/SAMPLE.DAT\0" + str(len(PAYLOAD)).encode() + b"\0"
        for key, suffix in (("INDEX_ID", b""), ("CONTENT_ID", hashlib.sha256(PAYLOAD).digest())):
            setting = patch.object(disc, key, hashlib.sha256(fields + suffix).hexdigest())
            setting.start()
            self.addCleanup(setting.stop)

    def test_layouts(self):
        for label, options, stride in (("track", {"raw": True}, 2352), ("cooked", {}, 2048),
                                       ("rebased", {"base": 0}, 2048), ("full", {"padded": True}, 2048)):
            with self.subTest(label=label):
                image = fixture(self.root / (label + ".iso"), **options)
                self.assertEqual(disc.inspect(image)["sector_size"], stride)
                progress = []
                files = disc.extract(image, self.root / label, progress.append)
                self.assertEqual((files / "DIR/SAMPLE.DAT").read_bytes(), PAYLOAD)
                manifest = json.loads((files.parent / "manifest.json").read_bytes())
                self.assertEqual(manifest["files"][0]["sha256"], hashlib.sha256(PAYLOAD).hexdigest())
                self.assertTrue(progress)
                with self.assertRaises(disc.DiscError):
                    disc.extract(image, self.root / label)

    def test_descriptors(self):
        fixture(self.root / "Track 3.bin", raw=True)
        gdi = self.root / "game.gdi"
        cue = self.root / "game.cue"
        gdi.write_text('3\n3 45000 4 2352 "Track 3.bin" 0\n')
        cue.write_text('FILE "Track 3.bin" BINARY\n  TRACK 03 MODE1/2352\n    INDEX 01 00:00:00\n')
        for path in (gdi, cue):
            self.assertEqual(disc.inspect(path)["sector_size"], 2352)

    def test_bad_descriptors(self):
        sub = self.root / "sub"
        sub.mkdir()
        fixture(self.root / "outside.bin", raw=True)
        gdi = sub / "game.gdi"
        for name in ("../outside.bin", r"..\outside.bin", "/outside.bin", "C:outside.bin", "missing.bin"):
            gdi.write_text(f"3\n3 45000 4 2352 {name} 0\n")
            with self.subTest(name=name), self.assertRaises(disc.DiscError):
                disc.inspect(gdi)
        fixture(sub / "track.bin", raw=True)
        cue = sub / "game.cue"
        cue.write_text('FILE "../outside.bin" BINARY\nTRACK 03 MODE1/2352\nINDEX 01 00:00:00\n')
        with self.assertRaises(disc.DiscError):
            disc.inspect(cue)
        for line in ("3 45000 4 2352 track.bin 0\n" * 2, "3 45000 4 2352 track.bin 2",
                     "3 45000 4 2048 track.bin 0", " " * 65537):
            gdi.write_text(line)
            with self.assertRaises(disc.DiscError):
                disc.inspect(gdi)

    def test_invalid_entries(self):
        for i, name in enumerate((b"../X", b"..", b"X/Y", b"X\\Y", b"X:Y", b"CON", b".hidden", b"A;2")):
            with self.subTest(name=name), self.assertRaises(disc.DiscError):
                disc.inspect(fixture(self.root / f"bad{i}.iso", name=name))
        with self.assertRaises(disc.DiscError):
            disc.inspect(fixture(self.root / "duplicate.iso", duplicate=True))

    def test_tampered_or_truncated_data(self):
        broken = fixture(self.root / "broken.iso")
        with broken.open("r+b") as image:
            image.seek(22 * BLOCK)
            image.write(b"?")
        out = self.root / "output"
        with self.assertRaisesRegex(disc.DiscError, "verification"):
            disc.extract(broken, out)
        self.assertFalse((out / "work/files").exists())
        self.assertFalse((out / "work/manifest.json").exists())
        with broken.open("r+b") as image:
            image.truncate(23 * BLOCK)
        with self.assertRaises(disc.DiscError):
            disc.inspect(broken)

    def test_invalid_raw_sector(self):
        raw = fixture(self.root / "bad.bin", raw=True)
        with raw.open("r+b") as image:
            image.seek(22 * 2352 + 15)
            image.write(b"\x02")
        with self.assertRaisesRegex(disc.DiscError, "MODE1"):
            disc.extract(raw, self.root / "output")

    def test_reject_symlinks(self):
        image = fixture(self.root / "good.iso")
        directory = self.root / "other"
        directory.mkdir()
        try:
            (self.root / "work").symlink_to(directory, target_is_directory=True)
            (self.root / "track.bin").symlink_to(image)
            # Some compatibility layers report success without creating links.
            (self.root / "work").lstat()
            (self.root / "track.bin").lstat()
        except OSError as exc:
            self.skipTest(f"cannot create and inspect symbolic links here ({exc.errno})")
        with self.assertRaises(disc.DiscError):
            disc.extract(image, self.root)
        with self.assertRaises(disc.DiscError):
            disc.extract(image, self.root / "work")
        with self.assertRaises(disc.DiscError):
            disc.inspect(self.root / "track.bin")
        self.assertFalse(list(directory.iterdir()))


if __name__ == "__main__":
    unittest.main()
