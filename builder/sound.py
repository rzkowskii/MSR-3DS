"""Convert sound effects, city ambience and radio programming from a verified local dump."""
import argparse
import hashlib
import os
from pathlib import Path
import shutil
import struct
import sys

HERE = Path(__file__).resolve().parent
sys.path[:0] = [str(HERE / "audio"), str(HERE.parent / "work/scripts"),
                str(HERE.parent / "work/port/3ds/tools")]
import audio_extract
import city
import prepare_audio_pack as audio
import reverb_pack
import stations
from sh4_mini import Cpu

ENGINE_BANKS = ("MX5", "ALFASPIDER", "TVR", "MGF", "RX7", "MEGANE", "BARCHETTA")
EFFECTS = ("COMMONBANK", "CURSORBANK", "RAIN", "SNOW", "LONDON", "SANFRANCISCO", "TOKYO")
IMAGE_HASH = "7780f031bc7124dd68e2b411daf5e6fb636589ab4ea9b36427531d95517d9888"


def share(src, dst):
    # Deduplicate immutable files in the fresh output. FAT volumes need real copies.
    try:
        os.link(src, dst)
    except OSError:
        shutil.copyfile(src, dst)


def layers(image, dest):
    cpu = Cpu(image)
    cpu.call(0x8c0207d0)
    layout = cpu.bytes_at(0x8c1acb00, 4096)
    for i, bank in enumerate(ENGINE_BANKS):
        a, b = (group + i * 128 for group in (0x2f4, 0x674))
        packet = struct.pack("<4sBBBB", b"MSEL", 1, i, 4, 2)
        packet += layout[a:a+128] + layout[b:b+64]
        (dest / f"engine_layers_{bank}.msel").write_bytes(packet)


def music(files, dest, city_name, number):
    adx = audio_extract.afs_track(city_name, number, str(files))
    (dest / f"{city_name}_{number:02d}.msa").write_bytes(audio.music_from_adx(adx))


def convert(files, pack):
    image = (files / "MSR.BIN").read_bytes()
    if hashlib.sha256(image).hexdigest() != IMAGE_HASH:
        raise ValueError("Expected the verified USA Rev A executable")
    print("Converting engine and effects banks", flush=True)
    hsi = (files / "SOUND/SAMPLES.HSI").read_bytes()
    master = pack / "audio"
    (master / "sfx").mkdir(parents=True, exist_ok=True)
    layers(image, master)
    for bank in EFFECTS + ENGINE_BANKS:
        smpb = audio_extract.load_bank(bank, str(files))
        data = audio.bank_from_smpb(smpb, audio.ENGINE_PROGRAMS if bank in ENGINE_BANKS else ())
        (master / "sfx" / f"{bank}.mss").write_bytes(data)
    (master / "audio.cfg").write_text(audio.settings_text(), encoding="ascii", newline="\n")
    emitters = {}
    for circuit in [pack, *sorted((pack / "circuits").glob("*/"))]:
        meta = dict(s.split("=", 1) for s in (circuit / "manifest.txt").read_text(
            encoding="utf-8").splitlines() if "=" in s)
        area = meta["circuit_id"].split()[0]
        engine = audio.engine_bank_for_car(files, meta["vehicle_id"])
        dest = circuit / "audio"
        if circuit != pack:
            dest.mkdir(exist_ok=True)
            shutil.copytree(master / "sfx", dest / "sfx", copy_function=share)
            for src in master.glob("engine_layers_*.msel"):
                share(src, dest / src.name)
            shutil.copyfile(master / "audio.cfg", dest / "audio.cfg")
        share(master / f"engine_layers_{engine}.msel", dest / "engine_layers.msel")
        (dest / "selected_engine.txt").write_text(f"audio/sfx/{engine}.mss\n", encoding="ascii", newline="\n")
        selector = f"{city.AREAS.index(area) // 3}\n"
        (dest / "radio_city.txt").write_text(selector, encoding="ascii", newline="\n")
        if (circuit / "night").is_dir():
            night = circuit / "night/audio"
            night.mkdir(exist_ok=True)
            (night / "radio_city.txt").write_text(selector, encoding="ascii", newline="\n")
        if area not in emitters:
            emitters[area] = city.emitters(image, area, master, hsi)
        (dest / "city_emitters.msae").write_bytes(emitters[area])
        if area in ("ASAKUSA", "SHIBUYA", "STJAMES", "TRAFALGAR"):
            reverb_pack.build_area(files, area, circuit)
    print("Converting menu music and radio", flush=True)
    (pack / "frontend_music").mkdir(exist_ok=True)
    for part, index in audio.FRONTEND_MUSIC:
        music(files, pack / "frontend_music", part, index)
    radio = pack / "radio"
    tracks = radio / "audio/music"
    tracks.mkdir(parents=True, exist_ok=True)
    (radio / "tables.bin").write_bytes(stations.tables(image))
    (radio / "station.txt").write_bytes(b"0\n")
    for part, count in (("london", 25), ("sanfran", 9), ("tokyo", 15), ("voice", 200)):
        for index in range(count):
            music(files, tracks, part, index)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--files", type=Path, required=True)
    parser.add_argument("--pack", type=Path, required=True)
    options = parser.parse_args()
    convert(options.files.resolve(), options.pack.resolve())
