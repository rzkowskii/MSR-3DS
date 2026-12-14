# Build and verify the native engine

For normal play, follow [Build your copy](README.md#build-your-copy). The two files in `bin/` let you convert your disc without cross-compiling anything.

## Native 3DS target

Use devkitPro with devkitARM, libctru, citro3d, citro2d, picasso, smdhtool and 3dsxtool. Start a shell with `DEVKITPRO` and `DEVKITARM` configured and the toolchain on your `PATH`. Use a checkout path without spaces for GNU Make. The disc converter accepts paths with spaces.

From the project root, build the hardware variant with the same options as the included engine.

```sh
make -C work/port/3ds/proto -B -j4 HW=1
```

This produces `msr3ds-hw.3dsx` and `msr3ds-hw.smdh` in `work/port/3ds/proto/`. The build uses the icon in `proto/icon.png` and the radio runner in `lanes/r2-music/`. The shaders are assembled locally. The build reads no disc data. The included engine was built with devkitARM GCC 16.1.0. Different toolchains may produce different hashes.

Compare a fresh build with the bundled files, or replace both in a private checkout after making changes.

```sh
cmp work/port/3ds/proto/msr3ds-hw.3dsx bin/msr3ds.3dsx
cmp work/port/3ds/proto/msr3ds-hw.smdh bin/msr3ds.smdh
```

For a custom build, refresh the checksums that the launcher verifies.

```sh
cp work/port/3ds/proto/msr3ds-hw.3dsx bin/msr3ds.3dsx
cp work/port/3ds/proto/msr3ds-hw.smdh bin/msr3ds.smdh
(cd bin && shasum -a 256 msr3ds.3dsx msr3ds.smdh > SHA256SUMS)
```

For emulator development, omit `HW=1` to build `msr3ds.3dsx` with audio output disabled at compile time. Never include an extracted game or generated asset pack in a source distribution.

## How the local build works

1. [Disc reader](builder/disc.py) checks the ISO 9660 catalogue, handles the GD-ROM data-track offset and verifies a digest covering every file name, length and SHA-256. The converter checks the extracted tree before use.
2. [Catalogue](builder/catalogue.py) resolves the route slots. [Pack builder](builder/pack.py) prepares day and night scenes, the garage, events, scoring data, graphics and menu backgrounds. A host C compiler accelerates the geometry work.
3. [Audio conversion](builder/sound.py) processes the sample banks, ADX streams, city layouts and station programming. The local `radio/tables.bin` file replaces the need to embed station records in the executable. A missing or incompatible table disables radio playback.
4. [VPAK assembly](work/port/3ds/tools/vpak.py) checks the archive against the files it replaces. Each output includes `PACK.txt` and `PACK-SHA256.txt`. The launcher checks required files, adds the verified engine and icon, and moves the finished folder into place.

## Verification

These checks use synthetic inputs and the bundled executable. They do not require a game disc.

```sh
python3 -I -B -m unittest discover -s tests
(cd bin && shasum -a 256 -c SHA256SUMS)
```

For a local integration check, use a new output folder, run the [Starter build](README.md#build-your-copy) and verify its inventory **before** playing or changing any settings. From the resulting `3ds/msr3ds` directory, run `shasum -a 256 -c PACK-SHA256.txt`. On a system with GNU coreutils, `sha256sum -c` also works.

Then open Quick Race, start Buchanan North, accelerate, brake and accelerate again. Confirm the car moves, the HUD updates and Pause returns control. Exit normally and reopen your profile to check save persistence.

### Check Time Attack

From the project root, run the command for your build. Point it at the converted folder on your computer.

```sh
python3 -I -B tests/test_time_attack.py starter "$HOME/Games/MSR-3DS/3ds/msr3ds"
python3 -I -B tests/test_time_attack.py full "$HOME/Games/Full/MSR-3DS/3ds/msr3ds"
```

The [checker](tests/test_time_attack.py) reads the circuit list and checks the day and night copies of `events/time_attack.bin` for each installed circuit. It expects four pairs for Starter or 253 for Full. Both copies must match and describe a single three-lap Time Attack. A chapter event in `selected_event.bin` can be a Hot Lap, so it cannot stand in for a missing Time Attack file.

This check leaves the pack unchanged. To test the race itself, drive three laps of the same circuit by day and at night and confirm that each run reaches the results screen.
