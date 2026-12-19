"""Write and verify the chunked VPAK2 archive used by the 3DS filesystem."""
import concurrent.futures
import hashlib
import mmap
import os
import struct
import tempfile
import zlib
from pathlib import Path

MAGIC = b"MSRVPAK2"
VERSION = 2
GROUPED_MAGIC = b"MSRVPAK3"
GROUPED_VERSION = 3
HEADER = struct.Struct("<8s6IQQ4I")        # 64 bytes; the last field is the crc32 of the first 60 bytes
RECORD = struct.Struct("<QIIII")
RUN = struct.Struct("<II")
FANOUT_BITS = 12
FANOUT_SLOTS = 1 << FANOUT_BITS
FANOUT_BYTES = 4 * (FANOUT_SLOTS + 1)
DIR_SIZE = 0xFFFFFFFF
ALIGN = 16
ARCHIVE_NAME = "msr.vpak"
TREES = ("circuits", "vehicles")           # the loader (vfs.c) mounts exactly these top-level directories
MAX_ENTRIES = 1 << 22
MAX_KEY = 255
MAX_RUNS_PER_FILE = 1 << 16                # the loader caches a file's run table in RAM while it is open
MAX_ARCHIVE = 1 << 31                      # 2 GiB: sizes and offsets stay inside signed 32-bit on the console
DEFAULT_CHUNK = 8192
DEFAULT_MIN_RUN = 1
SLAB = 16 << 20


class VpakError(Exception):
    pass


class ArchiveTooLarge(VpakError):
    """The 3DS filesystem cannot address this archive with a signed offset."""


def path_hash(name):
    """64-bit FNV-1a of the UTF-8 path. Tests replace this to force collisions."""
    h = 0xCBF29CE484222325
    for byte in name.encode("utf-8"):
        h = ((h ^ byte) * 0x100000001B3) & 0xFFFFFFFFFFFFFFFF
    return h


def align(n):
    return (n + ALIGN - 1) // ALIGN * ALIGN


def bucket_of(h):
    return h >> (64 - FANOUT_BITS)


def has_grouped_reader(executable):
    """Local preflight only. The reader includes the VPAK3 magic in its header error."""
    return GROUPED_MAGIC in Path(executable).read_bytes()


def index_bucket(name, h, grouped):
    if not grouped:
        return bucket_of(h)
    depth = 3 if name.startswith("vehicles/") else 2
    prefix = "/".join(name.split("/", depth)[:depth])
    return path_hash(prefix) & (FANOUT_SLOTS - 1)


def crc32(data, value=0):
    return zlib.crc32(data, value) & 0xFFFFFFFF


def check_key(key):
    if (not key or key.startswith("/") or "\\" in key or ":" in key or "//" in key or
            any(part in ("", ".", "..") for part in key.split("/")) or len(key.encode("utf-8")) > MAX_KEY):
        raise VpakError("unsafe archive path: %r" % key)
    try:
        key.encode("ascii")
    except UnicodeEncodeError:
        raise VpakError("non-ASCII archive path: %r" % key) from None
    if any(ord(c) < 0x20 or ord(c) == 0x7F for c in key):
        # the names section is newline separated, and the console's FAT driver has no use for control characters
        raise VpakError("control character in archive path: %r" % key)
    if key.split("/")[0] not in TREES:
        raise VpakError("path outside the archived trees %s: %r" % ("/".join(TREES), key))


def tree_of(key):
    return key.split("/", 1)[0]


# ---------------------------------------------------------------------------------------------------------- reading

class Vpak:
    """A parsed archive. Parsing validates the framing; verify() re-reads everything."""

    def __init__(self, path):
        self.path = Path(path)
        self._stream = self.path.open("rb")
        try:
            data = mmap.mmap(self._stream.fileno(), 0, access=mmap.ACCESS_READ) if self.path.stat().st_size else b""
        except (OSError, ValueError):
            data = b""
        self._data = data
        try:
            self._parse(data)
        except BaseException:
            self.close()
            raise

    def _parse(self, data):
        if len(data) < HEADER.size:
            raise VpakError("truncated archive (no header)")
        (magic, version, chunk, count, run_count, chunk_count, data_end, index_offset, total,
         _r0, _r1, _r2, header_crc) = HEADER.unpack_from(data)
        if magic not in (MAGIC, GROUPED_MAGIC):
            raise VpakError("bad magic (expected VPAK2 or VPAK3)")
        self.grouped = magic == GROUPED_MAGIC
        if version != (GROUPED_VERSION if self.grouped else VERSION):
            raise VpakError("unsupported version %d for %r" % (version, magic))
        self.version = version
        if header_crc != crc32(data[:HEADER.size - 4]):
            raise VpakError("header crc mismatch")
        if total != len(data):
            raise VpakError("size %d differs from the header total %d (truncated or padded)" % (len(data), total))
        if (count > MAX_ENTRIES or index_offset < data_end or index_offset % ALIGN or data_end < HEADER.size
                or chunk == 0 or chunk & (chunk - 1)):
            raise VpakError("bad header fields")
        records_at = index_offset + FANOUT_BYTES
        runs_at = records_at + RECORD.size * count
        crc_at = runs_at + RUN.size * run_count
        names_at = crc_at + 4
        if names_at + 4 > len(data):
            raise VpakError("truncated index")
        self.chunk_size, self.entry_count, self.run_count, self.chunk_count = chunk, count, run_count, chunk_count
        self.data_end, self.index_offset = data_end, index_offset
        fanout = struct.unpack_from("<%dI" % (FANOUT_SLOTS + 1), data, index_offset)
        if fanout[0] != 0 or fanout[-1] != count or any(b < a for a, b in zip(fanout, fanout[1:])):
            raise VpakError("bad fan-out table")
        (index_crc,) = struct.unpack_from("<I", data, crc_at)
        if index_crc != crc32(data[index_offset:crc_at]):
            raise VpakError("index crc mismatch")
        self.fanout = fanout
        self.records = [RECORD.unpack_from(data, records_at + RECORD.size * i) for i in range(count)]
        self.run_table = list(RUN.iter_unpack(data[runs_at:crc_at]))
        (names_len,) = struct.unpack_from("<I", data, names_at)
        names_end = names_at + 4 + names_len
        if names_end + 4 != len(data):
            raise VpakError("names section does not end the file")
        seed = index_crc if self.grouped else 0
        if struct.unpack_from("<I", data, names_end)[0] != crc32(data[names_at + 4:names_end], seed):
            raise VpakError("names crc mismatch")
        text = data[names_at + 4:names_end].decode("utf-8")
        if text and not text.endswith("\n"):
            raise VpakError("names section is not newline terminated")
        self.names = text.split("\n")[:-1] if text else []
        if len(self.names) != count:
            raise VpakError("name count differs from entry count")
        self.by_name = dict(zip(self.names, self.records))

    def close(self):
        if hasattr(self._data, "close"):
            self._data.close()
        self._stream.close()

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        self.close()

    # lookups ------------------------------------------------------------------------------------------------
    def find(self, name):
        """The record (hash, size, crc, a, b) or None."""
        return self.by_name.get(name)

    def is_dir(self, name):
        record = self.by_name.get(name)
        return record is not None and record[1] == DIR_SIZE

    def size_of(self, name):
        record = self.by_name.get(name)
        return None if record is None or record[1] == DIR_SIZE else record[1]

    def files(self):
        return [n for n in self.names if self.by_name[n][1] != DIR_SIZE]

    def dirs(self):
        return [n for n in self.names if self.by_name[n][1] == DIR_SIZE]

    def runs_of(self, name):
        """[(fileOffset, dataOffset, length)] for a file, in file order."""
        _, size, _, a, b = self.by_name[name]
        if size in (0, DIR_SIZE):
            return []
        raw = [(0, a)] if b == 1 else self.run_table[a:a + b]
        return [(f, d, (raw[i + 1][0] if i + 1 < len(raw) else size) - f) for i, (f, d) in enumerate(raw)]

    def read(self, name, offset=0, length=None):
        """The bytes of a file (or a slice of it), assembled from its runs."""
        record = self.by_name.get(name)
        if record is None or record[1] == DIR_SIZE:
            raise KeyError(name)
        size = record[1]
        end = size if length is None else min(size, offset + length)
        parts = []
        for file_offset, data_offset, run_length in self.runs_of(name):
            lo, hi = max(offset, file_offset), min(end, file_offset + run_length)
            if lo < hi:
                parts.append(self._data[data_offset + lo - file_offset:data_offset + hi - file_offset])
        return b"".join(parts)

    def extract(self, prefix, out_dir):
        """Write every file whose name starts with prefix (a directory path ending in '/') below out_dir."""
        out_dir = Path(out_dir)
        written = 0
        for name in self.files():
            if name.startswith(prefix):
                target = out_dir / name[len(prefix):]
                target.parent.mkdir(parents=True, exist_ok=True)
                target.write_bytes(self.read(name))
                written += 1
        return written

    # verification -------------------------------------------------------------------------------------------
    def verify(self):
        """Return a list of problems (empty when the archive is sound)."""
        problems = []
        last = (-1, -1)
        counts = [0] * (FANOUT_SLOTS + 1)
        for name, (h, size, crc, a, b) in zip(self.names, self.records):
            if path_hash(name) != h:
                problems.append("hash does not match name %r" % name)
            bucket = index_bucket(name, h, self.grouped)
            counts[bucket + 1] += 1
            if (bucket, h) <= last:
                problems.append("index not strictly sorted at %r" % name)
            last = bucket, h
            if size == DIR_SIZE and (crc or a or b):
                problems.append("directory record with data: %r" % name)
            elif size == 0 and (crc or a or b):
                problems.append("empty file with data: %r" % name)
        running = 0
        for i in range(FANOUT_SLOTS + 1):
            running += counts[i]
            if running != self.fanout[i]:
                problems.append("fan-out table wrong at bucket %d" % i)
                break
        # Run tables: ranges, canonical form, and the first-seen layout (no gaps, nothing unreferenced).
        cursor = 0                                     # next free index in the run table
        high = HEADER.size                             # end of the data referenced so far
        chunks = self.chunk_size
        for name in sorted(self.files(), key=lambda n: n.encode("utf-8")):
            _, size, crc, a, b = self.by_name[name]
            if size == 0:
                continue
            if b == 0 or (b > 1 and a != cursor):
                problems.append("run table of %r is not where the canonical layout puts it" % name)
                continue
            if b > 1:
                cursor += b
                if a + b > len(self.run_table):
                    problems.append("run table of %r runs past the table" % name)
                    continue
            runs = self.runs_of(name)
            if len(runs) > MAX_RUNS_PER_FILE:
                problems.append("%r has %d runs (limit %d)" % (name, len(runs), MAX_RUNS_PER_FILE))
            previous_end = None
            for index, (file_offset, data_offset, length) in enumerate(runs):
                if (index == 0) != (file_offset == 0) or file_offset % chunks or length <= 0:
                    problems.append("bad run %d in %r" % (index, name))
                    break
                if data_offset < HEADER.size or data_offset + length > self.data_end:
                    problems.append("run %d of %r lies outside the data area" % (index, name))
                    break
                if previous_end == data_offset:
                    problems.append("runs %d and %d of %r are contiguous but not merged" % (index - 1, index, name))
                previous_end = data_offset + length
                if data_offset > high:
                    problems.append("gap in the data area before run %d of %r" % (index, name))
                    break
                high = max(high, data_offset + length)
            if crc32(self.read(name)) != crc:
                problems.append("content of %r fails its crc" % name)
        if cursor != len(self.run_table):
            problems.append("run table has %d unreferenced runs" % (len(self.run_table) - cursor))
        if high != self.data_end:
            problems.append("data area ends at %d but files reference up to %d" % (self.data_end, high))
        if align(self.data_end) != self.index_offset:
            problems.append("index does not directly follow the data")
        return problems

    def verify_against(self, pack_dir, subset=False):
        """Compare with the loose trees under pack_dir. With subset, extra archive entries are fine."""
        loose_files, loose_dirs = collect_loose(Path(pack_dir))
        problems = []
        for key, path in loose_files.items():
            record = self.by_name.get(key)
            if record is None or record[1] == DIR_SIZE:
                problems.append("missing from archive: %s" % key)
            elif self.read(key) != path.read_bytes():
                problems.append("content differs: %s" % key)
        for key in loose_dirs:
            if not self.is_dir(key):
                problems.append("directory missing from archive: %s" % key)
        if not subset:
            for key in self.files():
                if key not in loose_files:
                    problems.append("not in the loose tree: %s" % key)
            for key in self.dirs():
                if key not in loose_dirs:
                    problems.append("directory not in the loose tree: %s" % key)
        return problems

    def stats(self):
        """Totals overall and per tree. A distinct byte is charged to the first tree (in path order) that uses it."""
        per_tree = {t: {"files": 0, "dirs": 0, "logical_bytes": 0, "stored_bytes": 0, "runs": 0, "split_files": 0}
                    for t in TREES}
        high = HEADER.size
        for name in sorted(self.names, key=lambda n: n.encode("utf-8")):
            _, size, _, a, b = self.by_name[name]
            t = per_tree.setdefault(tree_of(name), dict.fromkeys(("files", "dirs", "logical_bytes", "stored_bytes",
                                                                  "runs", "split_files"), 0))
            if size == DIR_SIZE:
                t["dirs"] += 1
                continue
            t["files"] += 1
            t["logical_bytes"] += size
            if size:
                t["runs"] += b
                t["split_files"] += b > 1
                for _, data_offset, length in self.runs_of(name):
                    end = data_offset + length
                    if end > high:
                        t["stored_bytes"] += end - max(high, data_offset)
                        high = end
        total = {k: sum(t[k] for t in per_tree.values()) for k in next(iter(per_tree.values()))}
        index_bytes = len(self._data) - self.data_end
        return {"trees": per_tree, "total": total, "chunk_size": self.chunk_size, "chunks": self.chunk_count,
                "data_bytes": self.data_end - HEADER.size, "index_bytes": index_bytes,
                "archive_bytes": len(self._data), "entries": self.entry_count}


# ---------------------------------------------------------------------------------------------------------- planning

class Source:
    """Where a file's bytes come from while an archive is built: a loose file or an entry of an old archive."""

    def __init__(self, key, path=None, archive=None):
        self.key, self.path, self.archive = key, path, archive

    def blocks(self, chunk):
        """Yield the content in pieces of exactly `chunk` bytes (the last may be shorter)."""
        if self.archive is not None:
            data = memoryview(self.archive.read(self.key))
            for i in range(0, len(data), chunk):
                yield data[i:i + chunk]
            return
        with self.path.open("rb") as stream:
            while True:
                slab = stream.read(max(chunk, SLAB // chunk * chunk))
                if not slab:
                    return
                view = memoryview(slab)
                for i in range(0, len(view), chunk):
                    yield view[i:i + chunk]

    def read_at(self, offset, length):
        if self.archive is not None:
            return self.archive.read(self.key, offset, length)
        with self.path.open("rb") as stream:
            stream.seek(offset)
            return stream.read(length)


def describe(source, chunk):
    """(size, crc32 of the file, [sha256 digest of every chunk])."""
    digests, crc, size = [], 0, 0
    for block in source.blocks(chunk):
        digests.append(hashlib.sha256(block).digest())
        crc = zlib.crc32(block, crc)
        size += len(block)
    return size, crc & 0xFFFFFFFF, digests


def describe_all(sources, chunk, jobs):
    with concurrent.futures.ThreadPoolExecutor(jobs) as pool:
        return list(pool.map(lambda s: describe(s, chunk), sources))


class Plan:
    def __init__(self):
        self.runs = []             # per file (in input order): [(fileOffset, dataOffset)]
        self.new_chunks = []       # (file index, chunk index, dataOffset, length) in storage order
        self.data_end = HEADER.size
        self.unique_chunks = 0
        self.copied_chunks = 0     # chunks stored again (the min-run rule) although their bytes were already stored


def plan_layout(described, chunk, min_run):
    """Decide where every chunk lives. `described` is [(size, crc, digests)] in the order files are stored.

    A chunk whose bytes are already stored is referenced, not stored again, unless that would split the file into
    more runs than it saves: when the file is being written at the tail of the data and fewer than `min_run`
    consecutive chunks of it could be shared from one earlier place, the chunks are stored again so the file's data
    stays one contiguous run (a few KiB of duplicate bytes instead of an extra SD read request)."""
    plan = Plan()
    seen = {}                                      # chunk digest -> data offset of its first copy
    end = HEADER.size
    for index, (size, _, digests) in enumerate(described):
        count = len(digests)
        last_length = size - (count - 1) * chunk if count else 0
        runs = []
        current_end = None                          # data offset just after the previous chunk of this file
        for i, digest in enumerate(digests):
            length = chunk if i < count - 1 else last_length
            where = seen.get(digest)
            if where is not None and where != current_end:
                # would start a new run; keep it only when the shared stretch is long enough or storing a copy
                # could not have continued the file's current run anyway
                if current_end == end and min_run > 1:
                    reach, position = 0, where
                    while reach < min_run and i + reach < count:
                        if seen.get(digests[i + reach]) != position:
                            break
                        position += chunk
                        reach += 1
                    if reach < min_run:
                        where = None
                        plan.copied_chunks += 1
            if where is None:
                where = end
                if digest not in seen:
                    seen[digest] = where
                    plan.unique_chunks += 1
                plan.new_chunks.append((index, i, where, length))
                end += length
            if where != current_end:
                runs.append((i * chunk, where))
            current_end = where + length
        plan.runs.append(runs)
    plan.data_end = end
    return plan


def index_size(entry_count, run_count, name_bytes):
    return FANOUT_BYTES + RECORD.size * entry_count + RUN.size * run_count + 4 + 4 + name_bytes + 4


# ---------------------------------------------------------------------------------------------------------- writing

def collect_loose(pack_dir):
    """Return ({key: Path} files, set of directory keys) for the archived trees under pack_dir. Dotfiles are ignored."""
    files, dirs = {}, set()
    for tree in TREES:
        top = pack_dir / tree
        if not top.is_dir():
            continue
        if top.is_symlink():
            raise VpakError("%s is a symlink" % top)
        dirs.add(tree)
        for current, subdirs, names in os.walk(top):
            subdirs[:] = sorted(d for d in subdirs if not d.startswith("."))
            base = Path(current).relative_to(pack_dir).as_posix()
            for d in subdirs:
                if (Path(current) / d).is_symlink():
                    raise VpakError("symlink in the pack tree: %s/%s" % (base, d))
                key = "%s/%s" % (base, d)
                check_key(key)
                dirs.add(key)
            for name in sorted(names):
                if name.startswith("."):
                    continue
                path = Path(current) / name
                if path.is_symlink() or not path.is_file():
                    raise VpakError("not a regular file: %s" % path)
                key = "%s/%s" % (base, name)
                check_key(key)
                if path.stat().st_size >= DIR_SIZE:
                    raise VpakError("file too large for VPAK: %s" % key)
                files[key] = path
    return files, dirs


def _sorted_keys(keys):
    return sorted(keys, key=lambda k: k.encode("utf-8"))


def gather_sources(pack_dir, merge):
    """(sources by key, directory keys, old archive or None) for a build."""
    loose_files, dirs = collect_loose(pack_dir)
    old = None
    sources = {key: Source(key, path=path) for key, path in loose_files.items()}
    existing = pack_dir / ARCHIVE_NAME
    if merge and existing.is_file():
        old = Vpak(existing)
        problems = old.verify()
        if problems:
            old.close()
            raise VpakError("existing archive is damaged, refusing to merge: %s" % problems[0])
        dirs |= set(old.dirs())
        for key in old.files():
            sources.setdefault(key, Source(key, archive=old))
    return sources, dirs, old


def layout_tables(keys, dirs, described, plan, grouped=False):
    """Records, run table and names for the sorted file keys: returns (ordered [(name, record)], runs, names bytes)."""
    records = {}
    run_table = []
    for key, (size, crc, _), runs in zip(keys, described, plan.runs):
        if size == 0:
            records[key] = (path_hash(key), 0, 0, 0, 0)
        elif len(runs) == 1:
            records[key] = (path_hash(key), size, crc, runs[0][1], 1)
        else:
            if len(runs) > MAX_RUNS_PER_FILE:
                raise VpakError("%s would need %d runs; raise --chunk or --min-run" % (key, len(runs)))
            records[key] = (path_hash(key), size, crc, len(run_table), len(runs))
            run_table.extend(runs)
    for key in dirs:
        check_key(key)
        records[key] = (path_hash(key), DIR_SIZE, 0, 0, 0)
    if len(records) > MAX_ENTRIES:
        raise VpakError("too many entries")
    by_hash = {}
    for name, record in records.items():
        other = by_hash.setdefault(record[0], name)
        if other != name:
            raise VpakError("path hash collision: %r and %r both hash to %016x" % (other, name, record[0]))
    ordered = sorted(records.items(), key=lambda item: (index_bucket(item[0], item[1][0], grouped), item[1][0]))
    names = "".join(name + "\n" for name, _ in ordered).encode("utf-8")
    return ordered, run_table, names


def refuse_to_drop_entries(pack_dir, out_path, loose_keys):
    """When building over pack_dir/msr.vpak without --merge, entries that only the old archive holds would vanish (and
    with --remove-loose the loose files go too). Refuse unless the caller said --replace. A damaged old archive has no
    entries worth keeping that can be told apart, so it may be replaced."""
    existing = pack_dir / ARCHIVE_NAME
    if not existing.is_file() or not out_path.exists() or not os.path.samefile(existing, out_path):
        return
    try:
        with Vpak(existing) as old:
            lost = [name for name in old.files() if name not in loose_keys]
    except (VpakError, OSError):
        return
    if lost:
        raise VpakError("%s holds %d entries with no loose file (for example %s); building without --merge would drop "
                        "them. Pass --merge to keep them or --replace to drop them" % (existing, len(lost), lost[0]))


def build(pack_dir, out_path=None, merge=False, chunk=DEFAULT_CHUNK, min_run=DEFAULT_MIN_RUN, jobs=8, replace=False,
          check=None, grouped=False):
    """Write pack_dir/msr.vpak (or out_path) atomically. Returns the path written.

    `check(temp_path)` runs on the finished file before it is moved into place; it raises to abort, and then the old
    archive is untouched. Without merge, entries only an existing archive holds are refused unless replace is set."""
    pack_dir = Path(pack_dir)
    out_path = Path(out_path) if out_path else pack_dir / ARCHIVE_NAME
    if chunk < 512 or chunk & (chunk - 1):
        raise VpakError("chunk size must be a power of two of at least 512")
    sources, dirs, old = gather_sources(pack_dir, merge)
    try:
        if not merge and not replace:
            refuse_to_drop_entries(pack_dir, out_path, set(sources))
        if not sources:
            raise VpakError("nothing to pack: %s has no %s files" % (pack_dir, "/".join(t + "/" for t in TREES)))
        keys = _sorted_keys(sources)
        described = describe_all([sources[k] for k in keys], chunk, jobs)
        plan = plan_layout(described, chunk, min_run)
        grouped = grouped or (old is not None and old.grouped)
        ordered, run_table, names = layout_tables(keys, dirs, described, plan, grouped)
        fanout, running, counts = [], 0, [0] * (FANOUT_SLOTS + 1)
        for name, record in ordered:
            counts[index_bucket(name, record[0], grouped) + 1] += 1
        for c in counts:
            running += c
            fanout.append(running)
        index = (struct.pack("<%dI" % len(fanout), *fanout) + b"".join(RECORD.pack(*record) for _, record in ordered) +
                 b"".join(RUN.pack(*run) for run in run_table))
        index_crc = crc32(index)
        tail = index + struct.pack("<I", index_crc) + struct.pack("<I", len(names)) + names + \
            struct.pack("<I", crc32(names, index_crc if grouped else 0))
        index_offset = align(plan.data_end)
        total = index_offset + len(tail)
        if total >= MAX_ARCHIVE:
            raise ArchiveTooLarge("archive would be %d bytes; keep it under 2 GiB (the console reads sizes as signed 32-bit)"
                            % total)
        magic, version = (GROUPED_MAGIC, GROUPED_VERSION) if grouped else (MAGIC, VERSION)
        header = HEADER.pack(magic, version, chunk, len(ordered), len(run_table), plan.unique_chunks,
                             plan.data_end, index_offset, total, 0, 0, 0, 0)
        header = header[:-4] + struct.pack("<I", crc32(header[:-4]))

        out_path.parent.mkdir(parents=True, exist_ok=True)
        handle, temp_name = tempfile.mkstemp(prefix=out_path.name + ".tmp-", dir=str(out_path.parent))
        temp = Path(temp_name)
        try:
            with os.fdopen(handle, "wb") as out:
                out.write(header)
                position = HEADER.size
                for file_index, chunk_index, offset, length in plan.new_chunks:
                    if offset != position:
                        raise VpakError("internal error: chunk plan is not sequential")
                    source = sources[keys[file_index]]
                    data = source.read_at(chunk_index * chunk, length)
                    expected = described[file_index][2][chunk_index]
                    if len(data) != length or hashlib.sha256(data).digest() != expected:
                        raise VpakError("%s changed while the archive was being written" % source.key)
                    out.write(data)
                    position += length
                out.write(b"\0" * (index_offset - position))
                out.write(tail)
                out.flush()
                os.fsync(out.fileno())
            os.chmod(temp, 0o644)
            if check is not None:
                check(temp)
            os.replace(temp, out_path)
        except BaseException:
            temp.unlink(missing_ok=True)
            raise
    finally:
        if old is not None:
            old.close()
    return out_path
