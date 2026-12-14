<p align="center">
  <img src="media/msr.png" width="132" alt="MSR skyline badge">
</p>

<h1 align="center">Metropolis Street Racer · 3DS</h1>

<p align="center">
  <strong>London. San Francisco. Tokyo. In your pocket.</strong><br>
  A native racing engine for the New Nintendo 3DS family, built in C for the PICA200.
</p>

<p align="center">
  <a href="https://github.com/rzkowskii/MSR-3DS/archive/refs/heads/dev.zip"><strong>Download the dev builder</strong></a> ·
  <a href="#build-your-copy">Get on the grid</a> ·
  <a href="https://raw.githubusercontent.com/rzkowskii/MSR-3DS/main/media/quick-race.mp4">Watch all three cities</a> ·
  <a href="#under-the-bonnet">Explore the engine</a>
</p>

<p align="center">
  <a href="https://raw.githubusercontent.com/rzkowskii/MSR-3DS/main/media/quick-race.mp4"><img src="media/quick-race.gif" width="800" alt="A Barchetta racing through Shinjuku by day on the 3DS top screen"></a><br>
  <em>Quick Race · Shinjuku · Midday · Three rivals</em>
</p>

Bring the Astra over the crest on Buchanan North and watch the street drop away beneath you. The 3DS is drawing the city, running the vehicle simulation, placing the other cars and keeping score. The Dreamcast disc supplies the world. The handheld runs the race.

**MSR-3DS** is a playable, unofficial homebrew port of Bizarre Creations’ *Metropolis Street Racer*. The full builder reads **253 circuit entries across nine districts** from your copy of the game. Try the four-circuit Starter build first, or go straight for the full catalogue.

## Race day

<p align="center">
  <img src="media/pacific-heights.png" width="32%" alt="An Astra Sport climbing through Pacific Heights">
  <img src="media/westminster.png" width="32%" alt="An MX-5 crossing Lambeth Bridge in London">
  <img src="media/shinjuku.png" width="32%" alt="A yellow Barchetta following three opponents through Shinjuku">
</p>

**[Three cities in 23.5 seconds](https://raw.githubusercontent.com/rzkowskii/MSR-3DS/main/media/quick-race.mp4)** · **[Watch the 24-second San Francisco run](https://raw.githubusercontent.com/rzkowskii/MSR-3DS/main/media/pacific.mp4)**

The first MP4 cuts between Buchanan North, Lambeth Bridge East and Eki Nishi-Guchi Kita. The second stays with the Astra in San Francisco. Both are silent top-screen recordings from Azahar at twice the native pixel size. The 1215r3 hardware build ran normal Quick Races with the built-in test driver steering, clear midday weather and three opponents. The public build adds the new launcher icon and loads radio tables from your local disc conversion.

## Build your copy

You need a homebrew-enabled **New 3DS, New 3DS XL or New 2DS XL**, an SD card reader, and a dump of **Metropolis Street Racer, Dreamcast USA Rev A**. The reference handheld is a New 2DS XL.

The download includes the native `.3dsx` engine and a local conversion tool. You supply the disc. No files are sent to a server. You do not need a 3DS development kit to play.

### 1. Prepare the disc and computer

- **GDI or CUE** · Keep the descriptor and its tracks together. Select the descriptor or the separate high-density Track 3 data file.
- **BIN or ISO** · Select Track 3 as a raw 2352-byte Mode 1 image or a cooked 2048-byte ISO. A renamed archive, a low-density track, a different pressing or a modified game will fail validation.
- **Physical GD-ROM** · Start with a dump of your disc made using compatible hardware. The builder takes a local file and cannot read a physical disc directly.
- **Computer** · Use Python 3.11+ and a C11 compiler available as `cc`. On macOS, install Python and the Xcode Command Line Tools. On Linux, install Python and your distribution’s C build tools. The Linux file picker uses Tk. The command line works without Tk.
- **Windows** · Use the Linux commands in WSL with Python and a C compiler installed there. Extract the project and build on the Linux filesystem. A disc on the C drive can be selected via `/mnt/c/…`.

[Download the dev ZIP](https://github.com/rzkowskii/MSR-3DS/archive/refs/heads/dev.zip) and extract it. Choose an empty destination on your computer. Allow room for the temporary conversion files.

| Build | What you get | Suggested free workspace |
| --- | --- | ---: |
| **Starter** | Pacific 01 and 07, St James 27 and Asakusa 11, with 69 garage variants | 5 GB |
| **Full** | All 253 circuit entries and 642 garage variants | 40 GB |

Both modes include day and night scenery. A garage variant is a car, roof and paint combination. The Starter pack takes about 710 MB on disk. Allow at least 1 GB free on the SD card for Starter or 4 GB for Full.

### 2. Pick a file and build

**macOS** · Open `Build MSR.command`. Choose your image, pick **Starter** or **Full**, then choose the destination. If Finder blocks the launcher, open Terminal in the extracted project folder and run `python3 build.py`.

**Linux** · Run `python3 build.py` to open the file picker. On either platform you can also type `python3 build.py ` in a terminal, drag your image into the window to insert its path, and press Return.

<details>
<summary>Command line and disc verification</summary>

From the extracted project directory, substitute your image path. Quote paths containing spaces.

```sh
python3 -I -B build.py "/path/to/disc.gdi" --check
python3 -I -B build.py "/path/to/track 03.iso" --output "$HOME/Games" --mode starter
python3 -I -B build.py "/path/to/disc.gdi" --output "$HOME/Games/Full" --mode full --jobs 4
```

`--check` extracts and checks all 777 files in temporary storage. It skips conversion. Builds verify them automatically. Two conversion workers are used by default. Use `--jobs 1` if memory is tight.

</details>

Leave the window open until you see **Ready**. The tool checks the archive before publishing the finished folder and refuses to overwrite an existing `MSR-3DS` directory.

### 3. Copy to the SD card

1. Power the console off. Put its SD card into your computer and back up any existing `/3ds/msr3ds/` folder, including `save/`.
2. Open **MSR-3DS → 3ds** in your chosen output folder. Copy the **whole `msr3ds` folder** into `/3ds/` at the root of the card. Keep the other homebrew apps there. Use a fresh folder for this build.
3. Check the layout below. The executable, icon and data must be alongside each other.
4. Eject the card safely, reinsert it and open **Homebrew Launcher → Metropolis Street Racer 3DS**.

```text
SD/
└── 3ds/
    └── msr3ds/
        ├── msr3ds.3dsx
        ├── msr3ds.smdh
        ├── manifest.txt
        ├── msr.vpak
        ├── audio/
        ├── radio/
        └── … keep everything else here too
```

The `.3dsx` is the Homebrew Launcher application. It needs its local files beside it. No CIA installation or cartridge image is required.

### 4. Recreate the San Francisco run

Press **START**, open **Single Player**, choose a profile and select a car in **Your Garage**. Open **Quick Race** and choose **San Francisco → Pacific → Buchanan North (01)**. Set **Midday**, **Clear**, **3 laps** and **3 opponents**. Choose **Start Race**.

Follow the pack on the lower screen, check the standings or tap to change cameras. The shots below show the San Francisco setup and a race in Tokyo.
<p align="center">
  <img src="media/race-setup.png" width="48%" alt="Quick Race setup showing Midday and Clear">
  <img src="media/dashboard.png" width="48%" alt="The two screens during a race in Shinjuku with a live course map and standings">
</p>

| Control | Default action |
| --- | --- |
| Circle Pad | Steer |
| ZR or A | Accelerate |
| ZL or B | Brake |
| X / Y | Change camera / handbrake |
| C Stick | Look around |
| START | Pause and see the active layout |

If the game is quiet, check the in-game **Sound** setting. If it cannot find a circuit, check the folder layout and whether the circuit is included in your build.

## Under the bonnet

The project uses a **clean-room engine approach**. Its C implementation runs directly on the 3DS. Development included studying the retail executable through disassembly, decompilation and behavioural tests. The term describes rebuilding the engine without the original development source. It does not imply that the implementation team was isolated from reverse engineering.

- **The city fits the handheld.** The [renderer](work/port/3ds/proto/source/render_city.c) uses spatial cells and visibility data to decide what to draw. On New 3DS a [worker thread](work/port/3ds/proto/source/render_worker.h) can prepare draws while the main thread handles the GPU.
- **The feel lives in the simulation.** Follow a frame through the [race update](work/port/3ds/proto/source/race_tick.c), [vehicle simulation](work/port/3ds/proto/source/vehicle_sim.c) and [Kudos style scoring](work/port/3ds/proto/source/kudos_style.c).
- **Cities share storage.** The [VPAK writer](work/port/3ds/tools/vpak.py) stores repeated chunks once. The [3DS reader](work/port/3ds/proto/source/vfs.h) groups consecutive SD reads and keeps a 16 KiB index lookup table in memory.
- **The radio comes from your disc.** The [sound converter](builder/sound.py) builds seven engine banks, city emitters and nine radio station layouts. A small [SH-4 interpreter](builder/audio/sh4_mini.py) evaluates selected routines on the computer during conversion. The console plays the result through the [native mixer](work/port/3ds/proto/source/audio_player.c).

### Development status

**14 December 2026 · Development build** — The Full conversion produced 253 circuits and 642 garage variants. The new [Time Attack check](BUILDING.md#check-time-attack) verified matching three-lap events in all 253 day and night pairs. The four Starter circuits passed too. A Quick Race in Shinjuku with three rivals ran in Azahar.

On a New 2DS XL, the earlier 1215r3 build loaded five rivals on Pacific 01, saved successfully and resumed twice after sleep. Both races ended early. Performance was mostly around 30 fps in that session. The current build with the new launcher icon still needs a full race on hardware.

The public builder uses the port’s menus while the original front-end layouts are being refined. Event coverage and performance testing are ongoing. Original-model 3DS performance is unverified.

[Developer build and verification notes](BUILDING.md) · [Report an issue](https://github.com/rzkowskii/MSR-3DS/issues)

When reporting problems, include your platform, disc revision, build mode, route and the exact error. Keep disc images, generated game files, personal paths and saves out of issue reports.

---

An independent homebrew project by [rzkowskii](https://github.com/rzkowskii). *Metropolis Street Racer*, its audiovisual material and the names and trademarks shown belong to their respective owners. This project has no affiliation with or endorsement from the original developers, publishers or platform holders. Supply your own game and keep the converted pack private.
