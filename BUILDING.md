# Build and verify the native engine

For normal play, follow [Build your copy](README.md#build-your-copy). The bundled programs in `bin/` let you convert a disc locally. This page covers rebuilding them from source and checking the result.

## Native 3DS target

Use devkitPro with devkitARM, libctru, citro3d, citro2d, picasso, smdhtool and 3dsxtool. Start a shell with `DEVKITPRO` and `DEVKITARM` configured and the toolchain on your `PATH`. Use a checkout path without spaces for GNU Make. The disc converter accepts paths with spaces.

Build both variants from the project root. The second target reads its game assets from RomFS. Both targets write user settings, saves and reports to the SD card.

```sh
p=work/port/3ds/proto
make -C "$p" -j4 HW=1
make -C "$p" -j4 HW=1 IMAGE=1
arm-none-eabi-strip -s -o "$p/msr3ds.program" "$p/msr3ds-hw-image.elf"
cmp "$p/msr3ds-hw.3dsx" bin/msr3ds.3dsx
cmp "$p/msr3ds-hw.smdh" bin/msr3ds.smdh
cmp "$p/msr3ds-hw-image.smdh" bin/msr3ds.smdh
cmp "$p/msr3ds.program" bin/msr3ds.program
```

The builds use `proto/icon.png` and the radio runner in `lanes/r2-music/`. Shaders are assembled locally. The engine can be built without a disc. Omit `HW=1` for the development `.3dsx` with audio output disabled at compile time. In the supplied hardware builds, [the control settings](work/port/3ds/proto/source/controls.h) enable sound by default until a profile chooses otherwise. Automated driving tests keep sound muted. The supplied programs use devkitARM GCC 16.1.0. Compiler and SDK versions can change the hashes.

## Desktop converters

[builder/native.py](builder/native.py) compiles a small shared library for geometry, collision and event data. Run the command for your host, or cross-compile with a suitable compiler. macOS needs Apple's command line tools for the universal library and ad hoc signing. The Windows build uses 64-bit MinGW-w64. The Linux targets below use Zig 0.14.1 as a C compiler.

```sh
python3 -I -B builder/native.py --target macos --out local-bin
python3 -I -B builder/native.py --target windows --cc x86_64-w64-mingw32-gcc --out local-bin
python3 -I -B builder/native.py --target linux-x64 --cc "zig cc -target x86_64-linux-gnu.2.17 -fno-sanitize=undefined" --out local-bin
python3 -I -B builder/native.py --target linux-arm64 --cc "zig cc -target aarch64-linux-gnu.2.17 -fno-sanitize=undefined" --out local-bin
```

For a private build, copy your modified programs into `bin/` using the names in [SHA256SUMS](bin/SHA256SUMS). Refresh the list only after you have reviewed the replacements. If a downloaded program fails its integrity check, extract a fresh ZIP.

```sh
(cd bin && shasum -a 256 msr3ds.3dsx msr3ds.smdh msr3ds.program convert-* > SHA256SUMS)
```

## How the local build works

1. [Disc reader](builder/disc.py) checks the ISO 9660 catalogue, handles the GD-ROM data-track offset and verifies a digest covering every file name, length and SHA-256. The converter checks the extracted tree before use.
2. [Catalogue](builder/catalogue.py) resolves the route slots. [Pack builder](builder/pack.py) prepares day and night scenes, the garage, events, scoring data, graphics and menu backgrounds. The converter loads the verified native library for the current computer. Local time settings determine the home UTC offset written into the scene manifests.
3. [Audio conversion](builder/sound.py) processes the sample banks, ADX streams, city layouts and station programming. The local `radio/tables.bin` file replaces the need to embed station records in the executable. A missing or incompatible table disables radio playback.
4. [VPAK assembly](work/port/3ds/tools/vpak.py) checks the archive against the files it replaces. Each output includes `PACK.txt` and `PACK-SHA256.txt`. For SD builds, the launcher adds the verified engine and icon.
5. [Cartridge packaging](builder/image.py) uses the stripped ARM executable, icon, [cartridge settings](builder/image.rsf) and fresh assets. The GUI uses [Project_CTR makerom 0.19.0](https://github.com/3DSGuy/Project_CTR/releases/tag/makerom-v0.19.0) by default. It selects [0.18.3](https://github.com/3DSGuy/Project_CTR/releases/tag/makerom-v0.18.3) on macOS 11–14 and older glibc versions. Each OS, CPU and release combination has its own ZIP digest. The converter checks that digest and starts the program with `-help` before processing the disc. An explicit executable passed through `--makerom` is a local developer override.
6. The reader checks the NCSD and NCCH headers, program ID, unencrypted flag and RomFS extent. It then verifies the digest of every embedded file against the conversion. The [session](builder/session.py) publishes a new output folder only after successful conversion. For reproducibility, compare the asset manifest and the executable partition. The enclosing cartridge header can vary across runs.

[The launcher](builder/launcher.py) binds only to the local loopback interface using a random port. It restricts requests to the current session and browser origin. The browser transfers the selected disc in chunks of up to 8 MiB. A path supplied directly to the launcher can be read in place. Keep disc dumps, extracted files, generated builds, saves and diagnostic reports out of the source distribution.

## Verification

These checks use synthetic inputs and the bundled programs. They do not require a game disc. The log reader tests cover restarted races, incomplete logs, missed frames and camera changes.

```sh
python3 -I -B -m unittest discover -s tests
python3 -I -B tools/test_playtest_log.py
(cd bin && shasum -a 256 -c SHA256SUMS)
```

For a local integration check, use a new output folder, run the [Starter build](README.md#build-your-copy) with **Both** and verify its inventory **before** playing or changing any settings. From the resulting `3ds/msr3ds` directory, run `shasum -a 256 -c PACK-SHA256.txt`. On a system with GNU coreutils, `sha256sum -c` also works.

Test the standalone `.3ds` in Azahar with a clean virtual SD folder. A previous pack can mask missing files when testing a file loader. Test the `.3dsx` with its converted folder on a supported handheld. For each format, open Quick Race, start Buchanan North, accelerate, brake and accelerate again. Confirm the car moves, the HUD updates and Pause returns control. Exit normally and reopen your profile to check save persistence.

### Check Time Attack

From the project root, run the command for your build. Point it at the converted folder on your computer.

```sh
python3 -I -B tests/test_time_attack.py starter "$HOME/Games/MSR-3DS/3ds/msr3ds"
python3 -I -B tests/test_time_attack.py full "$HOME/Games/Full/MSR-3DS/3ds/msr3ds"
```

The [checker](tests/test_time_attack.py) reads the circuit list and checks the day and night copies of `events/time_attack.bin` for each installed circuit. It expects eight pairs for Starter or 253 for Full and checks that every circuit available on a fresh profile is installed. The day and night copies must match. The timing packet contains a default lap count of three. During a Time Attack, [the race loader](work/port/3ds/proto/source/event.c) sets the active lap limit to zero so the driver decides when to finish. A chapter event in `selected_event.bin` can be a Hot Lap, so it cannot stand in for a missing Time Attack file.

This check leaves the pack unchanged. To test the race itself, drive three laps of the same open circuit by day and at night. After each run, choose **START → Quit race**, confirm, and check that the results screen shows a best lap. Reopen the course and verify the saved time.
