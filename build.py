#!/usr/bin/env python3
"""Build a private MSR-3DS cartridge image or Homebrew Launcher folder from your own disc."""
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
from builder import disc, image as cartridge

sys.path.insert(0, str(ROOT / "work/scripts"))
import msr_native

REQUIRED = ("PACK.txt", "PACK-SHA256.txt", "manifest.txt", "frontend.msrfe", "fe/hold.txt", "fe/credits.bin",
            "selected_route.txt", "city_cells.bin", "vms_icon.bin", "car_groups.txt", "msr.vpak", "ai_data.bin",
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
        mode = apple('button returned of (display dialog "Starter builds eight circuits across three cities. Full converts the complete route catalogue and garage. Allow 5 GB for Starter or 40 GB for Full." with title "MSR-3DS  •  Choose your build" buttons {"Cancel", "Full", "Starter"} default button "Starter" cancel button "Cancel")')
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
                "Yes   •  Full, allow 40 GB\nNo    •  Starter, eight circuits in three cities, allow 5 GB",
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


def verify_engine(output="3dsx"):
    checksums = (ROOT / "bin/SHA256SUMS").read_text(encoding="ascii").splitlines()
    expected = {name: digest for digest, name in (row.split() for row in checksums)}
    files = ENGINE if output != "3ds" else ("msr3ds.smdh",)
    if output != "3dsx":
        files += ("msr3ds.program",)
    for name in files:
        payload = (ROOT / "bin" / name).read_bytes()
        if hashlib.sha256(payload).hexdigest() != expected.get(name):
            raise ValueError(f"Invalid engine file {name}. Extract a fresh copy of MSR-3DS.")


def convert(image, workspace, mode, jobs):
    source = workspace / "input"
    disc.extract(image, source, progress=say)
    say(f"\n[2/3] Building {mode} with {jobs} worker(s)")
    ready = workspace / "output"
    (ready / "3ds").mkdir(parents=True)
    pack = ready / "3ds/msr3ds"
    subprocess.run([sys.executable, "-I", "-B", "-u", str(ROOT / "builder/pack.py"),
                    "--source", str(source), "--out", str(pack), "--mode", mode,
                    "--jobs", str(jobs)], cwd=ROOT, check=True)
    return ready


def install(ready, destination, output, makerom, mode):
    pack = ready / "3ds/msr3ds"
    say("\n[3/3] Checking the game files and preparing the selected output")
    required = REQUIRED + (("demo_grid.txt", "circuit_maps.bin") if mode == "full" else ())
    for name in required:
        path = pack / name
        if not path.is_file() or not path.stat().st_size:
            raise ValueError(f"Missing required pack file {name}")
    if output != "3dsx":
        image = cartridge.create(pack, ready.parent, makerom, say)
        if output == "3ds":
            ready = ready.parent / "cartridge"
            ready.mkdir()
        image.rename(ready / cartridge.NAME)
    if output != "3ds":
        for name in ENGINE:
            shutil.copyfile(ROOT / "bin" / name, pack / name)
    if os.path.lexists(destination):
        raise FileExistsError(f"Output folder appeared during conversion. Preserving {destination}.")
    ready.rename(destination)


def space_gib(mode, output):
    return (5 if mode == "starter" else 40) + (0 if output == "3dsx" else 3)


def build(image, parent, mode, jobs, output="3dsx", makerom=None, download=False):
    if output not in ("3ds", "3dsx", "both") or mode not in ("starter", "full") or not 1 <= jobs <= 8:
        raise ValueError("Choose .3ds, .3dsx or both, Starter or Full, and 1 to 8 workers.")
    parent = parent.expanduser().resolve()
    destination = parent / LABEL
    if os.path.lexists(destination):
        raise FileExistsError(f"{destination} already exists. Choose a different output folder.")
    if not msr_native.library() and not shutil.which("cc"):
        raise RuntimeError("This CPU needs a C11 compiler named cc. See README.md.")
    verify_engine(output)
    parent.mkdir(parents=True, exist_ok=True)
    available = shutil.disk_usage(parent).free / (1 << 30)
    recommended = space_gib(mode, output)
    if available < recommended:
        say(f"Low space warning. {available:.1f} GiB available, {recommended} GiB recommended.")
    say(f"\n[1/3] Reading {image.name} and verifying every game file")
    with tempfile.TemporaryDirectory(prefix=".msr-work-", dir=parent) as tmp:
        workspace = Path(tmp)
        tool = None
        if output != "3dsx":
            disc.inspect(image)
            tool = cartridge.tool(workspace, makerom, download, say)
        ready = convert(image, workspace, mode, jobs)
        install(ready, destination, output, tool, mode)
    if output != "3dsx":
        say(f"\nOpen in Azahar   {destination / cartridge.NAME}")
    if output != "3ds":
        say(f"\nReady   {destination / '3ds/msr3ds'}")
        say("Back up an old installation. Copy the entire msr3ds folder to /3ds/ on the SD card.")
        say("Open Homebrew Launcher and select Metropolis Street Racer 3DS.")
    say("Keep your generated game files private.")
    return destination


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image", type=Path, nargs="?", help="GDI, CUE, Track 3 BIN or ISO")
    parser.add_argument("--output", type=Path, help="parent folder for a new MSR-3DS directory")
    parser.add_argument("--mode", choices=("starter", "full"), help="defaults to starter")
    parser.add_argument("--jobs", type=int, default=2, choices=range(1, 9), help="conversion workers")
    parser.add_argument("--format", choices=("3ds", "3dsx", "both"), default="3dsx",
                        help="standalone cartridge image, SD folder (default), or both")
    parser.add_argument("--makerom", type=Path, help="local makerom executable or official 0.19.0 / 0.18.3 release ZIP")
    parser.add_argument("--fetch-makerom", action="store_true", help="download the verified Project_CTR packager once")
    parser.add_argument("--gui", action="store_true", help="open the local drag-and-drop builder")
    parser.add_argument("--check", action="store_true", help="verify all disc files without building")
    parser.add_argument("--pick", action="store_true", help="use file and destination pickers")
    args = parser.parse_args()
    if sys.version_info < (3, 11):
        parser.error("Install Python 3.11 or newer, then try again.")
    if args.gui:
        from builder.launcher import launch
        return launch(args.image, args.output)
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
    build(image, parent, mode, args.jobs, args.format, args.makerom, args.fetch_makerom)


if __name__ == "__main__":
    try:
        main()
    except subprocess.CalledProcessError as exc:
        # The packer already wrote its diagnostic to the shared output stream.
        # Keep it visible instead of ending with the full command and paths.
        sys.exit(exc.returncode if exc.returncode > 0 else 1)
    except (OSError, ValueError, RuntimeError, subprocess.SubprocessError) as exc:
        sys.exit(f"\nBuild stopped   {exc}")
    except KeyboardInterrupt:
        sys.exit("\nBuild cancelled.")
