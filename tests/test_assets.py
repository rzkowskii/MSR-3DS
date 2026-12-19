"""Synthetic conversion checks. No game data or emulator required."""
import hashlib
import json
from pathlib import Path
import shutil
import struct
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "builder"))
import pack
import area_textures
import frontend_bg_pack as backdrop
import pica_tex
import vehicle_plate
import vpak
import world_materials


class TextureCacheTests(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.cached = Path(folder.name) / "city_024.tex"
        self.staged = self.cached.with_name(".worker.city_024.tex")
        self.staged.write_bytes(b"texture")

    def test_two_writers_with_an_active_reader(self):
        self.cached.write_bytes(b"texture")
        with self.cached.open("rb") as reader:
            world_materials.publish_cached_file(self.staged, self.cached)
            self.assertEqual(reader.read(), b"texture")
        self.assertEqual(self.cached.read_bytes(), b"texture")
        self.assertFalse(self.staged.exists())

    def test_concurrent_windows_publication(self):
        for error in (FileExistsError, PermissionError):
            with self.subTest(error=error), patch.object(world_materials.os, "rename", side_effect=error):
                self.cached.write_bytes(b"texture")
                self.staged.write_bytes(b"texture")
                world_materials.publish_cached_file(self.staged, self.cached)
                self.assertEqual(self.cached.read_bytes(), b"texture")
                self.assertFalse(self.staged.exists())

    def test_missing_or_different_cache_does_not_hide_write_errors(self):
        with patch.object(world_materials.os, "rename", side_effect=PermissionError):
            with self.assertRaises(PermissionError):
                world_materials.publish_cached_file(self.staged, self.cached)
            self.cached.write_bytes(b"different")
            with self.assertRaises(PermissionError):
                world_materials.publish_cached_file(self.staged, self.cached)
        self.assertEqual(self.cached.read_bytes(), b"different")
        self.assertEqual(self.staged.read_bytes(), b"texture")


@unittest.skipUnless(pack.msr_native.host() or shutil.which("cc"), "requires native converters")
class TextureTests(unittest.TestCase):
    def test_vq_texel_order_and_colour(self):
        palette = struct.pack("<4H", 0xF800, 0x07E0, 0x001F, 0xFFFF) + bytes(2040)
        _, _, pixels = area_textures.decode((8, 8, 0, 0, palette + bytes(16)))
        self.assertEqual(pixels[:8], bytes([255, 0, 0, 255, 0, 0, 255, 255]))
        self.assertEqual(pixels[32:40], bytes([0, 255, 0, 255, 255, 255, 255, 255]))
        with self.assertRaises(ValueError):
            area_textures.decode((8, 8, 0, 0, palette + bytes(15)))

    def test_swizzle_and_alpha(self):
        # Use an asymmetric rectangle so exchanging rows, columns or tiles fails.
        pixels = bytes((x * 29 + 17) % 256 for x in range(16 * 8 * 4))
        _, _, tiled = pica_tex.encode("rgba8", 16, 8, pixels, premul=False)
        self.assertEqual(pica_tex.decode_tex("rgba8", 16, 8, tiled), pixels)
        _, _, premultiplied = pica_tex.encode("rgba8", 16, 8, pixels)
        expected = bytearray(pixels)
        for i in range(0, len(pixels), 4):
            for j in range(i, i + 3):
                expected[j] = expected[j] * pixels[i + 3] // 255
        self.assertEqual(pica_tex.decode_tex("rgba8", 16, 8, premultiplied), expected)
        for fmt, word in (("rgb565", 0xF800), ("rgba4", 0xF008), ("rgba5551", 0xF801)):
            _, _, payload = pica_tex.encode(fmt, 8, 8, bytes([255, 0, 0, 128]) * 64, premul=False)
            self.assertEqual(payload, struct.pack("<H", word) * 64)

    def test_menu_backdrop(self):
        pages = struct.pack("<H", 0xF800) * (5 * 256 * 256)
        for width in (320, 400):
            image = backdrop.pack(pages, width)
            self.assertEqual(image[:12], struct.pack("<4sHHHH", b"MSBG", width, 240, 512, 256))
            row = struct.pack("<H", 0xF800) * (width * 8) + bytes((512 - width) * 16)
            self.assertEqual(image[12:], bytes(16 * 512 * 2) + row * 30)
        with self.assertRaises(ValueError):
            backdrop.pack(pages[:-1], 400)

    def test_invalid_dimensions(self):
        with self.assertRaises(ValueError):
            pica_tex.encode("rgba8", 1, 8, bytes(32))
        with self.assertRaises(ValueError):
            pica_tex.encode("rgba8", 16, 8, bytes(4))


class PackTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.base = Path(temp.name)

    def test_runtime_text_has_3ds_line_endings(self):
        (self.base / "models").mkdir()
        (self.base / "car_materials.txt").write_bytes(
            b"MSRM3\r\n0 3 textures/car_0.tex 0\r\n3 6 textures/car_1.tex 1\r\n")
        self.assertEqual(vehicle_plate.write_plate(self.base, 1), (3, 6))
        self.assertEqual((self.base / vehicle_plate.NAME).read_bytes(), b"MSRNP1 3 6\n")

    def test_vehicle_regions(self):
        for circuit, region in [("STJAMES 27", "uk"), ("PACIFIC 01", "sf"), ("ASAKUSA 11", "jp")]:
            self.assertEqual(pack.assets.vehicle_plate_region(circuit), region)

    def test_grid_order_is_stable(self):
        self.assertEqual(pack.roster.grid_slots([2.0, 1.0, 1.0, 4.0]), [2, 0, 1, 3])

    def test_extraction_recheck(self):
        files = self.base / "work/files"
        files.mkdir(parents=True)
        data = b"example"
        rows = [dict(name="EXAMPLE", length=len(data), sha256=hashlib.sha256(data).hexdigest())]
        (files / "EXAMPLE").write_bytes(data)
        (files.parent / "manifest.json").write_text(json.dumps(dict(files=rows)))
        with patch.object(pack.disc_reader, "CONTENT_ID", pack.disc_reader._fingerprint(rows)):
            self.assertEqual(pack.verified_files(self.base), files)
            (files / "EXAMPLE").write_bytes(b"changed")
            with self.assertRaises(ValueError):
                pack.verified_files(self.base)

    def test_does_not_replace_output(self):
        path = self.base / "existing"
        path.mkdir()
        marker = path / "existing save"
        marker.write_bytes(b"untouched")
        with self.assertRaisesRegex(ValueError, "new output folder"):
            pack.build(self.base, path)
        self.assertEqual(marker.read_bytes(), b"untouched")

    def test_does_not_replace_broken_link(self):
        path = self.base / "broken link"
        try:
            path.symlink_to(self.base / "missing")
            path.lstat()
        except OSError as exc:
            self.skipTest(f"cannot create and inspect a symbolic link here ({exc.errno})")
        with self.assertRaisesRegex(ValueError, "new output folder"):
            pack.build(self.base, path)
        self.assertTrue(path.is_symlink())

    def test_archive_against_local_files(self):
        for top in ("circuits", "vehicles"):
            folder = self.base / top / "sample"
            folder.mkdir(parents=True)
            (folder / "data.bin").write_bytes(bytes(range(256)) * 40)
        path = vpak.build(self.base, jobs=1)
        with vpak.Vpak(path) as archive:
            self.assertEqual(archive.verify(), [])
            self.assertEqual(archive.verify_against(self.base), [])
            (self.base / "circuits/sample/data.bin").write_bytes(b"changed")
            self.assertTrue(archive.verify_against(self.base))


if __name__ == "__main__":
    unittest.main()
