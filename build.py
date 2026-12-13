#!/usr/bin/env python3
"""Build a private MSR-3DS Homebrew Launcher folder from your own Dreamcast dump."""
import argparse
import hashlib
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parent
sys.path.insert(0, str(ROOT))
from builder import disc

REQUIRED = ("PACK.txt", "PACK-SHA256.txt", "manifest.txt", "frontend.msrfe", "fe/hold.txt", "fe/credits.bin",
            "selected_route.txt", "city_cells.bin", "car_groups.txt", "msr.vpak", "ai_data.bin",
            "audio/city_emitters.msae", "radio/tables.bin", "radio/audio/music/london_00.msa")
ENGINE = ("msr3ds.3dsx", "msr3ds.smdh")
LABEL = "MSR-3DS"


def say(message):
    print(message, flush=True)


def apple(script):
    result = subprocess.run(["osascript", "-e", script], capture_output=True, text=True)
    if result.returncode:
        if "(-128)" in result.stderr:
            raise SystemExit("Build cancelled.")
        raise RuntimeError(result.stderr.strip())
    return result.stdout.rstrip("\n")


def choose(image=None):
    """Use the system file picker. The selected image stays on this computer."""
    if sys.platform == "darwin":
        if not image:
            image = apple('POSIX path of (choose file with prompt "MSR-3DS  •  Select your USA Rev A GDI, CUE, Track 3 BIN or ISO")')
        mode = apple('button returned of (display dialog "Starter builds four circuits across three cities. Full converts the complete route catalogue and garage. Allow 5 GB for Starter or 40 GB for Full." with title "MSR-3DS  •  Choose your build" buttons {"Cancel", "Full", "Starter"} default button "Starter" cancel button "Cancel")')
        parent = apple('POSIX path of (choose folder with prompt "Choose a folder on your computer for the finished MSR-3DS build")')
    else:
        try:
            import tkinter as tk
            from tkinter import filedialog, messagebox
            window = tk.Tk()
        except Exception as exc:
            raise RuntimeError("No file picker available. Run python3 build.py IMAGE --output FOLDER.") from exc
        window.withdraw()
        try:
            image = image or filedialog.askopenfilename(title="MSR-3DS  •  Select a USA Rev A disc image",
                filetypes=[("Dreamcast discs", "*.gdi *.cue *.bin *.iso *.GDI *.CUE *.BIN *.ISO"), ("All files", "*")])
            if not image:
                raise SystemExit("Build cancelled.")
            full = messagebox.askyesnocancel("MSR-3DS", "Build the full catalogue and garage?\n\n"
                "Yes   •  Full, allow 40 GB\nNo    •  Starter, four circuits in three cities, allow 5 GB",
                default=messagebox.NO)
            if full is None:
                raise SystemExit("Build cancelled.")
            mode = "full" if full else "starter"
            parent = filedialog.askdirectory(title="Choose a folder for the finished MSR-3DS build")
        finally:
            window.destroy()
    if not image or not parent:
        raise SystemExit("Build cancelled.")
    return Path(image), Path(parent), mode.lower()


def verify_engine():
    checksums = (ROOT / "bin/SHA256SUMS").read_text(encoding="ascii").splitlines()
    expected = {name: digest for digest, name in (row.split() for row in checksums)}
    for name in ENGINE:
        payload = (ROOT / "bin" / name).read_bytes()
        if hashlib.sha256(payload).hexdigest() != expected.get(name):
            raise ValueError(f"Invalid engine file {name}. Extract a fresh copy of MSR-3DS.")


def convert(image, workspace, mode, jobs):
    source = workspace / "input"
    disc.extract(image, source, progress=say)
    say(f"\n[2/3] Building {mode} with {jobs} worker(s). Leave this window open.")
    ready = workspace / "output"
    (ready / "3ds").mkdir(parents=True)
    pack = ready / "3ds/msr3ds"
    subprocess.run([sys.executable, "-I", "-B", "-u", str(ROOT / "builder/pack.py"),
                    "--source", str(source), "--out", str(pack), "--mode", mode,
                    "--jobs", str(jobs)], cwd=ROOT, check=True)
    return ready


def install(ready, destination):
    pack = ready / "3ds/msr3ds"
    say("\n[3/3] Checking the game folder and installing the homebrew engine")
    for name in REQUIRED:
        path = pack / name
        if not path.is_file() or not path.stat().st_size:
            raise ValueError(f"Missing required pack file {name}")
    for name in ENGINE:
        shutil.copyfile(ROOT / "bin" / name, pack / name)
    if os.path.lexists(destination):
        raise FileExistsError(f"Output folder appeared during conversion. Preserving {destination}.")
    ready.rename(destination)


def build(image, parent, mode, jobs):
    parent = parent.expanduser().resolve()
    destination = parent / LABEL
    if os.path.lexists(destination):
        raise FileExistsError(f"{destination} already exists. Choose a different output folder.")
    if sys.platform not in ("darwin", "linux"):
        raise RuntimeError("Use macOS, Linux or Windows Subsystem for Linux (WSL).")
    if not shutil.which("cc"):
        raise RuntimeError("A C11 compiler named cc is required. See the setup instructions in README.md.")
    verify_engine()
    parent.mkdir(parents=True, exist_ok=True)
    available = shutil.disk_usage(parent).free / (1 << 30)
    recommended = 5 if mode == "starter" else 40
    if available < recommended:
        say(f"Low space warning. {available:.1f} GiB available, {recommended} GiB recommended.")
    say(f"\n[1/3] Reading {image.name} and verifying every game file")
    with tempfile.TemporaryDirectory(prefix=".msr-work-", dir=parent) as tmp:
        workspace = Path(tmp)
        ready = convert(image, workspace, mode, jobs)
        install(ready, destination)
    say(f"\nReady   {destination / '3ds/msr3ds'}")
    say("Copy the entire msr3ds folder into /3ds/ on your SD card. Back up an old installation first.")
    say("Open Homebrew Launcher and select Metropolis Street Racer 3DS. Keep your generated files private.")
    return destination


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image", type=Path, nargs="?", help="GDI, CUE, Track 3 BIN or ISO")
    parser.add_argument("--output", type=Path, help="parent folder for a new MSR-3DS directory")
    parser.add_argument("--mode", choices=("starter", "full"), help="defaults to starter")
    parser.add_argument("--jobs", type=int, default=2, choices=range(1, 9), help="conversion workers")
    parser.add_argument("--check", action="store_true", help="verify all disc files without building")
    parser.add_argument("--pick", action="store_true", help="use file and destination pickers")
    args = parser.parse_args()
    if sys.version_info < (3, 11):
        parser.error("Install Python 3.11 or newer, then try again.")
    if args.check:
        if not args.image:
            parser.error("--check needs an image path")
        with tempfile.TemporaryDirectory(prefix="msr-verify-") as tmp:
            disc.extract(args.image, tmp, progress=say)
        say(f"Verified   {disc.EDITION}")
        return
    if args.pick or not args.image:
        if args.output or args.mode:
            parser.error("Give an image path with --output or --mode, or use the interactive picker alone.")
        image, parent, mode = choose(args.image)
    else:
        image, parent, mode = args.image, args.output or Path.cwd(), args.mode or "starter"
    build(image, parent, mode, args.jobs)


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError, RuntimeError, subprocess.CalledProcessError) as exc:
        sys.exit(f"\nBuild stopped   {exc}")
    except KeyboardInterrupt:
        sys.exit("\nBuild cancelled.")
