<p align="center">
  <img src="media/msr.png" width="116" alt="MSR skyline badge">
</p>

<h1 align="center">Metropolis Street Racer · 3DS</h1>

<p align="center">
  <strong>San Francisco, London and Tokyo on two screens</strong><br>
  An unofficial native single-player port for the Nintendo 3DS and 2DS families.
</p>

<p align="center">
  <a href="https://github.com/rzkowskii/MSR-3DS/archive/refs/heads/main.zip"><strong>Download the builder</strong></a> ·
  <a href="#build-your-copy">Make a .3ds</a> ·
  <a href="#play-on-a-handheld">Use an SD card</a> ·
  <a href="https://raw.githubusercontent.com/rzkowskii/MSR-3DS/main/media/quick-race.mp4">Watch the video</a>
</p>

<p align="center">
  <a href="https://raw.githubusercontent.com/rzkowskii/MSR-3DS/main/media/quick-race.mp4"><img src="media/quick-race.gif" width="800" alt="Six cars pulling away from the start of a Quick Race"></a>
</p>

**Bring your own Dreamcast USA Rev A disc dump.** Double-click the builder, drop in the ISO and choose a single `.3ds` for Azahar, a Homebrew Launcher folder for a handheld, or both. The ZIP includes the native engine and converters. All game data comes from your local copy.

The Full build offers **253 circuits across nine districts**. The Starter build gives you **eight routes**, including the steep run through Pacific Heights and the four Time Attack courses open on a new profile. Both let you race by day or night. The port is still in development. See [test status and limitations](#test-status) before choosing a build.

## Build your copy

1. [Download the ZIP](https://github.com/rzkowskii/MSR-3DS/archive/refs/heads/main.zip) and **extract the entire folder**. Keep `bin`, `builder`, `media` and `work` together.
2. Double-click the launcher for your computer. You won’t need a compiler, development kit or WSL.
3. If you don’t already have 64-bit [Python 3.11+](https://www.python.org/downloads/), the launcher offers to download a [portable copy](https://github.com/astral-sh/python-build-standalone/releases/tag/20261215) of up to 31 MiB. It checks the download and keeps it in your user cache. It leaves system Python alone. When the builder opens in your default browser, leave that tab and the launcher open.

| Computer | Double-click | Fallback with Python installed |
| --- | --- | --- |
| macOS 11+ on Apple silicon or Intel | **Build MSR.command** | In the extracted folder, run `python3 -I -B build.py --gui` |
| Windows 10/11 x64 | **Build MSR.cmd** | In the extracted folder, run `py -3 -I -B build.py --gui` |
| Linux x64 with glibc | **Build MSR.desktop** | Choose **Allow Launching** if required, or run `sh "Build MSR.sh"` |

<p align="center">
  <img src="media/builder.png" width="880" alt="Disc Builder with a local ISO selected, Full content, .3ds output and the destination folder">
</p>

4. Drop your **ISO** into the window or choose **browse files**. For a GDI or CUE set, select the **Track 3 BIN** beside the listing. You can also drop the tracks together if exactly one file is named like `Track03.bin` or `Game (Track 3).bin`. The reader accepts the high-density data track as a cooked 2048-byte ISO or raw 2352-byte Mode 1 BIN. A physical GD-ROM needs to be dumped first.
5. Choose **Full** or **Starter**, select **.3ds**, **.3dsx** or **Both** and use **Change** if you want a different destination. Build on your computer with room for temporary files.
6. Click **Build .3ds**, **Build SD folder** or **Build both**. Wait for **Ready to play** and click **Open folder**. The first build goes into `Games/MSR-3DS` in your home folder by default. Subsequent builds use a numbered folder to protect your existing files.

| Content | Circuits | Garage variants | Free space for an image or both | Free space for SD output only |
| --- | ---: | ---: | ---: | ---: |
| **Starter** | 8 | 89 | 10 GiB | 7 GiB |
| **Full** | 253 | 642 | 45 GiB | 42 GiB |

Each garage variant combines a car, roof and paint colour. Starter includes Pacific 01 and 07, St James 09 and 27, Asakusa 11, Trafalgar 10, Fishermans 34 and Shinjuku 16. In **Quick Race**, **ON SD** means you can drive that route, including when playing a standalone `.3ds`. If you see **NO PACK** in Starter, choose an installed course or build Full.

The free-space estimates allow for a temporary copy of the dropped image. The builder adjusts them to your actual file size. The final cartridge image is about **908 MiB** for Starter or **2.47 GiB** for Full.

<p align="center">
  <img src="media/converting.png" width="48%" alt="The builder converting the disc with a live count">
  <img src="media/ready.png" width="48%" alt="Full build with both the .3ds and SD output ready in the same folder">
</p>

**Privacy and offline use** · The browser talks to a temporary server on your computer. The converter checks all 777 game files. The first image build downloads a small [makerom ZIP from Project_CTR](https://github.com/3DSGuy/Project_CTR/releases/tag/makerom-v0.19.0) and verifies its SHA-256. On macOS 11–14 and Linux systems with glibc below 2.38, the builder selects [makerom 0.18.3](https://github.com/3DSGuy/Project_CTR/releases/tag/makerom-v0.18.3) for compatibility. The ZIP is cached and checked again on subsequent runs. No disc data, settings or saves are uploaded. With Python available, SD output works offline. Choose **Quit** when you finish to close the local server.

### Play in Azahar

Open **MSR-3DS.3ds** in Azahar. The program and all converted data are inside that one file. If your file picker only shows `.cci`, rename the file to `MSR-3DS.cci`. Saves and settings live on the emulator’s SD card, so keep that directory if you replace the image.

If a fresh profile shows **No sound** and mentions `/3ds/dspfirm.cdc`, you can still race. For sound, place your own console’s `dspfirm.cdc` in `3ds/` on Azahar’s virtual SD card. The builder leaves firmware out of the image.

### Play on a handheld

Use a homebrew-enabled 3DS or 2DS and select **.3dsx** or **Both**. Reserve at least 2 GiB on the card for Starter or 4 GiB for Full.

1. Power off the console. Back up any existing `/3ds/msr3ds/` folder, including `save/`. Keep the backup on your computer.
2. Open **MSR-3DS → 3ds** in your output folder. Copy the **whole `msr3ds` folder** to `/3ds/` at the root of the card. Start with a fresh folder so old packs and new assets stay separate.
3. Inside `/3ds/msr3ds/`, check that `msr3ds.3dsx`, `msr3ds.smdh`, `msr.vpak`, `manifest.txt`, `audio/`, `radio/` and the other converted files are together.
4. When updating a matching install, you can copy **only the backed-up `save/` directory** into the fresh `msr3ds` folder before first launch. Keep the original backup. A different car or circuit catalogue can prevent a save from loading. Keep Starter and Full saves separate.
5. Eject the card safely and reinsert it. Open **Homebrew Launcher → Metropolis Street Racer 3DS**.

<details>
<summary>Disc checks, offline builds, Linux ARM64 and troubleshooting</summary>

- **Disc rejected** · Check for *Metropolis Street Racer (USA, Rev A)*. Select Track 3. A low-density track, CHD, CDI, compressed archive, different pressing or modified game will fail. The command line also accepts a GDI or CUE descriptor next to its tracks.
- **Download unavailable** · For a manual setup, install 64-bit Python 3.11+ first. Choose the SD output, or supply the official ZIP for your OS using `--makerom`. Keep the ZIP intact so its checksum can be verified.
- **Folder picker unavailable on Linux** · Use the default folder, supply `--output`, or install Zenity, KDialog or Python Tk.
- **Linux ARM64** · The ARM64 converter supports SD output. For a cartridge image, supply a compatible local makerom executable with `--makerom`.
- **Conversion stopped** · Expand **Build details**. Check free space on the destination drive. On a low-memory computer, try Starter or run the command line with `--jobs 1`. Cancel discards only the temporary build.

Run these examples in the extracted folder, substituting your paths. On Windows, use `py -3` in place of `python3`. The command line expects a new destination and defaults to Starter and SD output.

```sh
python3 -I -B build.py "disc.gdi" --check
python3 -I -B build.py "Track 03.iso" --mode starter --format 3ds --fetch-makerom --output "First race"
python3 -I -B build.py "disc.gdi" --mode full --format both --makerom "path/to/official.zip" --jobs 4 --output "Full game"
```

</details>

## Race day

<p align="center">
  <img src="media/pacific-heights.png" width="32%" alt="Climbing through Pacific Heights in San Francisco">
  <img src="media/westminster.png" width="32%" alt="Westminster and the clock tower in London">
  <img src="media/shinjuku.png" width="32%" alt="Racing in the Shinjuku district of Tokyo">
</p>

**[Watch the new Quick Race video](https://raw.githubusercontent.com/rzkowskii/MSR-3DS/main/media/quick-race.mp4)** · [Earlier San Francisco run](https://raw.githubusercontent.com/rzkowskii/MSR-3DS/main/media/pacific.mp4)

The 30-second clip uses silent top-screen captures from the standalone image in Azahar. The built-in test driver handled the car. The video shows the three cities, rivals and lighting. Use on-device logs to measure frame timing.

Press **START**, open **Single Player**, choose a profile and pick a car in **Your Garage**. For a first drive in San Francisco, open **Quick Race → PACIFIC → Buchanan North (01)**. Try a three-lap race at midday with five opponents, then run the same course after midnight in the rain.

<p align="center">
  <img src="media/race-setup.png" width="45%" alt="Setting the route, time and field on the touch screen">
  <img src="media/dashboard.png" width="45%" alt="The race on the top screen and the live map on the touch screen">
</p>

For a timed drive on a new profile, choose **Time Attack → STJAMES → Great George Street East (09)**. Drive as many laps as you like. Press **START**, choose **Quit race** and confirm to finish and review your best lap.

For face-button driving, open **Options → Settings**, highlight **Controls** and press left until it reads **3DS**. Choose **Apply and save**. The same page has sound, volume, camera and mirror controls.

| Action | Classic 1 (default) | 3DS layout |
| --- | --- | --- |
| Steer | Circle Pad | Circle Pad or D-pad |
| Accelerate / brake | R / L | A / B |
| Handbrake | A | Y |
| Change camera | D-pad right | X |
| Reverse in automatic | X | L |
| Gear up / down in manual | B / X | R / L |
| Pause / see current controls | START | START |

On New models you can also use **ZR / ZL** for the pedals and the **C Stick** to look around.

## What changed on 19 December 2026

<p align="center">
  <img src="media/handheld.png" width="45%" alt="3DS setup with top-screen, night, steering and pedal settings">
  <img src="media/rain.png" width="45%" alt="A wet midnight start in San Francisco with brake lamps and shadows">
</p>

- **Disc Builder** · Parallel builds on Windows can now share city textures even while another circuit is reading them. If a build stops, open **Build details** to see the original conversion error. When you choose **Quit**, the builder sends its final reply before closing the local server. Closing the tab just after cancelling a transfer no longer prints a connection error in the terminal.
- **Handheld settings** · In **Options → Settings**, press **Y** for **3DS setup**. Pick **400 Fast** or **800 Sharp** where available, choose the Circle Pad dead zone and adjust pedal response. Move the pad to try the live steering bar. **START** applies changes for this session. **Y** saves them to the SD card. **X** previews the defaults and **B** cancels. The two settings slots are separate from career saves.
- **Night driving** · Keep **Original** lighting or choose **+** or **++** to brighten dark roads. Use the night button on the race dashboard to compare levels. Road shadows and tyre marks now darken only covered pixels, and tyre smoke fades at the edges. This targets the white rectangle reported beneath the car.
- **Quicker menus** · The loading message stays visible while a race starts. The game reuses the current backdrop for loading and saving, skips repeated checks for artwork and keeps responding while a previous image read stops. In Quick Race the top screen shows the lap count and grid size while the touch screen tracks loading.
- **Race performance** · The renderer reuses unchanged city geometry and starts rear-view work earlier. It combines car parts, track effects and adjacent updates to rival paint colours. The touch screen refreshes less often than the race display.
- **Original 3DS and 2DS** · The game now lights rivals directly in their display buffers, saving a second copy on every frame. These systems target 30 fps. New models keep a separate lighting worker and switch between 30 and 60 fps as the workload changes.
- **More to drive** · Full builds add detailed Quick Race rivals and two offline modes under **Internet**. Choose **Speed Challenge** to borrow a car and set a best lap without affecting career mileage or Kudos. Once you own a car, **Create Time Trial** saves a challenge for **Time Trials**. Both builds support open-ended Time Attack sessions by day and night.
- **Local diagnostics** · Recording starts automatically. The **Mark** button saves a short report without leaving the race. Short messages now share the same 32 KiB of memory more efficiently when the SD card is busy.

### Record a problem on a handheld

<p align="center">
  <img src="media/recording.png" width="460" alt="Live panel on the touch screen with green SD REC, input bars and a Mark button"><br>
  <em>Azahar touch screen. The displayed rate is from the emulator.</em>
</p>

1. During a race, tap **Live** on the timing panel. Green **SD REC** confirms the recorder is running. The bars show the most recent frame intervals.
2. Tap **Mark** when you see a lighting problem or feel a slowdown. You can also tap **… → REPORT → DASH**. The report records recent driving conditions, frame times, GPU timing and memory use.
3. Save your progress and quit to the title screen. Press **SELECT** there to exit. Wait until you are back in Homebrew Launcher, then power off before removing the card.
4. Copy `msr.log`, `msr.previous.log` if present and `msr-report-*.txt` from `/3ds/msr3ds/` to your computer. Five report slots are reused, so copy the reports before another session. If the game froze or crashed, look for `msr-stall.txt` or `msr-crash.txt` as well. Keep logs and saves private.

### Read a playtest on your computer

From the extracted builder folder, run the [offline log reader](tools/playtest_log.py) on a **local copy** of the logs. Use `py -3` in place of `python3` on Windows.

```sh
python3 -I -B tools/playtest_log.py "path/to/copied/logs"
```

You can also pass an individual `msr.log` file or add `--json`. Look for your **Mark**, the camera in use and the longest gap between frames. The reader estimates FPS from display intervals while driving. It flags incomplete sessions and separates time spent submitting commands from GPU work. For an unscored Quick Race with rivals, the reader shows your place and time when the finish crossing and final standings agree. A log that ends in sleep can still show a finish, but cannot confirm a clean exit.

**Recorder peak** shows how much of the 32 KiB log buffer the race used. If the reader reports dropped lines, treat that recording as incomplete. Earlier builds omit this measurement. Keep the output private.

### Test status

| Tested | Result |
| --- | --- |
| Builder | All 72 tests passed on Apple silicon with Python 3.11, 3.13 and 3.15, and on Linux x64 with Python 3.13. Windows x64 under Wine passed 68 tests and skipped four that require POSIX tools or symbolic links |
| Double-click launchers | The macOS `.command`, Windows `.cmd` under Wine and Linux `.desktop` via GIO opened the local builder from paths with spaces |
| Starter conversion | The macOS drag-and-drop build from a multi-track BIN set matched the ISO builds on Linux x64 and Windows x64 under Wine. All 637 asset checksums agreed across the three builds with the same time zone |
| Cancellation and retry | A test client cancelled an ISO transfer and retried it in the Linux x64 and Windows x64 launchers. Both produced a Starter `.3ds` and SD folder. All 637 asset checksums matched. The Windows test used three workers under Wine |
| Full conversion | 253 circuits, 642 garage variants and 628 event grids. All 639 asset checksums matched between the drag-and-drop and command-line builds on macOS. All 641 embedded files passed readback with both supported versions of makerom |
| [Time Attack](BUILDING.md#check-time-attack) | Day and night event data passed on all 253 Full and eight Starter routes. On both host profiles, a three-lap daytime run on St James 09 saved its best lap and mileage. Both values carried over into a night run after a restart |
| Standalone `.3ds` in Azahar | Full ran six-car Quick Races in all three cities and restored settings after restart. Starter completed a three-lap Time Attack on a fresh profile, saved the best lap and exited cleanly |
| SD folder in Azahar | Six-car midnight race in heavy rain on both hardware profiles. The original-model profile used two display refreshes per frame. Both report buttons wrote to the virtual SD card |
| Night lighting | In a six-car midnight race on Pacific 01, both Azahar profiles saved five reports and the road brightened at each level. No white rectangle appeared under the car in 32 stationary frames. A separate driving test on the host confirmed that shadows and tyre marks only darkened pixels and daytime images were unchanged |
| Host driving tests | Six-car starts passed on all 253 Full routes at night in heavy rain and all eight Starter routes by day. Both original and New profiles stayed within the modelled memory limits |
| Rival lighting | Across 36 paired six-car starts in nine districts, all 216 sampled frames matched pixel for pixel. The original profile eliminated the extra colour copies. The New profile made 83% fewer calls to copy those colours in the host test. |
| Menu transitions | The host reproduced a conflict when starting a race during a background read. After the fix, nine ThreadSanitizer runs passed across the New, original and fallback profiles. With card reads limited to 1.2 MB/s, both profiles stayed under 33 ms during rapid menu changes in the timed host test. Both also handled missing or damaged menu art. |
| Race recorder | With the writer paused during an 80-line burst, the previous build dropped 16 lines. The new build saved all 80. In a separate overflow test, the recorder marked the run incomplete and reported the loss. |
| Renderer comparison | A host test across all 253 circuits by day and night measured 59.8% fewer bytes submitted for cache flushing in the main and rear-view city index buffers. Drawn geometry matched. |

An earlier build was play-tested on a New 2DS XL. **Sustained 60 fps on New hardware, 30 fps on original hardware and the shadow fix on a physical console still need confirmation.** The public build uses the port’s menus. Multiplayer is unavailable. Matching the remaining single-player events and original menus is ongoing.

## Under the bonnet

MSR-3DS runs a native C implementation on the 3DS CPU and PICA200 GPU. The project uses “clean-room” to describe rebuilding the engine without the original development source. Research included disassembly, decompilation and behavioural tests of the retail executable. The same project handled research and implementation.

- The [city renderer](work/port/3ds/proto/source/render_city.c) uses visibility cells. A [worker thread](work/port/3ds/proto/source/render_worker.h) can prepare draws on New hardware.
- Follow a frame through the [race update](work/port/3ds/proto/source/race_tick.c), [vehicle simulation](work/port/3ds/proto/source/vehicle_sim.c) and [Kudos scoring](work/port/3ds/proto/source/kudos_style.c).
- The [archive writer](work/port/3ds/tools/vpak.py) stores repeated data once. The [file reader](work/port/3ds/proto/source/vfs.c) reads the pack from SD or the cartridge’s embedded filesystem.
- The [sound converter](builder/sound.py) prepares engine banks, city sounds and radio programming from the disc. A small [SH-4 interpreter](builder/audio/sh4_mini.py) runs selected routines during conversion on the computer. The 3DS uses a [native mixer](work/port/3ds/proto/source/audio_player.c).

[Build and verify the engine](BUILDING.md) · [Development branch](https://github.com/rzkowskii/MSR-3DS/tree/dev) · [Report an issue](https://github.com/rzkowskii/MSR-3DS/issues)

For an issue, include your system, disc revision, build type, route, time of day and the exact error. Leave out personal paths, disc files, converted assets, saves and full logs.

---

An independent homebrew project by [rzkowskii](https://github.com/rzkowskii). *Metropolis Street Racer*, its audiovisual material and the names and trademarks shown belong to their respective owners. This project has no affiliation with or endorsement from the original developers, publishers or platform holders. Supply your own game and keep the converted files private.
