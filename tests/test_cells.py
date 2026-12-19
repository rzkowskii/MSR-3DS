"""Visibility checks using only synthetic geometry and bit streams."""
import array
import shutil
import struct
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "builder"))
import cells


class VisibilityTests(unittest.TestCase):
    def test_paired_manifest(self):
        fields = "MSR3\ncity_texture_archive=city_textures.bin\n"
        night = cells._manifest(fields + "scene_variant=night\n", None)
        pair = ("A", cells.fnv(night))
        day = cells._manifest(fields + "scene_variant=day\nnight_manifest_fnv=12345678\n", pair)
        self.assertEqual(day.count(b"night_manifest_fnv="), 1)
        self.assertIn(f"night_manifest_fnv={pair[1]:08x}\n".encode(), day)
        self.assertEqual(cells._manifest(day.decode(), pair), day)
        for manifest in (day, night):
            self.assertEqual(manifest.count(b"city_cells=city_cells.bin\n"), 1)
            self.assertEqual(manifest.count(b"city_pvs=city_pvs.bin\n"), 1)

    def test_visible_streams(self):
        # The first stream hides a whole subtree in one bit. The second visits all nodes.
        streams = struct.pack("<I", 8) + b"\x01" + bytes(23)
        subtree = [64] + [0] * 64
        self.assertEqual(cells.check_streams(streams, subtree, {0, 1}), 2)
        with self.assertRaises(cells.CellsError):
            cells.check_streams(streams, subtree, {0, 2})
        with self.assertRaises(cells.CellsError):
            cells.check_streams(streams[:-8], subtree, {0, 1})

    def test_ranges_cover_geometry_once(self):
        batches = [(0, 6, "a"), (6, 3, "b")]
        valid = [(0, 1, 0, 0), (6, 1, 1, 0), (3, 1, 0, 1)]
        cells.check_coverage(valid, batches, 9)
        for invalid in (valid[:-1], valid + valid[:1], [(0, 3, 0, 0)]):
            with self.assertRaises(cells.CellsError):
                cells.check_coverage(invalid, batches, 9)

    def test_texture_rank_per_byte(self):
        self.assertEqual(cells.rank_textures([[3, 2, 0], [1, 1, 0]],
                                             ["a", "b", "c"], {"a": 32, "b": 8, "c": 1}),
                         [1, 0, 255])

    @unittest.skipUnless(cells.msr_native.host() or shutil.which("cc"), "requires native converters")
    def test_occlusion(self):
        camera = array.array("f", [0, 0, 0, 0, 0, 1, 1, 0, 0, 0, 1, 0])
        # A nearer triangle fills the same view as the farther triangle.
        triangles = array.array("f", [-1, -1, 2, 1, -1, 2, 0, 1, 2,
                                      -2, -2, 4, 2, -2, 4, 0, 2, 4])
        with tempfile.TemporaryDirectory() as scratch:
            kernel = cells.build_kernel(scratch)
            frame, = cells.coverage(kernel, triangles, array.array("H", [0, 1]),
                                    array.array("B", [0, 0]), camera)
            self.assertGreater(frame[0], 0)
            self.assertEqual(frame[1], 0)


if __name__ == "__main__":
    unittest.main()
