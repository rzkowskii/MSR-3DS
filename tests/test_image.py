"""Check the downloadable tool, cartridge headers and outputs with synthetic fixtures."""
import hashlib
import io
from pathlib import Path
import struct
import sys
import tempfile
import unittest
from unittest.mock import patch
import zipfile

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import build
from builder import image


def card():
    data = bytearray(6 * 512)
    data[0x100:0x104] = b"NCSD"
    struct.pack_into("<II", data, 0x120, 1, 5)
    data[0x300:0x304] = b"NCCH"
    struct.pack_into("<I", data, 0x304, 5)
    struct.pack_into("<Q", data, 0x318, 0x000400000F4D5300)
    data[0x350:0x35A] = b"CTR-P-MSR3"
    data[0x38F] = 4
    struct.pack_into("<II", data, 0x3A0, 1, 1)
    struct.pack_into("<II", data, 0x3B0, 2, 3)
    data[1536:1540] = b"IVFC"
    return data


def archive(name):
    buf = io.BytesIO()
    with zipfile.ZipFile(buf, "w") as zf:
        zf.writestr(name, b"demo")
    return buf.getvalue()


class ImageTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.path = self.root / image.NAME

    def test_readback(self):
        data = card()
        self.path.write_bytes(data)
        self.assertEqual(image.validate(self.path, 1536), len(data))
        with self.assertRaisesRegex(ValueError, "fit"):
            image.validate(self.path, 1537)
        self.path.write_bytes(data[:-1])
        with self.assertRaisesRegex(ValueError, "truncated"):
            image.validate(self.path)

    def test_bad_header_title_flags_extents_or_filesystem(self):
        for offset in (0x100, 0x120, 0x124, 0x300, 0x304, 0x31B, 0x350, 0x38F, 0x3A0,
                       0x3A4, 0x3B0, 0x3B4, 1536):
            with self.subTest(offset=offset):
                data = card()
                data[offset] ^= 0xFF
                self.path.write_bytes(data)
                with self.assertRaises(ValueError):
                    image.validate(self.path)

    def test_file_readback_checks_data_names_and_missing_files(self):
        pack = self.root / "converted"
        pack.mkdir()
        value = b"example"
        digest = hashlib.sha256(value).hexdigest()
        manifest = f"{digest}  menu.txt\n".encode()
        (pack / "PACK.txt").write_bytes(b"demo")
        (pack / "PACK-SHA256.txt").write_bytes(manifest)
        entries = [("PACK.txt", b"demo"), ("PACK-SHA256.txt", manifest), ("menu.txt", value)]
        body = self.make_pack(entries)
        self.path.write_bytes(body)
        image.validate(self.path)
        self.assertEqual(image.verify_pack(self.path, pack), 3)
        for altered in (entries[:-1], entries + [("extra", b"!")], entries + entries,
                        entries[:2] + [("menu.txt", b"corrupt")], entries[:2] + [("../bad", b"")]):
            self.path.write_bytes(self.make_pack(altered))
            with self.assertRaises(ValueError):
                image.verify_pack(self.path, pack)

    @staticmethod
    def make_pack(entries):
        data = card() + bytearray(8192)
        blocks = len(data) // 512 - 1
        struct.pack_into("<I", data, 0x124, blocks)
        struct.pack_into("<I", data, 0x304, blocks)
        struct.pack_into("<I", data, 0x3B4, blocks - 2)
        struct.pack_into("<QI", data, 1536 + 68, 4096, 12)
        start = 1536 + 4096
        names, payload = bytearray(), bytearray()
        for name, value in entries:
            label = name.encode("utf-16-le")
            names.extend(struct.pack("<IIQQII", 0, 0, len(payload), len(value), 0, len(label)))
            names.extend(label + b"\0" * (-len(label) % 4))
            payload.extend(value)
        struct.pack_into("<10I", data, start, 40, 40, 4, 44, 24, 68, 4, 72, len(names), 512)
        data[start + 72:start + 72 + len(names)] = names
        data[start + 512:start + 512 + len(payload)] = payload
        return data

    def test_platforms(self):
        cases = [("darwin", "arm64", "macos_arm64"), ("darwin", "x86_64", "macos_x86_64"),
                 ("linux", "x86_64", "ubuntu_x86_64"), ("win32", "AMD64", "win_x86_64"),
                 ("linux", "aarch64", None)]
        for system, cpu, target in cases:
            with self.subTest(cpu=cpu, system=system), patch.object(sys, "platform", system), \
                    patch.object(image.platform, "machine", return_value=cpu):
                self.assertEqual(image.target(), target)

    def test_host_release_selection(self):
        for version, release in (("11.0", image.COMPAT_TAG), ("14.7.2", image.COMPAT_TAG),
                                 ("15.0", image.TAG), ("26.0", image.TAG)):
            with self.subTest(mac=version), patch.object(image.platform, "mac_ver", return_value=(version, (), "")):
                for cpu in ("macos_arm64", "macos_x86_64"):
                    self.assertEqual(image.packager_tag(cpu), release)
                    self.assertEqual(image.cached_archive(cpu).name, f"{release}-{cpu}.zip")
        for version, release in (("2.17", image.COMPAT_TAG), ("2.37", image.COMPAT_TAG),
                                 ("2.38", image.TAG), ("2.41.1", image.TAG)):
            with self.subTest(glibc=version), patch.object(image.platform, "libc_ver", return_value=("glibc", version)):
                self.assertEqual(image.packager_tag("ubuntu_x86_64"), release)
        self.assertEqual(image.packager_tag("win_x86_64"), image.TAG)

    def test_compatibility_zip_is_pinned_to_the_selected_release(self):
        host = "ubuntu_x86_64"
        data = archive("makerom")
        with patch.dict(image.COMPAT_ARCHIVES, {host: hashlib.sha256(data).hexdigest()}):
            self.assertEqual(image.unpack(data, host, image.COMPAT_TAG), ("makerom", b"demo"))
            with self.assertRaisesRegex(ValueError, "integrity"):
                image.unpack(data, host, image.TAG)
            with self.assertRaisesRegex(ValueError, "integrity"):
                image.unpack(data, "macos_arm64", image.COMPAT_TAG)

    def test_unusable_program_is_caught_before_conversion(self):
        host = "ubuntu_x86_64"
        data = archive("makerom")
        path = self.root / "download.zip"
        path.write_bytes(data)
        with patch.object(image, "target", return_value=host), \
                patch.dict(image.ARCHIVES, {host: hashlib.sha256(data).hexdigest()}), \
                patch.object(image.subprocess, "run", side_effect=OSError("incompatible")) as program, \
                self.assertRaisesRegex(ValueError, "could not start"):
            image.tool(self.root, path, False, print)
        self.assertEqual(program.call_args.args[0][-1], "-help")

    def test_offline_and_bad_cached_tool(self):
        cached = self.root / "cache.zip"
        with patch.object(image, "cached_archive", return_value=cached), \
                patch.object(image, "target", return_value="win_x86_64"), \
                patch.object(image.urllib.request, "urlopen") as net:
            with self.assertRaisesRegex(ValueError, "fetch-makerom"):
                image.tool(self.root, None, False, print)
            cached.write_bytes(archive("makerom.exe"))
            with self.assertRaisesRegex(ValueError, "integrity"):
                image.tool(self.root, None, True, print)
            net.assert_not_called()
        self.assertEqual(list(self.root.iterdir()), [cached])

    def test_exact_archive_contents_and_digest(self):
        for host, exe in (("macos_arm64", "makerom"), ("win_x86_64", "makerom.exe")):
            data = archive(exe)
            with patch.dict(image.ARCHIVES, {host: hashlib.sha256(data).hexdigest()}):
                self.assertEqual(image.unpack(data, host), (exe, b"demo"))
                with self.assertRaisesRegex(ValueError, "integrity"):
                    image.unpack(data + b"extra", host)
            data = archive("../" + exe)
            with patch.dict(image.ARCHIVES, {host: hashlib.sha256(data).hexdigest()}), \
                    self.assertRaisesRegex(ValueError, "contents"):
                image.unpack(data, host)

    def test_prevent_embedding_user_files(self):
        pack = self.root / "pack"
        pack.mkdir()
        (pack / "save").mkdir()
        with self.assertRaisesRegex(ValueError, "newly converted"):
            image.create(pack, self.root, None, print)

    def test_program_is_required_for_image_only(self):
        engine = self.root / "bin"
        engine.mkdir()
        digest = hashlib.sha256(b"engine").hexdigest()
        for name in build.ENGINE:
            (engine / name).write_bytes(b"engine")
        (engine / "msr3ds.program").write_bytes(b"broken")
        names = build.ENGINE + ("msr3ds.program",)
        (engine / "SHA256SUMS").write_text("".join(f"{digest}  {name}\n" for name in names))
        with patch.object(build, "ROOT", self.root):
            build.verify_engine("3dsx")
            for kind in ("3ds", "both"):
                with self.assertRaisesRegex(ValueError, "msr3ds.program"):
                    build.verify_engine(kind)

    def test_install_formats(self):
        def write_image(pack, workspace, tool, report):
            self.assertFalse((pack / "msr3ds.3dsx").exists())
            path = workspace / image.NAME
            path.write_bytes(card())
            return path

        for kind in ("3ds", "3dsx", "both"):
            with self.subTest(kind=kind), patch.object(build.cartridge, "create", side_effect=write_image), \
                    patch.object(build, "say"):
                ready = self.root / kind / "output"
                dest = ready.parent / "complete"
                for name in build.REQUIRED:
                    file = ready / "3ds/msr3ds" / name
                    file.parent.mkdir(parents=True, exist_ok=True)
                    file.write_bytes(b"marker")
                build.install(ready, dest, kind, None, "starter")
                self.assertEqual((dest / image.NAME).exists(), kind != "3dsx")
                self.assertEqual((dest / "3ds").exists(), kind != "3ds")
                if kind != "3ds":
                    for name in build.ENGINE:
                        self.assertEqual((dest / "3ds/msr3ds" / name).read_bytes(),
                                         (build.ROOT / "bin" / name).read_bytes())

    def test_verify_converter_against_manifest(self):
        name = "converter"
        binary = self.root / name
        binary.write_bytes(b"local")
        digest = hashlib.sha256(binary.read_bytes()).hexdigest()
        (self.root / "SHA256SUMS").write_text(f"{digest}  {name}\n")
        with patch.object(build.msr_native, "BIN", self.root):
            self.assertEqual(build.msr_native.verify(name), binary)
            binary.write_bytes(b"changed")
            with self.assertRaisesRegex(ValueError, "Invalid engine"):
                build.msr_native.verify(name)


if __name__ == "__main__":
    unittest.main()
