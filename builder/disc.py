"""Read an MSR data track or ISO into a private workspace. Uses the standard library only."""
import argparse
import hashlib
import json
import os
import re
import stat
import tempfile
from pathlib import Path

USER_BYTES = 2048
SYNC = b"\x00" + b"\xff" * 10 + b"\x00"
TRACK_LBA = 45000
EDITION = "Metropolis Street Racer (USA, Rev A)"
# SHA-256 of sorted paths + file sizes, then the same with each file's SHA-256.
# This checks the game files independently of sector padding, timestamps and LBA layout.
INDEX_ID = "f9a99b46811f24280bb419064539218eceb6d2746c9d861809f42e3d8d34403e"
CONTENT_ID = "7fdb32a78db662701668490f85240467bc201631fad5587d1fee5785ff54c932"


class DiscError(ValueError):
    """An unsupported, incomplete or malformed disc image."""


def _regular(path):
    if not stat.S_ISREG(path.lstat().st_mode):
        raise DiscError("Choose a regular disc image file. Links and devices are unsupported.")
    return path


def _descriptor(path):
    """Select the high-density data track, requiring an unambiguous sibling file."""
    with path.open("rb") as source:
        listing = source.read(65537)
    if len(listing) > 65536:
        raise DiscError("This track listing is too large. Select the data track directly.")
    try:
        lines = listing.decode("utf-8-sig").splitlines()
    except UnicodeError as exc:
        raise DiscError("Cannot read this track listing. Select Track 3 directly.") from exc
    matches = []
    if path.suffix.lower() == ".gdi":
        for line in lines:
            fields = line.split(maxsplit=4)
            if (len(fields) == 5 and fields[0].lstrip("0") == "3"
                    and fields[1:3] == ["45000", "4"] and fields[3] in ("2048", "2352")):
                track = fields[4].rsplit(maxsplit=1)
                if len(track) == 2 and track[1] == "0":
                    matches.append((track[0], int(fields[3])))
    else:
        file_name = None
        track = None
        for line in lines:
            line = line.strip()
            if re.match(r"FILE\s+", line, re.I):
                entry = line.split(maxsplit=1)[1].rsplit(maxsplit=1)
                file_name = entry[0] if len(entry) == 2 and entry[1].upper() == "BINARY" else None
                track = None
            elif re.match(r"TRACK\s+", line, re.I):
                track = re.fullmatch(r"TRACK\s+0*3\s+MODE1/(2048|2352)", line, re.I)
            elif track and file_name and re.fullmatch(r"INDEX\s+0*1\s+00:00:00", line, re.I):
                matches.append((file_name, int(track[1])))
    if len(matches) != 1:
        raise DiscError("Expected a separate high-density Track 3. Select its .bin or .iso file directly.")
    name, size = matches[0]
    if name.startswith('"') and name.endswith('"'):
        name = name[1:-1]
    if (not name or name.startswith(".") or re.search(r'[\\/:*?"<>|\x00-\x1f]', name)
            or Path(name).suffix.lower() not in (".bin", ".iso")):
        raise DiscError("Track 3 must be a local .bin or .iso beside the track listing.")
    try:
        return _regular(path.with_name(name)), size
    except FileNotFoundError as exc:
        raise DiscError("Track 3 is missing. Keep the original track files next to the listing.") from exc


def _u32(record, offset):
    little = int.from_bytes(record[offset:offset + 4], "little")
    if little != int.from_bytes(record[offset + 4:offset + 8], "big"):
        raise DiscError("Invalid ISO directory extent or size.")
    return little


def _records(data):
    pos = 0
    while pos < len(data):
        length = data[pos]
        if not length:
            pos += USER_BYTES - pos % USER_BYTES
            continue
        record = data[pos:pos + length]
        if (length < 34 or len(record) != length or pos % USER_BYTES + length > USER_BYTES
                or not 1 <= record[32] <= length - 33 or record[1] or record[25] & 0x80
                or record[26] or record[27]):
            raise DiscError("Invalid or unsupported ISO directory record.")
        pos += length
        name = record[33:33 + record[32]]
        if name in (b"\x00", b"\x01"):
            continue
        if not re.fullmatch(rb"[A-Za-z0-9_]+(?:\.[A-Za-z0-9_]+)?(?:;1)?", name):
            raise DiscError("Invalid filename in the ISO directory.")
        name = name.split(b";")[0].decode("ascii").upper()
        if re.fullmatch(r"(?:CON|PRN|AUX|NUL|COM\d|LPT\d)", name.split(".")[0]):
            raise DiscError("Reserved filename in the ISO directory.")
        yield name, _u32(record, 2), _u32(record, 10), bool(record[25] & 2)


def _fingerprint(rows):
    digest = hashlib.sha256()
    for row in rows:
        digest.update(f"{row['name']}\0{row['length']}\0".encode("ascii"))
        if "sha256" in row:
            digest.update(bytes.fromhex(row["sha256"]))
    return digest.hexdigest()


class _Volume:
    def __init__(self, stream, sector_size, first, base):
        self.stream = stream
        self.size = sector_size
        self.first = first
        self.base = base
        self.sectors = os.fstat(stream.fileno()).st_size // self.size

    def _start(self, extent, length):
        start = self.first + extent - self.base
        if (start < self.first or length < 0 or
                start + (length + USER_BYTES - 1) // USER_BYTES > self.sectors):
            raise DiscError("A file extends beyond the data track. Check the dump for truncation.")
        return start

    def chunks(self, extent, length):
        self.stream.seek(self._start(extent, length) * self.size)
        while length:
            count = min(512, (length + USER_BYTES - 1) // USER_BYTES)
            chunk = self.stream.read(count * self.size)
            if len(chunk) != count * self.size:
                raise DiscError("Unexpected end of the data track.")
            if self.size == 2352:
                parts = []
                for pos in range(0, len(chunk), self.size):
                    if chunk[pos:pos + 12] != SYNC or chunk[pos + 15] != 1:
                        raise DiscError("A raw sector is damaged or is not MODE1/2352.")
                    parts.append(chunk[pos + 16:pos + 16 + USER_BYTES])
                chunk = b"".join(parts)
            yield chunk[:length]
            length -= min(len(chunk), length)

    def index(self, root):
        todo = [("", _u32(root, 2), _u32(root, 10))]
        directories, paths, rows = set(), set(), []
        while todo:
            prefix, extent, size = todo.pop()
            if (extent in directories or len(directories) >= 256 or prefix.count("/") > 8
                    or not 34 <= size <= 256 * 1024):
                raise DiscError("The ISO directory tree is invalid.")
            directories.add(extent)
            data = b"".join(self.chunks(extent, size))
            if data[32:34] != b"\x01\x00" or _u32(data, 2) != extent or _u32(data, 10) != size:
                raise DiscError("The ISO directory address does not match its contents.")
            for name, address, length, folder in _records(data):
                path = prefix + name
                if path in paths or len(paths) >= 2048:
                    raise DiscError("Duplicate or excessive entries in the ISO directory.")
                paths.add(path)
                self._start(address, length)
                if folder:
                    todo.append((path + "/", address, length))
                else:
                    rows.append(dict(name=path, extent=address, length=length))
        return sorted(rows, key=lambda row: row["name"])


def _locate(stream, sector_size):
    """Support extracted data tracks, rebased ISOs and ISOs with the 45,000-sector lead-in."""
    failures = []
    for size in (sector_size,) if sector_size else (USER_BYTES, 2352):
        for first in (0, TRACK_LBA):
            stream.seek((first + 16) * size + (16 if size == 2352 else 0))
            pvd = stream.read(USER_BYTES)
            if len(pvd) != USER_BYTES or pvd[:7] != b"\x01CD001\x01":
                continue
            if pvd[128:132] != b"\x00\x08\x08\x00":
                continue
            for base in (TRACK_LBA, 0):
                try:
                    volume = _Volume(stream, size, first, base)
                    rows = volume.index(pvd[156:190])
                except DiscError as error:
                    failures.append(str(error))
                    continue
                if _fingerprint(rows) == INDEX_ID:
                    return volume, rows
                failures.append(f"The files do not match {EDITION}. Select an unmodified data track.")
    raise DiscError(failures[0] if failures else
                    "No supported ISO 9660 game data found. Select an MSR USA Rev A ISO or Track 3.")


def _read(image, input_root=None, progress=None):
    image = _regular(Path(image).expanduser())
    path, size = _descriptor(image) if image.suffix.lower() in (".cue", ".gdi") else (image, None)
    with path.open("rb") as stream:
        volume, rows = _locate(stream, size)
        total = sum(r["length"] for r in rows)
        info = dict(edition=EDITION, sector_size=volume.size, lba_base=volume.base,
                    file_count=len(rows), total_bytes=total)
        if input_root is None:
            return info

        root = Path(input_root).expanduser()
        if root.is_symlink():
            raise DiscError("Choose a fresh workspace outside linked folders.")
        work = root.resolve() / "work"
        files = work / "files"
        manifest = work / "manifest.json"
        if work.is_symlink() or os.path.lexists(files) or os.path.lexists(manifest):
            raise DiscError("Choose a fresh workspace. An existing extraction cannot be overwritten.")
        work.mkdir(mode=0o700, parents=True, exist_ok=True)
        # Publish work/files only after every payload passes the combined checksum.
        stage = Path(tempfile.mkdtemp(prefix=".extract-", dir=work))
        for i, row in enumerate(rows, 1):
            target = stage / row["name"]
            target.parent.mkdir(parents=True, exist_ok=True)
            digest = hashlib.sha256()
            with target.open("xb") as output:
                for chunk in volume.chunks(row["extent"], row["length"]):
                    digest.update(chunk)
                    output.write(chunk)
            row["sha256"] = digest.hexdigest()
            if progress and (i % 50 == 0 or i == len(rows)):
                progress(f"Extracting disc files ({i}/{len(rows)})")
        if _fingerprint(rows) != CONTENT_ID:
            raise DiscError("Game files failed verification. Use a clean USA Rev A dump and a new workspace.")
        stage.rename(files)
        with manifest.open("x", encoding="utf-8") as output:
            json.dump(dict(info, disc=path.name, files=rows), output, indent=1)
            output.write("\n")
        return files


def inspect(image):
    """Check the file catalogue and report edition, sector size, file count and extracted size."""
    return _read(image)


def extract(image, input_root, progress=None):
    """Verify the extracted contents before returning the path to INPUT_ROOT/work/files."""
    return _read(image, input_root, progress)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image", type=Path, help="USA Rev A .iso, Track 3 .bin, .cue or .gdi")
    parser.add_argument("input_root", nargs="?", type=Path, help="fresh workspace (omit to inspect)")
    args = parser.parse_args()
    try:
        if args.input_root:
            print("Verified", extract(args.image, args.input_root, print))
        else:
            print(json.dumps(inspect(args.image), indent=2))
    except (DiscError, OSError) as error:
        parser.exit(1, f"Cannot read disc image. {error}\n")


if __name__ == "__main__":
    main()
