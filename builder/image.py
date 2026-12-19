"""Package a homebrew, unencrypted CCI. Only the packaging tool may use the network."""
import hashlib
import io
import os
from pathlib import Path
import platform
import shutil
import struct
import subprocess
import sys
import tempfile
import urllib.error
import urllib.request
import zipfile

ROOT = Path(__file__).resolve().parents[1]
NAME = "MSR-3DS.3ds"
TAG = "makerom-v0.19.0"
COMPAT_TAG = "makerom-v0.18.3"
UPSTREAM = "https://github.com/3DSGuy/Project_CTR/releases/download/"
# SHA-256 digests published with the four upstream release assets.
ARCHIVES = {
    "macos_arm64": "ea222647bf362d1aa0d8b7570dc65e7968ce6b3d7b103e9cc815a99698d930e0",
    "macos_x86_64": "a52563e5549cd2dd84e9b8d1cb0d1fdf15ea9bd0f6241e2e178fe4e4bf3a9277",
    "ubuntu_x86_64": "287b809dec064e0ad597e3d272c49ecb7eed41693d5ee6fef9d8a8aa24c2497e",
    "win_x86_64": "88df4455e60556374e202d507f54ee03fac7493ec9554ab853157524b6d69db0",
}
# The current macOS builds require macOS 15 and the Linux one needs glibc 2.38.
# Pin the earlier official binaries separately for older hosts.
COMPAT_ARCHIVES = {
    "macos_arm64": "45e9f43165d741137de80d423b2a25d7f9517780b647632202ec328db22b1855",
    "macos_x86_64": "60a8204b5873bd23822bfce35d87be453eefc252d38d969bb7d62863ddb44676",
    "ubuntu_x86_64": "6f36f77946742d2b8286a92d887e845e06d430998ed4a9c4856d8ea2d4eebd6f",
}
MAX_ZIP = 1024 * 1024


def target():
    arch = platform.machine().lower()
    x64 = arch in ("amd64", "x86_64")
    if sys.platform == "darwin":
        if arch in ("arm64", "aarch64"):
            return "macos_arm64"
        if x64:
            return "macos_x86_64"
    if sys.platform == "win32" and x64:
        return "win_x86_64"
    if sys.platform == "linux" and x64:
        return "ubuntu_x86_64"
    return None


def packager_tag(host):
    if host in ("macos_arm64", "macos_x86_64"):
        major = platform.mac_ver()[0].partition(".")[0]
        if not major.isdecimal() or int(major) < 15:
            return COMPAT_TAG
    if host == "ubuntu_x86_64":
        libc, version = platform.libc_ver()
        parts = version.split(".")[:2]
        if (libc != "glibc" or len(parts) != 2 or not all(x.isdecimal() for x in parts)
                or tuple(map(int, parts)) < (2, 38)):
            return COMPAT_TAG
    return TAG


def cached_archive(host):
    if sys.platform == "win32":
        base = Path(os.environ.get("LOCALAPPDATA", Path.home() / "AppData/Local"))
    elif sys.platform == "darwin":
        base = Path.home() / "Library/Caches"
    else:
        base = Path(os.environ.get("XDG_CACHE_HOME", Path.home() / ".cache"))
    return base / "MSR-3DS" / f"{packager_tag(host)}-{host}.zip"


def unpack(data, host, tag=None):
    # A manually supplied official ZIP may use either version. Automatic
    # downloads and cache hits must match the exact selected release.
    versions = {TAG: ARCHIVES, COMPAT_TAG: COMPAT_ARCHIVES}
    allowed = versions.values() if tag is None else (versions[tag],)
    digest = hashlib.sha256(data).hexdigest()
    if not any(digest == hashes.get(host) for hashes in allowed):
        raise ValueError("The makerom download failed its integrity check. Get a fresh copy from Project_CTR.")
    executable = "makerom.exe" if host == "win_x86_64" else "makerom"
    with zipfile.ZipFile(io.BytesIO(data)) as archive:
        if archive.namelist() != [executable] or not 0 < archive.getinfo(executable).file_size <= 4 * MAX_ZIP:
            raise ValueError("Unexpected makerom package contents.")
        return executable, archive.read(executable)


def tool(workspace, local, download, report):
    """Resolve an explicit tool, or verify a pinned ZIP on every use before running it."""
    host = target()
    if local:
        path = Path(local).expanduser().resolve(strict=True)
        if path.suffix.lower() != ".zip":
            if not path.is_file() or not os.access(path, os.X_OK):
                raise ValueError("Select an executable makerom file or the official ZIP for this system.")
            return path
    else:
        path = cached_archive(host)
    if not host:
        raise ValueError("This platform needs a local makerom executable. Use --makerom or choose .3dsx.")
    tag = packager_tag(host)
    if path.is_file():
        with path.open("rb") as stream:
            data = stream.read(MAX_ZIP + 1)
        executable, payload = unpack(data, host, None if local else tag)
    elif download:
        report(f"Downloading makerom {tag.split('-v')[1]} from Project_CTR on GitHub (under 250 KiB)")
        try:
            with urllib.request.urlopen(f"{UPSTREAM}{tag}/{path.name}", timeout=45) as response:
                if not response.geturl().startswith("https://"):
                    raise ValueError("The packaging tool must be downloaded over HTTPS.")
                data = response.read(MAX_ZIP + 1)
        except (OSError, urllib.error.URLError) as exc:
            raise ValueError("Could not download makerom. Check your connection or supply its official ZIP. "
                             "The .3dsx option works offline.") from exc
        executable, payload = unpack(data, host, tag)
        path.parent.mkdir(mode=0o700, parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=path.parent) as cache:
            tmp = Path(cache) / path.name
            tmp.write_bytes(data)
            if not path.exists():
                tmp.replace(path)
    else:
        raise ValueError("To create a .3ds, use --fetch-makerom once or supply --makerom PATH.")
    result = workspace / executable
    with result.open("xb") as f:
        f.write(payload)
    result.chmod(0o700)
    # Catch incompatible systems and noexec destinations before processing a disc.
    try:
        probe = subprocess.run([str(result), "-help"], cwd=workspace, stdin=subprocess.DEVNULL,
                               stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=25)
        if b"MAKEROM" not in probe.stdout.upper() or b"Usage:" not in probe.stdout:
            raise OSError("The image tool did not print its usage information.")
    except (OSError, subprocess.SubprocessError) as exc:
        raise ValueError("The verified makerom program could not start. Try an internal drive that allows "
                         "programs, use a compatible local --makerom executable or choose SD output.") from exc
    return result


def validate(path, minimum=1):
    """Read back the NCSD partition, NCCH title, plaintext flag and RomFS extent."""
    size = path.stat().st_size
    with path.open("rb") as stream:
        card = stream.read(512)
        if len(card) != 512 or card[0x100:0x104] != b"NCSD":
            raise ValueError("makerom did not produce a cartridge image.")
        start, blocks = struct.unpack_from("<II", card, 0x120)
        if start < 1 or blocks < 2 or size != (start + blocks) * 512 or size > 4 * (1 << 30):
            raise ValueError("The cartridge image is truncated or has an unexpected length.")
        stream.seek(start * 512)
        title = stream.read(512)
        if (title[0x100:0x104] != b"NCCH" or struct.unpack_from("<I", title, 0x104)[0] != blocks
                or struct.unpack_from("<Q", title, 0x118)[0] != 0x000400000F4D5300
                or title[0x150:0x15A] != b"CTR-P-MSR3" or not title[0x18F] & 4):
            raise ValueError("The expected unencrypted MSR-3DS program is missing.")
        code, code_size = struct.unpack_from("<II", title, 0x1A0)
        rom, length = struct.unpack_from("<II", title, 0x1B0)
        if not (code and code_size and code + code_size <= rom and length * 512 >= minimum
                and rom + length <= blocks):
            raise ValueError("The program or game data does not fit inside the image.")
        stream.seek((start + rom) * 512)
        if stream.read(4) != b"IVFC":
            raise ValueError("Could not verify the embedded game filesystem.")
    return size


def _files_in_romfs(stream, start, length):
    """Enumerate the RomFS produced by makerom, accepting only regular relative names."""
    def read(at, amount):
        if at < 0 or amount < 0 or at + amount > length:
            raise ValueError("Invalid embedded filesystem bounds.")
        stream.seek(start + at)
        data = stream.read(amount)
        if len(data) != amount:
            raise ValueError("Incomplete embedded filesystem.")
        return data

    ivfc = read(0, 96)
    master, = struct.unpack_from("<I", ivfc, 8)
    size, shift = struct.unpack_from("<QI", ivfc, 68)
    if ivfc[:4] != b"IVFC" or shift != 12:
        raise ValueError("Unsupported embedded filesystem layout.")
    base = (0x60 + master + 4095) & ~4095
    fields = struct.unpack("<10I", read(base, 40))
    dirs, dlen, files, flen, data = fields[3], fields[4], fields[7], fields[8], fields[9]
    if not (fields[0] == 40 and 40 <= dirs < dirs + dlen <= files < files + flen <= data <= size <= length - base
            and data <= 8 * (1 << 20)):
        raise ValueError("Invalid embedded directory layout.")
    table = read(base, data)

    def entries(at, limit, fmt):
        head = struct.calcsize(fmt)
        end = at + limit
        pos = at
        while pos < end:
            if head > end - pos:
                raise ValueError("Incomplete embedded directory entry.")
            info = struct.unpack_from(fmt, table, pos)
            width = info[-1]
            if width > min(512, end - pos - head):
                raise ValueError("Invalid embedded file name.")
            name = table[pos + head:pos + head + width].decode("utf-16-le")
            if name in (".", "..") or any(ch in name for ch in "\\/\0"):
                raise ValueError("Invalid embedded path.")
            yield pos - at, info, name
            pos += head + ((width + 3) & ~3)

    paths = {}
    for index, info, name in entries(dirs, dlen, "<6I"):
        if index == 0 and info[0] == 0 and not name:
            paths[index] = ""
        elif name and info[0] in paths:
            paths[index] = paths[info[0]] + name + "/"
        else:
            raise ValueError("Invalid embedded folder.")
    for _, info, name in entries(files, flen, "<IIQQII"):
        parent, _, offset, count, _, _ = info
        if parent not in paths or not name or offset + count > size - data:
            raise ValueError("Invalid embedded file extent.")
        yield paths[parent] + name, start + base + data + offset, count


def verify_pack(path, pack):
    """Read back each packaged file against the converter's local manifest."""
    manifest = pack / "PACK-SHA256.txt"
    expected = {name: digest for digest, name in
                (row.split("  ", 1) for row in manifest.read_text(encoding="utf-8").splitlines())}
    for name in ("PACK.txt", "PACK-SHA256.txt"):
        expected[name] = hashlib.sha256((pack / name).read_bytes()).hexdigest()
    file_count = len(expected)
    with path.open("rb") as stream:
        stream.seek(0x120)
        offset = struct.unpack("<I", stream.read(4))[0] * 512
        stream.seek(offset + 0x1B0)
        rom, length = struct.unpack("<II", stream.read(8))
        for name, position, remaining in _files_in_romfs(stream, offset + rom * 512, length * 512):
            stream.seek(position)
            digest = hashlib.sha256()
            while remaining:
                chunk = stream.read(min(remaining, 2 * (1 << 20)))
                if not chunk:
                    raise ValueError("The cartridge image ended unexpectedly.")
                digest.update(chunk)
                remaining -= len(chunk)
            if expected.pop(name, None) != digest.hexdigest():
                raise ValueError(f"Could not verify the packaged copy of {name}.")
    if expected:
        raise ValueError(f"Missing embedded file {next(iter(expected))}.")
    return file_count


def create(pack, workspace, makerom, report):
    """Work with short relative paths, including on Windows with a Unicode home directory."""
    total = 0
    for file in pack.rglob("*"):
        if file.is_symlink() or file.name.lower() in ("save", "msr.log", "msr.running", "msr3ds.3dsx", "msr3ds.smdh"):
            raise ValueError("Use a newly converted pack with no saves, links or diagnostics.")
        if file.is_file():
            total += file.stat().st_size
    if shutil.disk_usage(workspace).free < total + 128 * (1 << 20):
        raise ValueError("Free more space for the game image and try again.")
    for source in ("bin/msr3ds.program", "bin/msr3ds.smdh", "builder/image.rsf"):
        shutil.copyfile(ROOT / source, workspace / Path(source).name)
    report("Writing the standalone .3ds with the game data inside")
    args = [str(makerom), "-f", "cci", "-o", NAME, "-rsf", "image.rsf",
            "-DASSETS=" + pack.relative_to(workspace).as_posix(), "-elf", "msr3ds.program",
            "-icon", "msr3ds.smdh", "-desc", "app:4", "-target", "t"]
    result = subprocess.run(args, cwd=workspace, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                            stderr=subprocess.STDOUT, timeout=1800)
    if result.returncode:
        reason = result.stdout.decode("utf-8", "replace").strip()[-500:]
        raise ValueError(f"makerom stopped ({result.returncode}). {reason or 'Check free memory and disk space.'}")
    image = workspace / NAME
    size = validate(image, total)
    report("Checking every file inside the cartridge image")
    file_count = verify_pack(image, pack)
    report(f"Verified the .3ds program and {file_count} embedded files ({size / (1 << 20):,.0f} MiB)")
    return image
