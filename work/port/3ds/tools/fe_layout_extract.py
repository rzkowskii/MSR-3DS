"""Read menu geometry from the local disc using the SH-4 interpreter."""
import bisect
import hashlib
import os
import pathlib
import re
import struct
import sys
import zlib

HERE = pathlib.Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import frontend_dump as fd  # noqa: E402
import sh4_mini as sh       # noqa: E402

SHA = "7780f031bc7124dd68e2b411daf5e6fb636589ab4ea9b36427531d95517d9888"

# ---- engine addresses (MSR.BIN, base 0x8c010000) ----
ALLOC, MEMSET = 0x8C08430E, 0x8C099AFC
INIT_BUTTONS, INIT_DISPLAYS = 0x8C0845EC, 0x8C0857A4
INIT_BACKDROPS, INIT_FONTSLOTS = 0x8C05218C, 0x8C054D98
MAKE_FRAME = 0x8C01B424        # creates the displays every page shares
PAGE_RESET = 0x8C084998        # called by every page before it builds
ASSERT = 0x8C0110B4
FILE_LOAD, FILE_PATH, NET_CALL = 0x8C02DFD4, 0x8C02D700, 0x8C0EB298   # disc and network: stubbed
MUSIC = 0x8C06AB96             # title page starts the music: stubbed
TEXT = {0x8C091948: "left", 0x8C09178E: "right", 0x8C0916B4: "centre"}
SPRITE = (0x8C090CD0, 0x8C0909B6, 0x8C090B04, 0x8C090C68, 0x8C090E1C)
BACKDROP = 0x8C051AB8          # r4 = index into BACK_IMAGE.PAK names
BACKDROP_FADE = 0x8C051B16     # the same index in r4, faded in (the title picture, 0x8c05a2fa)
POLY = 0x8C0D3018              # polygon submit; text and sprites are hooked above it
HEAP, FONT_AT, SPRITE_AT = 0x8CC00000, 0x8CD00000, 0x8CD10000
HINTS_DRAW, HINTS_UPDATE = 0x8C054A58, 0x8C054690
CLOCKS_ON = 0x8C536B0C         # pages set it; the three city clocks draw only when it is non-zero
CLOCK_HANDS = 0x8C0591DA       # r4 = city, fr4/fr5 = centre
RAND, MODULO = 0x8C02FC08, 0x8C02FB40   # LCG (seed 0x8c114888) and the runtime's r1 % r0
# Boot (0x8c011fbe, 0x8c011fe2): the game reads its INI files, then resets the profile.
BOOT_LOAD, PROFILE_RESET = 0x8C014270, 0x8C018CE8
FILE_OPEN, FILE_SEEK, FILE_READ = 0x8C098202, 0x8C098216, 0x8C09821A
HEAP_INIT, HEAP_MALLOC = 0x8C084280, 0x8C0982C4   # the game's own two-ended heap and the malloc under it
DIVIDE = 0x8C0987D4            # the runtime's signed r1 / r0 (hooked at boot only, for speed)
BOOT_HEAP, BOOT_HEAP_END = 0x8CD40000, 0x8CE80000
# The reset asks the console's boot ROM for its sound setting (0x8c06bb4c); the answer is a console
# setting like the language, taken from the lane 1.4 state's console (game+0x178 = 1 there).
SOUND_SETTING, SOUND_ANSWER = 0x8C06BB4C, 1
SOUND_STORE = 0x8C06BB82       # writes that setting back to the console: stubbed
SCREEN_PLACE = 0x8C010080      # hands game+0x3294 (13) and +0x3298 (0) to the display library: stubbed
# Names are copied (0x8c084596) into a pool that fills downwards: 0x8c010ec4 reads its descriptor
# through STRING_POOL (+28 lowest address, +32 next free end). The pool is placed by this tool.
STRING_POOL, STRING_DESC, STRING_LOW, STRING_TOP = 0x8C152944, 0x8CE80000, 0x8CE80100, 0x8CF80000
GAME, GAME_END = 0x8C186044, 0x8C186044 + 0x333F + 1   # the profile block the reset clears
VERTS = 0x8C53FC88             # the 2D code's four 0x30-byte vertices
TRANSITIONS = {0x8C062E5A, 0x8C062F6C, 0x8C062EB2}   # wrappers: the real target is behind them
ACTIONS = {1: "up", 2: "down", 3: "left", 4: "right", 5: "select", 6: "toggle", 7: "back", 8: "info", 9: "extra"}
SLOT = {a: 0x5C + 0x30 * i for i, a in enumerate((1, 2, 3, 4, 5, 7, 6, 8, 9))}   # FUN_8c085084
ITEM_DRAWS = {0x8C06128E: "menu_item_left", 0x8C0611C4: "menu_item_centre", 0x8C0610AC: "sprite_item",
              0x8C06203C: "menu_item_sliding", 0x8C064018: "help_text", 0x8C0C8F50: "hidden"}
# The text state all three save states hold between frames; routines that set no alpha inherit it.
FRAME_STATE = {0x8C53FBCC: 0x00C0C0C0, 0x8C53FBD4: 0x3F333333, 0x8C53FBD8: 0x3F800000, 0x8C53FBDC: 0}
DRAWN_FRAMES = 90              # some fades (help box) count draws, not ticks
FRAME_NAMES = {b"BACKGROUND": "frame_background", b"ON SCREEN DIRS": "frame_hints", b"DISPLAY TOD": "frame_clocks"}
FRAME_DROPPED = {b"DISPLAY SAVE", b"LOADING"}      # warnings that depend on pads and memory cards

# Environment words the running game holds while a menu is up (read from the lane 1.4 states).
ENV = {0x8C1AC39C: 6,                                # language id: American
       0x8C1BB95C: 0x42700000, 0x8C1BB91C: 1, 0x8C1BB920: 6,    # 60.0 frames per second
       0x8C4B1DE4: 0x44200000, 0x8C4B1DE8: 0x43F00000,          # 640 x 480
       0x8C1857AC: 0xFFFFFFFF}                                  # no save loaded
SETS = {}                      # --set overrides, written after the boot
# Pages whose builder takes arguments: (entry actually called, r4..r7).
CALLS = {"car_options": (0x8C052700, [0, 0x8C0C74B8, 0x8C071944, 1]),        # as the call at 0x8c0c62c6
         "car_options_short": (0x8C052700, [0, 0x8C0C74B8, 0x8C0C6DE8, 0])}  # as 0x8c0c6e3c calls it

# The race's pause overlay is not a widget page: 0x8c083650 draws it when bit 0 of 0x8c53bc54 is set,
# for the menu in 0x8c53bc24 (0x8c08376a is its input side) with that menu's cursor at 0x8c53bc28.
PAUSE_DRAW, PAUSE_SHOWN, PAUSE_MENU, PAUSE_CURSOR = 0x8C083650, 0x8C53BC54, 0x8C53BC24, 0x8C53BC28
PAUSE = {"pause": 0, "pause_options": 1, "pause_camera": 2, "pause_sound": 3, "pause_stereo": 4,
         "pause_camera_adjust": 7, "pause_quit": 8, "pause_restart": 9, "pause_pad_removed": 10}
GAME_MODE, PAUSE_MODE = 0x8C186120, 3   # game+0xdc as the lane 1.4 challenge race states hold it

# ---- retail screen definitions ----
# (row, name, [(page id, entry address)], status, note)
SCREENS = [
    (1, "intro film and warning", [], "not extracted", "MOVIES/MSR.SFD playback and boot code; no page builder"),
    (2, "clock settings", [("clock", 0x8C05B360)], "partly", "time digits come from the console clock (zeroed here)"),
    (3, "time zone select", [("timezone", 0x8C05AC5C)], "partly", "the map is a backdrop name; the zone band on it is not captured"),
    (4, "splash and legal", [("splash_a", 0x8C05A01C), ("splash_b", 0x8C05A0A4), ("splash_c", 0x8C05A0EC),
                             ("splash_d", 0x8C05A128), ("splash_e", 0x8C0C5078)], "partly",
     "the pages are single full-screen pictures loaded from disc; the picture drawn is not identified"),
    (5, "title", [("title", 0x8C05A5BA)], "partly", "logo art is a disc picture, not in the draw list"),
    (6, "attract", [], "not extracted", "a demo race run by FUN_8c01b054's timer, not a widget page"),
    (7, "game mode select", [("mode_select", 0x8C05A7BC)], "extracted", ""),
    (8, "save select", [("save_select", 0x8C0B674E), ("save_select_multi", 0x8C0B5CA0)], "partly",
     "file summary, slot icons and dates need a memory card"),
    (9, "player details and keyboards", [("player_details", 0x8C0C10B0), ("name_first", 0x8C0C0EA8),
                                         ("name_nick", 0x8C0C0F78), ("name_last", 0x8C0C0FAE),
                                         ("numberplate", 0x8C053BE8)], "extracted", "names are profile data"),
    (10, "file save", [("file_save", 0x8C0703C0), ("saving", 0x8C06FA92)], "partly",
     "slot icons and the progress bar need a memory card"),
    (11, "home", [("home", 0x8C058920), ("home_info", 0x8C05880E)], "extracted",
     "the info page's counts are a new profile's"),
    (12, "your garage", [("garage", 0x8C056A50), ("garage_slot", 0x8C055A24), ("previous_cars", 0x8C056940)],
     "partly", "three empty slots as a new profile has them; filled slots, 3D car and clock-face art not captured"),
    (13, "showroom", [("showroom", 0x8C0C74B8)], "partly",
     "buttons, sprites and page tab; the carousel's 3D car and lettering are drawn from models"),
    (14, "exhibition / test drive / challenge", [("showroom_choice", 0x8C0C6EA2)], "extracted",
     "drawn over the 3D car, which is not in the draw list"),
    (15, "car options", [("car_options", 0x8C05437C), ("car_options_short", 0x8C05437C),
                         ("car_registration", 0x8C054028)], "partly",
     "3D car, paint swatch and car lettering not captured"),
    (16, "street racing welcome", [("welcome", 0x8C0AF918)], "extracted", "a message box over the Home page"),
    (17, "chapter select", [("chapters", 0x8C0AFCAC)], "partly", "not compared with a capture"),
    (18, "event select and joker", [("events", 0x8C06902C), ("race_setup_joker", 0x8C06581C)], "partly",
     "chapter 1 of a new profile; not compared with a capture"),
    (19, "time attack and quick race", [("time_attack_menu", 0x8C0C2334), ("quick_race_setup", 0x8C0C1BD0),
                                        ("city_select", 0x8C071A50), ("circuit_select", 0x8C07306C),
                                        ("circuit_pick_b", 0x8C071C98), ("circuit_pick_c", 0x8C071F2C)],
     "partly", "circuit maps not captured; not compared with a capture"),
    (20, "instructions and introduction", [("instructions", 0x8C067354), ("introduction", 0x8C0678A0),
                                           ("introduction_b", 0x8C01B8EE)], "partly",
     "the first challenge of a new profile; route map and car art not captured"),
    (21, "pause", [(n, PAUSE_DRAW) for n in PAUSE], "partly",
     "drawn for a challenge race with no race running: values, TV camera rows and track names need a live race"),
    (22, "shared page frame", [("frame", 0)], "partly",
     "hint strip, city clocks and slide-in extracted; the clock hands are a routine, not ops"),
    (23, "results", [("abandoned", 0x8C0C7E1E), ("ghost_finish", 0x8C0E48F8)], "partly",
     "finished single player results (FUN_8c0c80c0 panels) are not built by a page builder"),
    (24, "rewards", [("reward_a", 0x8C0C4654), ("reward_b", 0x8C0C476C)], "partly",
     "pop-ups are chosen by unlock flags; only what builds with no flag set is listed"),
    (25, "options", [("options", 0x8C0585B8)], "extracted", ""),
    (26, "settings", [("settings", 0x8C05F450), ("settings_game", 0x8C05E526), ("settings_audio", 0x8C05ED14),
                      ("settings_messages", 0x8C05ED28),
                      ("settings_ghost", 0x8C05EEDC), ("settings_controller", 0x8C05F098),
                      ("settings_centre_screen", 0x8C05CE08), ("music_list", 0x8C06A088),
                      ("radio", 0x8C06B2E8)], "partly", "slider and value drawings only as far as the text and quad ops show"),
    (27, "records", [("records", 0x8C06EB8C), ("records_time_attack", 0x8C06CA38),
                     ("records_kudos", 0x8C06DA44)], "partly",
     "a new profile's empty records; not compared with a capture"),
    (28, "demos", [("demos", 0x8C058E5C)], "partly", "entries from DEMOS.INI; not compared with a capture"),
    (29, "cheats", [("cheats", 0x8C05F960)], "partly", "only BACK exists with no cheat earned"),
    (30, "internet", [("internet", 0x8C0B252C), ("speed_challenge", 0x8C0B22D4), ("save_trial", 0x8C0B280A),
                      ("create_trial", 0x8C0B2EF0)], "partly", "network calls stubbed"),
    (31, "quit", [("quit_confirm", 0x8C057FE4)], "extracted", "a message box built by the Home QUIT button's own callback"),
    (32, "credits", [("credits", 0x8C0E21D6)], "partly", "only the opening; the scroll is animated"),
    (33, "multiplayer", [("mp_home", 0x8C0B7318), ("mp_options", 0x8C0B7764), ("mp_drivers", 0x8C0B8154),
                         ("mp_single_race", 0x8C0B8878), ("mp_series", 0x8C0B8C04), ("mp_rounds", 0x8C0BB21C),
                         ("mp_championship_intro", 0x8C0BB328), ("mp_series_drivers", 0x8C0BB7AA),
                         ("mp_race_setup", 0x8C0BCC2C), ("mp_race_again", 0x8C0BD854),
                         ("mp_team_stats", 0x8C0B87C0), ("mp_results", 0x8C0E7B44),
                         ("mp_standings_best_of", 0x8C0E8444), ("mp_standings_tour", 0x8C0E87B4),
                         ("mp_standings_knockout", 0x8C0E8BB8), ("mp_standings_stays_on", 0x8C0E8DA4),
                         ("mp_standings_championship", 0x8C0E9098), ("mp_series_result", 0x8C0EA554)],
     "partly", "no drivers set up, so team and score data are empty"),
]
# Page builders that belong to no row (boot checks, error and loading pages); kept for navigation names.
OTHER = {0x8C01B574: "demo_start", 0x8C01B8A4: "loading_a", 0x8C058DDE: "loading_b", 0x8C059594: "demo_return",
         0x8C059E94: "hz_test_a", 0x8C05CF70: "screen_blank", 0x8C05D398: "hz_confirm", 0x8C05D60C: "hz_message",
         0x8C05D7BE: "hz_test", 0x8C05DE16: "unknown_05de16", 0x8C062C9E: "message_box", 0x8C0C4B70: "after_reward", 0x8C05F2C4: "controller_pause",
         0x8C0602D4: "name_entry_d", 0x8C064F64: "unknown_064f64", 0x8C0664CC: "unknown_0664cc",
         0x8C066E94: "unknown_066e94",
         0x8C0B0630: "car_pick",
         0x8C0B1C58: "skip_page", 0x8C0B989C: "unknown_0b989c", 0x8C0B99CC: "unknown_0b99cc",
         0x8C0BE6EC: "unknown_0be6ec", 0x8C0C1FD6: "loading_c", 0x8C0C6C5A: "loading_d",
         0x8C0C7B30: "home_after_race", 0x8C0E4A4C: "home_after_mp", 0x8C0E5284: "unknown_0e5284",
         0x8C0E7D90: "unknown_0e7d90"}


def hx(a):
    return "0x%08x" % a


class Game:
    def __init__(self, files, boot_cache=None):
        files = pathlib.Path(files)
        self.files, self.boot_cache = files, boot_cache
        self.exe = (files / "MSR.BIN").read_bytes()
        if hashlib.sha256(self.exe).hexdigest() != SHA:
            raise SystemExit("unexpected MSR.BIN: this tool's addresses are for the USA Rev A executable")
        self.pak = fd.unpak((files / "FRONTEND" / "FRONTEND.PAK").read_bytes())[0]
        self.chunk = {c["tag"]: c for c in fd.chunks(self.pak) if c["tag"] != "STOP"}
        back = (files / "FRONTEND" / "BACK_IMAGE.PAK").read_bytes()
        back = fd.unpak(back)[0] if back[:4] == b"Pak\x1b" else back
        self.backdrops = [m.decode() for m in re.findall(rb"pic_[A-Za-z0-9_.]*", back)]
        ini = fd.unpak((files / "FRONTEND" / "LOCATIONS.INI").read_bytes())[0].decode("latin1")
        self.cities = []
        for block in ini.split("[CITY]")[1:]:
            block = block.split("[AREA")[0]
            self.cities.append({k: v.strip().strip('"') for k, v in re.findall(r"^(\w+)\s*=\s*(.*?)\r?$", block, re.M)})
        self.names = {}
        for _, _, pages, _, _ in SCREENS:
            for n, e in pages:
                if e:
                    self.names.setdefault(e, n)
        self.names.update(OTHER)
        self.entries = sorted(self.names)
        self.base = None

    def body(self, tag):
        c = self.chunk[tag]
        return self.pak[c["offset"] + 4:c["offset"] + c["size"]]

    def new_cpu(self, ram=None, heap=HEAP):
        """A machine with the frontend's pools, fonts and sprite table; optionally over a RAM image."""
        c = sh.Cpu(self.exe)
        if ram is not None:
            c.mem[:] = ram[:sh.SIZE]
        top = [heap]

        def alloc(c):
            c.r[0] = top[0]
            top[0] += (c.r[4] + 31) & ~31

        def memset(c):
            if c.r[6]:
                c.put(c.r[4], bytes([c.r[5] & 255]) * c.r[6])
            c.r[0] = c.r[4]

        def zero(c):
            c.r[0] = 0

        c.hooks.update({ALLOC: alloc, MEMSET: memset, ASSERT: zero, FILE_LOAD: zero,
                        FILE_PATH: zero, NET_CALL: zero, MUSIC: zero, BACKDROP: zero})
        c.call(INIT_BUTTONS, [100])
        c.call(INIT_DISPLAYS, [100])
        if ram is None:
            c.call(INIT_BACKDROPS, [1])
            c.call(INIT_FONTSLOTS, [1])
            c.put(FONT_AT, self.body("FONT"))
            c.put(SPRITE_AT, self.body("SPRS"))
            c.write(0x8C53FBF8, FONT_AT, 4)
            c.write(0x8C53FBFC, FONT_AT + 780, 4)
            c.write(0x8C53FAF4, SPRITE_AT, 4)
            c.write(0x8C53FAF8, self.chunk["SPRS"]["count"], 4)
            for a, v in ENV.items():
                c.write(a, v, 4)
        return c

    def boot(self, c):
        """Run the game's own boot on `c`: read the disc's INI files (0x8c014270), then reset the
        profile (0x8c018ce8). Takes minutes in the interpreter; --boot-cache keeps the result."""
        found = {p.relative_to(self.files).as_posix().lower(): p for p in self.files.rglob("*") if p.is_file()}
        handles, complaints = [], {}

        def file_open(c):
            name = c.cstr(c.r[4]).decode("latin1").lower()
            if name not in found:
                raise SystemExit("boot: the game asked for a file that is not there: %s" % name)
            data = found[name].read_bytes()
            data = fd.unpak(data)[0] if data[:4] == b"Pak\x1b" else data
            # CAR_CHALLENGES.INI ends inside a ';' comment; the game's comment skip (0x8c031268) looks
            # for a newline with no end test, so one is supplied. What the console finds there is unknown.
            handles.append([data if data.endswith(b"\n") else data + b"\n", 0])
            c.r[0] = len(handles)

        def file_seek(c):
            h = handles[c.r[4] - 1]
            h[1] = (0, h[1], len(h[0]))[c.r[6]] + sh.s32(c.r[5])
            c.r[0] = h[1] & 0xFFFFFFFF

        def file_read(c):
            h = handles[c.r[4] - 1]
            data = h[0][h[1]:h[1] + c.r[6]]
            c.put(c.r[5], data)
            h[1] += len(data)
            c.r[0] = len(data)

        def malloc(c):
            c.r[0] = BOOT_HEAP

        def divide(c):
            a, b = sh.s32(c.r[1]), sh.s32(c.r[0])
            if not b:
                return False
            q = abs(a) // abs(b)
            c.r[0] = c.r[1] = (q if (a < 0) == (b < 0) else -q) & 0xFFFFFFFF

        def complain(c):
            key = "%s (from %08x)" % (c.cstr(c.u32(c.r[15])).decode("latin1"), c.pr)
            complaints[key] = complaints.get(key, 0) + 1
            c.r[0] = 0

        plain = c.hooks
        c.hooks = dict(plain)
        del c.hooks[ALLOC]                          # the boot runs the game's own allocator
        c.hooks.update({FILE_OPEN: file_open, FILE_SEEK: file_seek, FILE_READ: file_read,
                        HEAP_MALLOC: malloc, DIVIDE: divide, ASSERT: complain})
        c.call(HEAP_INIT, [BOOT_HEAP_END - BOOT_HEAP])
        c.write(STRING_DESC + 28, STRING_LOW, 4)
        c.write(STRING_DESC + 32, STRING_TOP, 4)
        c.write(STRING_POOL, STRING_DESC, 4)
        cached = None
        if self.boot_cache and self.boot_cache.exists():
            data = zlib.decompress(self.boot_cache.read_bytes())
            cached = data[32:] if data[:32] == self.boot_key() else None
        if cached:
            c.mem[:] = cached
        else:
            c.call(BOOT_LOAD, budget=2_000_000_000)
            if self.boot_cache:                     # the load takes minutes; the reset does not
                self.boot_cache.parent.mkdir(parents=True, exist_ok=True)
                part = self.boot_cache.with_name("%s.%d.part" % (self.boot_cache.name, os.getpid()))
                part.write_bytes(zlib.compress(self.boot_key() + bytes(c.mem), 1))
                os.replace(part, self.boot_cache)   # checks running at the same time never read half a file
        c.hooks[SOUND_SETTING] = lambda c: c.r.__setitem__(0, SOUND_ANSWER)
        c.hooks[SOUND_STORE] = c.hooks[SCREEN_PLACE] = lambda c: None
        c.call(PROFILE_RESET, budget=200_000_000)
        c.hooks = plain
        for line, count in complaints.items():
            print("boot: the game complained %d time(s): %s" % (count, line))

    def boot_key(self):
        h = hashlib.sha256(b"boot-4" + self.exe + repr(sorted(ENV.items())).encode())
        for p in sorted(self.files.rglob("*.INI")):
            h.update(p.read_bytes())
        return h.digest()

    def machine(self):
        if self.base is None:
            c = self.new_cpu()
            self.boot(c)
            for a, v in SETS.items():
                c.write(a, v, 4)
            c.call(MAKE_FRAME)
            # 2: non-zero so that the clocks draw, and recognisable if a page builder leaves it alone.
            c.write(CLOCKS_ON, 2, 4)
            self.base = (bytes(c.mem), dict(c.hooks))
        c = sh.Cpu(b"")
        c.mem[:] = self.base[0]
        c.hooks = dict(self.base[1])
        return c

    def string(self, c, p):
        if not p:
            return None
        s = c.cstr(p)
        off = p - 0x8C010000
        static = 0 <= off < len(self.exe) and self.exe[off:off + len(s)] == s
        return {"addr": hx(p) if static else None, "text": s.decode("latin1")}

    def page_of(self, pc):
        i = bisect.bisect_right(self.entries, pc) - 1
        if i >= 0 and pc - self.entries[i] < 0xC00:
            return self.names[self.entries[i]]
        return "unlisted_" + hx(pc)


# ---------------------------------------------------------------- pool readers

def buttons(c, skip=()):
    n = sh.s16(c.u16(0x8C53C08C))
    node = c.u32(c.u32(0x8C53C09C) + 8) if n else 0
    out = []
    for _ in range(n):
        obj = c.u32(node)
        node = c.u32(node + 8)
        if obj not in skip and c.u32(obj + 4) != c.u32(obj + 8):    # +4 == +8: marked for removal
            out.append(obj)
    return out


def displays(c, skip=()):
    p = c.u32(c.u32(0x8C53C0BC) + 0xC4)
    out = []
    for _ in range(sh.s16(c.u16(0x8C53C0B0))):
        if p not in skip:
            out.append(p)
        p = c.u32(p + 0xC4)
    return out


def num(v):
    return int(v) if v == int(v) else round(v, 4)


def read_widgets(g, c, btns, disps):
    index = {b: i for i, b in enumerate(btns)}
    focus = c.u32(0x8C53C2A0)
    out_b, out_d = [], []
    for i, o in enumerate(btns):
        w = {"id": i, "x": num(c.flt(o + 0x34)), "y": num(c.flt(o + 0x38)), "string": g.string(c, c.u32(o + 0x40)),
             "enabled": bool(c.u32(o + 0x20)), "focused": o == focus, "nav": {}, "actions": {}}
        for a, off in SLOT.items():
            kind, neighbour, call, behind = (c.u32(o + off + k) for k in (0, 0x18, 0x1C, 0x20))
            if a <= 4:
                if neighbour in index:
                    w["nav"][ACTIONS[a]] = index[neighbour]
            elif kind or call:
                target = behind if call in TRANSITIONS else call
                if target:
                    w["actions"][ACTIONS[a]] = {"callback": hx(target), "hint": g.string(c, c.u32(o + off + 0x28))}
        out_b.append(w)
    for i, d in enumerate(disps):
        name = c.cstr(c.u32(d + 0xAC))
        draw = c.u32(d)
        w = {"id": i, "x": num(c.flt(d + 0x7C)), "y": num(c.flt(d + 0x80)), "name": g.string(c, c.u32(d + 0xAC)),
             "draw": hx(draw), "update": hx(c.u32(d + 4)), "button": index.get(c.u32(d + 0x74)),
             "role": FRAME_NAMES.get(name) or ITEM_DRAWS.get(draw, "custom"), "font": c.u32(d + 0x1C)}
        if draw == 0x8C064018:
            w["help"] = {"record": hx(c.u32(d + 0xBC)), "box": [num(c.flt(d + k)) for k in (0x7C, 0x80, 0x94, 0x98)]}
        out_d.append(w)
    return out_b, out_d


# ---------------------------------------------------------------- draw pass

def printf(c, sp):
    fmt = c.cstr(c.u32(sp)).decode("latin1")
    arg, out, last = sp + 4, "", 0
    for m in re.finditer(r"%([-+ #0-9.]*)[lh]?([diuxXcsf%])", fmt):
        out += fmt[last:m.start()]
        last = m.end()
        flags, t = m.groups()
        if t == "%":
            out += "%"
            continue
        v = c.u32(arg)
        arg += 4
        if t in "di":
            out += ("%" + flags + "d") % sh.s32(v)
        elif t in "uxX":
            out += ("%" + flags + t.replace("u", "d")) % v
        elif t == "c":
            out += chr(v & 255)
        elif t == "s":
            out += ("%" + flags + "s") % c.cstr(v).decode("latin1")
        else:                                           # SHC passes a double, high word first
            lo = c.u32(arg)
            arg += 4
            out += ("%" + flags + "f") % struct.unpack("<d", struct.pack("<II", lo, v))[0]
    return out + fmt[last:]


def draw_hooks(g, c, ops, cur):
    moduli = []
    rand_pending = [False]

    def add(op, **kw):
        ops.append(dict(op=op, widget=cur[0], **kw))

    def rand(c):                                          # the draw pass runs with rand() = 0
        rand_pending[0] = True
        c.r[0] = 0

    def modulo(c):
        if rand_pending[0]:
            moduli.append(sh.s32(c.r[0]))
            rand_pending[0] = False
        return False

    def text(align):
        def hook(c):
            fmt = g.string(c, c.u32(c.r[15])) or {"addr": None, "text": ""}
            kw = dict(x=sh.s32(c.r[4]), y=sh.s32(c.r[5]), align=align,
                      font=(c.u32(0x8C53FBFC) - c.u32(0x8C53FBF8)) // 780,
                      rgb=c.bytes_at(0x8C53FBCC, 3).hex(), alpha=num(c.flt(0x8C53FBD4)),
                      depth=num(c.flt(0x8C53FBD8)), text=printf(c, c.r[15]), string=fmt["addr"])
            if "%" in fmt["text"]:
                kw["format"] = fmt["text"]
            if c.u8(0x8C53FBDC):                          # one-shot shadow request
                kw["shadow"] = [sh.s32(c.u32(0x8C53FBEC)), sh.s32(c.u32(0x8C53FBF0)), num(c.flt(0x8C53FBF4))]
                c.write(0x8C53FBDC, 0, 1)
            if c.u8(0x8C53FBDD):                          # glyph vertices go through the mapper
                c.write(0x8C53FBDD, 0, 1)                 # one-shot: cleared by 0x8c091bf6 at 0x8c091d5e
                if len(moduli) >= 2:                      # rand() = 0, so dst - src is the offset
                    kw["stretch"] = {"x": [moduli[-2], num(c.flt(0x8C53FB9C) - c.flt(0x8C53FB8C))],
                                     "y": [moduli[-1], num(c.flt(0x8C53FBA0) - c.flt(0x8C53FB90))]}
                else:                                     # set without rand(): record the rectangles
                    kw["stretch"] = {"mapper": hx(c.u32(0x8C53FBA4)),
                                     "src": [num(c.flt(0x8C53FB84 + 4 * k)) for k in range(4)],
                                     "dst": [num(c.flt(0x8C53FB94 + 4 * k)) for k in range(4)]}
            del moduli[:]
            add("text", **kw)
        return hook

    def sprite(entry):
        def hook(c):
            kw = dict(id=sh.s32(c.r[4]), x=sh.s32(c.r[5]), y=sh.s32(c.r[6]), via=hx(entry),
                      rgb=c.bytes_at(0x8C53FBA8, 3).hex(), alpha=num(c.flt(0x8C53FBAC)),
                      depth=num(c.flt(0x8C53FBB0)))
            if entry == 0x8C090CD0:
                kw["w"], kw["h"] = sh.s32(c.r[7]), sh.s32(c.u32(c.r[15]))
            add("sprite", **kw)
        return hook

    def poly(c):
        base = VERTS if VERTS <= c.r[4] <= VERTS + 0x90 else c.r[4]
        v = [[c.flt(base + 0x30 * i + 4 * k) for k in range(8)] for i in range(4)]
        xs, ys = [p[0] for p in v], [p[1] for p in v]
        add("quad", box=[num(min(xs)), num(min(ys)), num(max(xs) - min(xs)), num(max(ys) - min(ys))],
            depth=num(v[0][2]), rgb=[num(v[0][3]), num(v[0][4]), num(v[0][5])], a=num(v[0][7]), via=hx(c.pr))

    def backdrop(c):
        i = sh.s32(c.r[4])
        add("backdrop", id=i, name=g.backdrops[i] if 0 <= i < len(g.backdrops) else None)
        c.r[0] = 0

    def hands(c):
        add("clock_hands", city=sh.s32(c.r[4]), x=num(sh.f32(c.fr[4])), y=num(sh.f32(c.fr[5])))

    for a, align in TEXT.items():
        c.hooks[a] = text(align)
    for a in SPRITE:
        c.hooks[a] = sprite(a)
    c.hooks[POLY] = poly
    c.hooks[BACKDROP] = backdrop
    c.hooks[BACKDROP_FADE] = backdrop
    c.hooks[CLOCK_HANDS] = hands
    c.hooks[RAND] = rand
    c.hooks[MODULO] = modulo


def update_all(c, disps, tick, dead, errors):
    c.write(0x8C545614, tick, 4)
    for d in disps:
        c.write(d + 0x18, int(c.u32(d + 0x74) == c.u32(0x8C53C2A0)), 4)
        u = c.u32(d + 4)
        if u and (d, u) not in dead:
            try:
                c.call(u, [d], budget=100000)
            except sh.Sh4Error as e:
                dead.add((d, u))
                errors.append({"routine": hx(u), "error": str(e)})


def draw_frame(c, disps, cur, errors, dead):
    for a, v in FRAME_STATE.items():
        c.write(a, v, 4)
    for i, d in enumerate(disps):
        cur[0] = i
        if (d, "draw") in dead:
            continue
        try:
            c.call(c.u32(d), [d], budget=300000)
        except sh.Sh4Error as e:
            dead.add((d, "draw"))
            errors.append({"routine": hx(c.u32(d)), "error": str(e)})


def settle_and_draw(g, c, disps, frames=130):
    """Run the displays' own updates and draws, as FUN_8c085a44 / FUN_8c085ab0 do, and
    return what the last frame's draws asked for."""
    errors, dead = [], set()
    tick = c.u32(0x8C545614)
    ops, cur = [], [0]
    plain = dict(c.hooks)
    draw_hooks(g, c, ops, cur)
    drawing = c.hooks
    for f in range(frames):
        c.hooks = plain
        update_all(c, disps, tick + f + 1, dead, errors)
        if f >= frames - DRAWN_FRAMES:
            c.hooks = drawing
            del ops[:]
            draw_frame(c, disps, cur, errors, dead)
    c.hooks = plain
    return ops, errors


def hint_cycle(g, c, disps, limit=1500):
    """Run only the hint strip, tick by tick, until its first hint comes round again.
    Returns [{sprite, text, first_tick, ticks}]: what it shows, and for how long."""
    strip = [d for d in disps if c.u32(d) == HINTS_DRAW and c.u32(d + 4) == HINTS_UPDATE]
    if not strip:
        return []
    ops, cur, errors, dead = [], [0], [], set()
    plain = dict(c.hooks)
    drawing = dict(c.hooks)
    c.hooks = drawing
    draw_hooks(g, c, ops, cur)
    tick, shown, last = c.u32(0x8C545614), [], None
    for f in range(limit):
        c.hooks = plain
        update_all(c, strip, tick + f + 1, dead, errors)
        c.hooks = drawing
        del ops[:]
        draw_frame(c, strip, cur, errors, dead)
        now = (next((o["id"] for o in ops if o["op"] == "sprite"), None),
               next((o["text"] for o in ops if o["op"] == "text"), None))
        if now != (None, None):
            if now != last:
                if shown and now == (shown[0]["sprite"], shown[0]["text"]):
                    break
                shown.append({"sprite": now[0], "text": now[1], "first_tick": f, "ticks": 0})
            shown[-1]["ticks"] += 1
        last = now
    c.hooks = plain
    return shown


def slide_in(g):
    """x of every menu item of the Home page on each tick after the page is built."""
    c = g.machine()
    c.call(0x8C058920, [0, 0, 0, 0])
    disps = settled_displays(c)
    items = [d for d in disps if c.u32(d + 4) == 0x8C0612D8]
    tick, track = c.u32(0x8C545614), [[num(c.flt(d + 0x7C))] for d in items]
    for f in range(80):
        update_all(c, disps, tick + f + 1, set(), [])
        for t, d in zip(track, items):
            t.append(num(c.flt(d + 0x7C)))
    out = []
    for t, d in zip(track, items):
        start = next(i for i, x in enumerate(t) if x != t[0]) - 1
        end = t.index(t[-1])
        out.append({"y": num(c.flt(d + 0x80)), "from_x": t[0], "to_x": t[-1], "first_tick": start + 1,
                    "ticks": end - start, "steps": [t[i] - t[i + 1] for i in range(start, end)]})
    return out


def settled_displays(c):
    return [d for d in displays(c) if c.cstr(c.u32(d + 0xAC)) not in FRAME_DROPPED]


# ---------------------------------------------------------------- one page

def build(g, c, entry, name=None):
    if entry:
        target, args = CALLS.get(name, (entry, [0, 0, 0, 0]))
        c.call(target, args)
