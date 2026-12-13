"""Read and encode tunnel paths."""
import pathlib
import struct
import sys

HERE = pathlib.Path(__file__).resolve().parent
if str(HERE) not in sys.path:
    sys.path.insert(0, str(HERE))

MAGIC = b"MSRV"
VERSION = 1


def extract_reverb_from_dyr(dyr_path):
    """Return list of (reverb_value, [(x, y, z), ...]) matching FUN_8c0746e0."""
    import spline as sp

    buf = sp.load(dyr_path)
    _, _, blk = next(sp.route_blocks(buf))
    reverbs = []
    for tag, data in sp.chunks(blk, 0, len(blk), []):
        if tag == 0x26 and blk[data : data + 32].split(b"\0")[0] == b"Reverb":
            val, cnt = struct.unpack_from("<fI", blk, data + 0x20)
            pts = [struct.unpack_from("<3f", blk, data + 0x28 + 12 * i) for i in range(cnt)]
            reverbs.append((val, pts))
    return reverbs


def pack_reverb(reverbs):
    """Serialize reverbs into MSRV v1 binary format."""
    total_pts = sum(len(pts) for _, pts in reverbs)
    header = struct.pack("<4sHHI", MAGIC, VERSION, len(reverbs), total_pts)
    poly_tbl = bytearray()
    pt_tbl = bytearray()
    first = 0
    for val, pts in reverbs:
        poly_tbl += struct.pack("<fII", float(val), len(pts), first)
        for x, y, z in pts:
            pt_tbl += struct.pack("<3f", float(x), float(y), float(z))
        first += len(pts)
    return header + bytes(poly_tbl) + bytes(pt_tbl)


def area_from_name(name):
    """Accept either 'STJAMES' or 'STJAMES 27' / 'STJAMES_27'."""
    return name.strip().split()[0].split("_")[0].upper()


def build_area(disc_dir, area_name, out_dir):
    area = area_from_name(area_name)
    dyr = pathlib.Path(disc_dir) / "GAME" / "AREAS" / f"{area}.DYR"
    reverbs = extract_reverb_from_dyr(dyr)
    blob = pack_reverb(reverbs)
    dst = pathlib.Path(out_dir) / "audio" / "reverb.bin"
    dst.parent.mkdir(parents=True, exist_ok=True)
    dst.write_bytes(blob)
    tunnels = sum(1 for v, _ in reverbs if v == 100.0)
    return dst, len(reverbs), tunnels, len(blob)
