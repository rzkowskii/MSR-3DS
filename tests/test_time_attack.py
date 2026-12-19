"""Check the Time Attack event in both scenes of a local Starter or Full build."""
import argparse
from pathlib import Path
import struct
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "builder"))
import pack


def check_pair(day, night):
    if day != night:
        raise ValueError("day and night Time Attack events differ")
    # The event loader expects a single stage, separate from chapter races.
    info = pack.roster.read_packet(day, race=-1, stage=0)
    laps = struct.unpack_from("<I", day, 8)[0]
    if info["mode"] != 2 or day[129] != 0 or day[131] != 1 or laps != 3:
        raise ValueError("expected a three-lap Time Attack event")


def check_pack(root, mode):
    rows = (root / "frontend.msrfe").read_text(encoding="latin1").split("\n")
    circuits = {}
    for line in rows:
        if not line.startswith("K\t"):
            continue
        _, circuit, _, _, flags, folder, *_ = line.split("\t")
        location = int(flags) & (4 | 8)  # Root circuit or archived circuit.
        if not location:
            continue
        if (circuit in circuits or location != (4 if circuit == pack.ROOT else 8)
                or folder != pack.frontend.pack_dir(circuit)):
            raise ValueError(f"Invalid circuit entry for {circuit}")
        circuits[circuit] = folder

    pack.check_open_routes((row.split("\t") for row in rows if row.startswith("A\t")), circuits)
    expected = len(pack.STARTER) if mode == "starter" else 253
    if len(circuits) != expected or pack.ROOT not in circuits or (
            mode == "starter" and set(circuits) != set(pack.STARTER)):
        raise ValueError(f"Expected the {mode} catalogue with {expected} installed circuits")

    # The root circuit is loose. All other circuits are mounted from the archive.
    with pack.vpak.Vpak(root / "msr.vpak") as archive:
        def read(circuit, name):
            if circuit == pack.ROOT:
                return (root / name).read_bytes()
            return archive.read(circuits[circuit] + name)

        for circuit in circuits:
            try:
                check_pair(read(circuit, "events/time_attack.bin"),
                           read(circuit, "night/events/time_attack.bin"))
            except (KeyError, OSError, ValueError, pack.roster.RosterError) as exc:
                raise ValueError(f"{circuit} — {exc}") from exc
    return len(circuits)


class TimeAttackTests(unittest.TestCase):
    def setUp(self):
        self.event = bytearray(192)
        struct.pack_into("<4sII", self.event, 0, b"MSRE", 2, 3)
        struct.pack_into("<4B4xii", self.event, 128, 2, 0, 0, 1, -1, -1)

    def test_fresh_profile_can_start_time_attack(self):
        opening = ("STJAMES 09", "TRAFALGAR 10", "FISHERMANS 34", "SHINJUKU 16")
        records = [("A", str(i), name, "1", "0") for i, name in enumerate(opening)]
        records.append(("A", "4", "PACIFIC 01", "0", "-8"))
        self.assertEqual(len(set(pack.STARTER)), 8)
        self.assertTrue({pack.ROOT, "PACIFIC 01", "PACIFIC 07", "ASAKUSA 11"} <= set(pack.STARTER))
        pack.check_open_routes(records, pack.STARTER)
        for route in opening:
            with self.subTest(missing=route), self.assertRaisesRegex(ValueError, route):
                pack.check_open_routes(records, set(pack.STARTER) - {route})
        with self.assertRaisesRegex(ValueError, "disc revision"):
            pack.check_open_routes(records[1:], pack.STARTER)

    def test_matching_scenes(self):
        check_pair(self.event, self.event)

    def test_missing_archived_night_event_cannot_fall_back_to_selected_event(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            records = [("A", str(i), name, "1") for i, name in enumerate(pack.TIME_ATTACK_OPEN)]
            for circuit in pack.STARTER:
                flags = "4" if circuit == pack.ROOT else "8"
                records.append(("K", circuit, "", "", flags, pack.frontend.pack_dir(circuit)))
                folder = pack.scene_folder(root, circuit)
                for scene in (folder, folder / "night"):
                    (scene / "events").mkdir(parents=True)
                    (scene / "selected_event.bin").write_bytes(self.event)
                    if circuit != "PACIFIC 01" or scene == folder:
                        (scene / "events/time_attack.bin").write_bytes(self.event)
            (root / "frontend.msrfe").write_bytes(pack.frontend.serialise(records))
            pack.vpak.build(root, jobs=1)
            with self.assertRaisesRegex(ValueError, "PACIFIC 01.*night/events/time_attack.bin"):
                check_pack(root, "starter")

    def test_different_night_event(self):
        with self.assertRaisesRegex(ValueError, "day and night"):
            check_pair(self.event, b"")

    def test_wrong_event_in_both_scenes(self):
        for offset, value in ((8, 5), (128, 0), (129, 1), (131, 2), (140, 3)):
            with self.subTest(offset=offset):
                wrong = self.event.copy()
                wrong[offset] = value
                with self.assertRaises((ValueError, pack.roster.RosterError)):
                    check_pair(wrong, wrong)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("mode", choices=("starter", "full"))
    parser.add_argument("folder", type=Path, help="Local 3ds/msr3ds directory")
    args = parser.parse_args()
    try:
        count = check_pack(args.folder, args.mode)
    except (OSError, ValueError, pack.vpak.VpakError) as exc:
        parser.exit(1, f"Time Attack check failed. {exc}\n")
    print(f"Verified day and night Time Attack events for {count} circuits")
