"""Assemble and validate the menu screen layout and art."""
import math
import pathlib
import struct
import sys
import zlib

sys.dont_write_bytecode = True
HERE = pathlib.Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import fe_art_pack as art          # noqa: E402
import fe_layout_extract as fx     # noqa: E402
import sh4_mini as sh              # noqa: E402

VERSION = 2

# One line per page the game draws with the renderer: id: (builder, pokes for the build whose buttons
# are enabled, pokes for the build whose buttons are disabled). A poke is a game word written before
# the builder runs, so that the builder itself chooses the help text of that state.
PAGES = {
    "title": (0x8C05A5BA, {}, {}),
    "mode_select": (0x8C05A7BC, {}, {}),
    # game+0x3e0 (garage slot, -1 = no car), the slot's "taken" word at game+0x3f0 (0x8c058848 drops
    # an empty slot) and its car number at game+0x3f4 (0x8c056f8c): FUN_8c058920 greys the racing
    # buttons without a car and picks their help text.
    "home": (0x8C058920, {0x8C186424: 0, 0x8C186434: 1, 0x8C186438: 0}, {}),
    # the same builder with the profile bound to a file (0x8c1857ac != -1): it adds the SAVE GAME button only
    # while the word is -1, so a loaded or saved profile has 7 rows
    "home_saved": (0x8C058920, {0x8C186424: 0, 0x8C186434: 1, 0x8C186438: 0, 0x8C1857AC: 0}, {0x8C1857AC: 0}),
    "quit_confirm": (0x8C057FE4, {}, {}),
    "welcome": (0x8C0AF918, {}, {}),
    "options": (0x8C0585B8, {}, {}),
}

# pages whose buttons are never drawn greyed (the one button of a page that only says WELCOME, whose hints
# vanish with it): only the enabled build is made
ALWAYS_ENABLED = {"welcome"}

# draw routines of the displays that need their own handling
DRAW_HINTS, DRAW_CLOCKS, DRAW_BIG_CLOCK = 0x8C054A58, 0x8C057238, 0x8C01B344
DRAW_PRESS, DRAW_LEGAL, UPDATE_PRESS = 0x8C05A264, 0x8C05A33C, 0x8C05A1EC
DRAW_TITLE_PICTURE = 0x8C05A2FA
# 0x8c051d44: a backdrop is drawn with vertex colour 0xc0c0c0; the page style (set by 0x8c051ab8)
# multiplies its alpha by the word at 0x8c1125b0, the title picture's style (0x8c051b16) by 1.
BACKDROP_RGB, BACKDROP_ALPHA = 0xC0C0C0, 0x8C1125B0
CLOCK_HANDS = fx.CLOCK_HANDS
BIG_CLOCK_ON, CLOCKS_ON = 0x8C536B08, fx.CLOCKS_ON
TIME_WORDS = 0x8C4B1B28            # hour, minute, second of the console clock
HOME_GMT = 0x8C1A4110              # the player's time zone
CITY_RECORDS = fx.GAME + 0x1275C   # three 0x54-byte LOCATIONS.INI [CITY] records
LEGAL_TEXT, LEGAL_AT = 0x8C112B3C, 0x8C112B4C

# roles (OP.role)
ROLE_PAGE, ROLE_ITEM, ROLE_HELP, ROLE_HINT_BOX, ROLE_HINT_ICON, ROLE_HINT_TEXT, ROLE_PRESS = range(7)
ROLE_CELL, ROLE_KUDOS = 7, 8       # a button drawn in place (no slide); the file panel's Kudos pair
ROLE_ENTRY_TEXT, ROLE_ENTRY_LINE, ROLE_ENTRY_CURSOR, ROLE_BOX = 9, 10, 11, 12   # typed name; growing box
# conditions (OP.cond): an op is drawn only while the game says its condition holds
COND_ALWAYS, COND_FILE, COND_NO_FILE = 0, 1, 2
FE_FOCUSED = 1
# kinds (OP.type)
OP_TEXT, OP_SPRITE, OP_QUAD = 1, 2, 3
ALIGN = {"left": 0, "right": 1, "centre": 2}
STRETCH_NONE, STRETCH_RAND, STRETCH_RECT, STRETCH_REUSE = range(4)
ANCHOR_LEFT, ANCHOR_CENTRE, ANCHOR_RIGHT = range(3)
BOTTOM_ITEM_AREA = 212             # bottom screen rows the buttons may use; the hint strip is below
NONE = 0xFF

OP = struct.Struct("<8BH4hIfbbBB8hI")            # 48 bytes
PAGE = struct.Struct("<24sIHHHBBbbhhhHIH")       # 52 bytes
BUTTON = struct.Struct("<6h")
HINT = struct.Struct("<HHIHH")
HEADER = struct.Struct("<4sHHHHIII")


class Fail(Exception):
    pass


def need(cond, msg):
    if not cond:
        raise Fail(msg)


class Strings:
    def __init__(self):
        self.data, self.at = bytearray(b"\0"), {b"": 0}

    def add(self, text):
        b = text.encode("latin1") if isinstance(text, str) else bytes(text)
        if b not in self.at:
            self.at[b] = len(self.data)
            self.data += b + b"\0"
        return self.at[b]


def fonts_of(g):
    body = g.body("FONT")
    out = []
    for i in range(g.chunk["FONT"]["count"]):
        r = body[i * 780:(i + 1) * 780]
        out.append((r[:128], r[128:256], struct.unpack_from("<h", r, 0x300)[0]))
    return out


def measure(font, text):
    cmap, width, _ = font
    return sum(width[cmap[ord("i") if c == " " else ord(c)]] for c in text if 0 < ord(c) < 128)


def op_box(g, fonts, op, sprites):
    """x0, y0, x1, y1 of an op in the 640 x 480 canvas, without stretch or shadow."""
    if op["op"] == "quad":
        x, y, w, h = op["box"]
        return x, y, x + w, y + h
    if op["op"] == "sprite":
        s = sprites[op["id"]]
        return op["x"], op["y"], op["x"] + op.get("w", s[0]), op["y"] + op.get("h", s[1])
    w = measure(fonts[op["font"]], op["text"])
    x = op["x"] - (w if op["align"] == "right" else w // 2 if op["align"] == "centre" else 0)
    return x, op["y"], x + w, op["y"] + fonts[op["font"]][2]


def union(boxes):
    return (min(b[0] for b in boxes), min(b[1] for b in boxes), max(b[2] for b in boxes), max(b[3] for b in boxes))


def anchor_of(box):
    """Top screen rule: a widget wholly in the left half keeps its distance to the left edge, one that
    starts right of x 400 to the right edge, everything else to the centre."""
    if box[2] <= 320:
        return ANCHOR_LEFT
    return ANCHOR_RIGHT if box[0] >= 400 else ANCHOR_CENTRE


def run_page(g, name, enabled, focus):
    """Build the page, set every button's enabled word, focus one button, settle and draw."""
    entry, pokes_on, pokes_off = PAGES[name]
    c = g.machine()
    for a, v in (pokes_on if enabled else pokes_off).items():
        c.write(a, v, 4)
    c.write(BIG_CLOCK_ON, 2, 4)
    c.write(CLOCKS_ON, 2, 4)
    fx.build(g, c, entry, name)
    flags = []
    for a in (CLOCKS_ON, BIG_CLOCK_ON):
        v = c.u32(a)
        flags.append(-1 if v == 2 else int(bool(v)))
        c.write(a, 1 if v == 2 else v, 4)
    btns, disps = fx.buttons(c), fx.settled_displays(c)
    if focus is None:
        focus = next((i for i, b in enumerate(btns) if b == c.u32(0x8C53C2A0)), 0)
    for b in btns:
        c.write(b + 0x20, 1 if enabled else 0, 4)
    if btns:
        c.write(0x8C53C2A0, btns[focus], 4)
    built = bytes(c.mem)
    widgets, _ = fx.read_widgets(g, c, btns, [])
    draws = [c.u32(d) for d in disps]
    owner = [btns.index(c.u32(d + 0x74)) if c.u32(d + 0x74) in btns else None for d in disps]
    roles = [fx.ITEM_DRAWS.get(c.u32(d)) for d in disps]
    ops, errors = fx.settle_and_draw(g, c, disps, frames=max(130, 6 * len(btns) + 60))
    need(not errors, "%s: draw routine errors %s" % (name, errors[:2]))
    for i, d in enumerate(disps):
        if draws[i] == DRAW_PRESS:                 # it blinks: draw it once in its visible half
            seen, cur = [], [i]
            plain = dict(c.hooks)
            fx.draw_hooks(g, c, seen, cur)
            c.write(d + 0xB4, 1, 4)
            c.call(DRAW_PRESS, [d])
            c.hooks = plain
            ops = [o for o in ops if o["widget"] != i] + seen
    # the help display's draw routine is read after settling (the settled routine, as on screen)
    c.mem[:] = built
    hints = fx.hint_cycle(g, c, disps)
    return {"ops": ops, "buttons": widgets, "draws": draws, "owner": owner, "roles": roles, "hints": hints,
            "clocks": flags[0], "big": flags[1], "focus": focus}


def classify(run, i, op):
    """role, button of an op of widget i."""
    draw, b = run["draws"][i], run["owner"][i]
    if draw == DRAW_HINTS:
        return {"quad": ROLE_HINT_BOX, "sprite": ROLE_HINT_ICON, "text": ROLE_HINT_TEXT}[op["op"]], None
    if draw == DRAW_PRESS:
        return ROLE_PRESS, None
    if run["roles"][i] == "help_text":
        return ROLE_HELP, b
    if b is not None and op["op"] == "text" and run["buttons"][b]["string"] \
            and op["text"] == run["buttons"][b]["string"]["text"]:
        return ROLE_ITEM, b
    return ROLE_PAGE, None


def stretch_of(op, previous):
    s = op.get("stretch")
    if not s:
        return STRETCH_NONE, [0] * 8
    if "x" in s:
        return STRETCH_RAND, [s["x"][0], round(s["x"][1]), s["y"][0], round(s["y"][1]), 0, 0, 0, 0]
    if previous and previous.get("stretch", {}).get("x") is not None and previous.get("widget") == op.get("widget"):
        return STRETCH_REUSE, [0] * 8
    need(s["mapper"] in ("0x8c061032", "0x8c060fe2", "0x8c064d1a"), "unported glyph mapper %s" % s["mapper"])
    return STRETCH_RECT, [round(v * 2) for v in s["src"] + s["dst"]]   # half pixels


def pack_op(strings, op, role, button, state, anchor, previous, cond=0):
    kind = {"text": OP_TEXT, "sprite": OP_SPRITE, "quad": OP_QUAD}[op["op"]]
    flags = 0
    font = ident = text = 0
    x = y = w = h = sdx = sdy = salpha = 0
    stretch, st = STRETCH_NONE, [0] * 8
    if kind == OP_TEXT:
        x, y, font = op["x"], op["y"], op["font"]
        flags = ALIGN[op["align"]]
        rgb = int(op["rgb"], 16)
        alpha = op["alpha"]
        text = strings.add(op["text"])
        if "shadow" in op:
            sdx, sdy, salpha = op["shadow"][0], op["shadow"][1], round(255 * min(1.0, op["shadow"][2]))
            flags |= 4
        stretch, st = stretch_of(op, previous)
    elif kind == OP_SPRITE:
        x, y, ident = op["x"], op["y"], op["id"]
        w, h = op.get("w", 0), op.get("h", 0)
        rgb = int(op["rgb"], 16)
        alpha = op["alpha"]
    else:
        x, y, w, h = (round(v) for v in op["box"])
        rgb = sum(int(v) << s for v, s in zip(op["rgb"], (16, 8, 0)))
        # Page tab and hint boxes carry vertex alpha 0 but are on screen. In the lane 1.4 captures
        # (r05/h, r05/l) they come out at half their colour: measured, not read from the code.
        alpha = op["a"] / 255.0 if op["a"] else 0.5
    if "box_line" in op:                           # ROLE_BOX: grows with this line
        text = strings.add(op["box_line"])
        st = [op["box_width"], op["box_font"]] + [0] * 6
    if "entry_max" in op:
        st = [op["entry_max"]] + [0] * 7
    if "centre" in op:                             # ROLE_KUDOS: placed around this x at run time
        st = [op["centre"]] + [0] * 7
    rgba = rgb << 8 | max(0, min(255, round(alpha * 255)))
    return (op["depth"], OP.pack(kind, flags, font, anchor, role, NONE if button is None else button, state,
                                 stretch, ident, x, y, w, h, rgba, op["depth"], sdx, sdy, salpha, cond, *st, text))


def static_key(op):
    return tuple(sorted((k, repr(v)) for k, v in op.items() if k not in ("widget", "stretch")))


def touch_boxes(fonts, widgets, dx, dy):
    """One row high box per button on the bottom screen; buttons side by side split the width."""
    buttons = []
    pos = [(b["x"], b["y"]) for b in widgets]
    rows = sorted({p[1] for p in pos})
    pitch = min([b - a for a, b in zip(rows, rows[1:])] or [48])
    for x, y in pos:
        same = sorted(px for px, py in pos if py == y)
        k = same.index(x)
        left = 0 if k == 0 else (same[k - 1] + x) // 2 + dx
        right = 320 if k == len(same) - 1 else (x + same[k + 1]) // 2 + dx
        top = y + dy + fonts[1][2] // 2 - pitch // 2
        buttons.append((x, y, left, max(0, top), right - left, pitch))
    return buttons


def pack_page(g, fonts, sprites, strings, name, out):
    base = run_page(g, name, True, None)
    n = len(base["buttons"])
    runs = {(e, f): run_page(g, name, e, f) for e in ((True,) if name in ALWAYS_ENABLED else (True, False))
            for f in range(max(1, n))}
    entries, statics, backdrop, tint = [], None, -1, 0
    item_boxes = []
    for (enabled, focus), run in sorted(runs.items()):
        mine = []
        previous = None
        for op in run["ops"]:
            i = op["widget"]
            if run["draws"][i] in (DRAW_CLOCKS, DRAW_BIG_CLOCK, DRAW_LEGAL):
                previous = op
                continue
            if op["op"] == "backdrop":
                backdrop = op["id"]
                strength = 1.0 if run["draws"][i] == DRAW_TITLE_PICTURE else \
                    sh.f32(struct.unpack_from("<I", g.exe, BACKDROP_ALPHA - 0x8C010000)[0])
                tint = BACKDROP_RGB << 8 | round(255 * strength)
                continue
            if op["op"] == "clock_hands":
                continue
            role, b = classify(run, i, op)
            if role == ROLE_ITEM:
                state = (1 if b == focus else 0) | (2 if enabled else 0)
                item_boxes.append(op_box(g, fonts, op, sprites))
                key = (role, b, state)
            elif role == ROLE_HELP:
                state = 1 | (2 if enabled else 0)
                key = (role, b, state)
            else:
                state, key = 0, None
            if key is None:
                mine.append(op)
                previous = op
                continue
            entries.append((key, op, previous, i))
            previous = op
        # the hint's icon and words follow the focus (the strip is drawn live from the hint list)
        sig = [static_key(o) for o in mine if classify(run, o["widget"], o)[0] not in (ROLE_HINT_ICON, ROLE_HINT_TEXT)]
        if statics is None:
            statics = (sig, mine, run)
        else:
            need(sig == statics[0], "%s: a part outside the buttons changes with focus %d enabled %d"
                 % (name, focus, enabled))
    # one copy of every button group: each (button, state) appears in several runs
    groups = {}
    for key, op, previous, i in entries:
        g_ = groups.setdefault(key, {"seen": [], "ops": []})
        k = static_key(op) + (repr(op.get("stretch", {}).get("x")), repr(op.get("stretch", {}).get("y")))
        if k not in g_["seen"]:
            g_["seen"].append(k)
            g_["ops"].append((op, previous, i))
    srun = statics[2]
    widget_box = {}
    for op in statics[1]:
        widget_box.setdefault(op["widget"], []).append(op_box(g, fonts, op, sprites))
    for (role, b, _), grp in groups.items():
        for op, _, i in grp["ops"]:
            widget_box.setdefault(("help" if role == ROLE_HELP else "item",), []).append(op_box(g, fonts, op, sprites))
    ops = []
    previous = None
    for op in statics[1]:
        role, _ = classify(srun, op["widget"], op)
        ops.append(pack_op(strings, op, role, None, 0, anchor_of(union(widget_box[op["widget"]])), previous))
        previous = op
    for (role, b, state), grp in sorted(groups.items()):
        anchor = anchor_of(union(widget_box[("help" if role == ROLE_HELP else "item",)]))
        for op, previous, _ in grp["ops"]:
            ops.append(pack_op(strings, op, role, b, state, anchor, previous))
    ops.sort(key=lambda e: -e[0])                 # farthest first; stable within one depth

    # bottom screen: the buttons at 1:1, centred in the rows above the hint strip
    buttons, dx, dy = [], 0, 0
    if item_boxes:
        x0, y0, x1, y1 = union(item_boxes)
        dx, dy = round(160 - (x0 + x1) / 2), round((BOTTOM_ITEM_AREA - (y1 - y0)) / 2 - y0)
        need(x1 - x0 <= 320 and y1 - y0 <= BOTTOM_ITEM_AREA, "%s: buttons do not fit the bottom screen" % name)
        buttons = touch_boxes(fonts, base["buttons"], dx, dy)
    hints = [(h["sprite"], h["ticks"], strings.add(h["text"]), f, 0)
             for f in range(max(1, n)) for h in runs[(True, f)]["hints"]]
    out.append({"name": name, "ops": [e[1] for e in ops], "buttons": buttons, "hints": hints,
                "clocks": base["clocks"], "big": base["big"], "backdrop": backdrop, "tint": tint, "dx": dx, "dy": dy,
                "focus": base["focus"] if n else 0})
    print("fe_pack: page %-14s ops %3d buttons %d hints %d backdrop %d clocks %d big %d"
          % (name, len(ops), len(buttons), len(hints), backdrop, base["clocks"], base["big"]), flush=True)


# ---------------------------------------------------------------- pages with live content
#
# Pages whose content the original reads from the memory card or the profile. The builder and the
# draw routines are run on a made-up card entry and profile holding recognisable values, and those
# values are replaced by tokens (\x01 + a letter) that the game fills in. Nothing else is invented:
# positions, colours and the words around a token are the original's.

CARD_LIST = 0x8CF10000             # free RAM for the card directory the pages read (pointer 0x8c1857f0)
CARD_POINTER, CARD_MAGIC = 0x8C1857F0, 0x8C1AC2BC
CARD_SCAN, CARD_PRESENT = 0x8C01A800, 0x8C01ACD8
SELECTED_FILE, FIRST_FILE = 0x8C11704C, 0x8C117050
SCREEN_W, SCREEN_H = 0x8C4B1D9C, 0x8C4B1DA0       # 640 x 480 in the lane 1.4 states
FOCUS = 0x8C53C2A0
DRAW_FILE_CELL, DRAW_FILE_PANEL = 0x8C0B5A2C, 0x8C0B3DB0
PANEL_DATE = (11, 28, 2031, 13, 47)                # month, day, year, hour, minute of the made-up file
KUDOS_SPRITE, KUDOS_GAP, KUDOS_FONT = 76, 38, 6


def poke(c, address, data):
    for i, v in enumerate(data):
        c.write(address + i, v, 1)


def card(c, has_file, kudos=0.0, date=PANEL_DATE):
    """The one-entry card directory (0xc8 bytes an entry; the entry's bytes 0x28.. are the save's
    own summary, so +0x50 first name, +0x5c last, +0x68 nickname, +0x74 garage, +0xb4 Kudos)."""
    c.write(CARD_POINTER, CARD_LIST, 4)
    for k in range(0, 0x1900, 4):
        c.write(CARD_LIST + k, 0, 4)
    c.write(SCREEN_W, 640, 4)
    c.write(SCREEN_H, 480, 4)
    if not has_file:
        return
    for k, v in ((0x34, 1), (0x38, 68), (0x3C, 1), (0x40, 0), (0x44, c.u32(CARD_MAGIC))):
        c.write(CARD_LIST + k, v, 4)
    poke(c, CARD_LIST + 0x12, b"MSRSINGL.SAV\0")
    month, day, year, hour, minute = date
    c.write(CARD_LIST + 0x48, year, 2)
    for k, v in ((0x4A, month), (0x4B, day), (0x4C, hour), (0x4D, minute)):
        c.write(CARD_LIST + k, v, 1)
    poke(c, CARD_LIST + 0x50, b"~F~\0")
    poke(c, CARD_LIST + 0x5C, b"~L~\0")
    poke(c, CARD_LIST + 0x68, b"~N~\0")
    for i in range(6):
        c.write(CARD_LIST + 0x74 + 4 * i, 0, 4)                 # every slot used
    c.write(CARD_LIST + 0xB4, struct.unpack("<I", struct.pack("<f", kudos))[0], 4)


def run_save_select(g, has_file, enabled, focus, kudos=0.0, date=PANEL_DATE):
    c = g.machine()
    c.write(BIG_CLOCK_ON, 2, 4)
    c.write(CLOCKS_ON, 2, 4)
    card(c, has_file, kudos, date)
    c.hooks[CARD_SCAN] = lambda c: None                          # there is no card to scan
    c.call(0x8C0B674E, [0, 0, 0, 0])
    entry_focus = fx.buttons(c).index(c.u32(FOCUS)) if c.u32(FOCUS) in fx.buttons(c) else 0
    return finish_run(g, c, enabled, entry_focus if focus is None else focus,
                      lambda c, f: (c.write(SELECTED_FILE, f if f == 0 and has_file else 0xFFFFFFFF, 4),
                                    c.write(FIRST_FILE, 0, 4),
                                    c.hooks.__setitem__(CARD_PRESENT, lambda c: c.r.__setitem__(0, 1))))


def finish_run(g, c, enabled, focus, before_draw=None):
    """The second half of run_page, for a page already built in c."""
    flags = []
    for a in (CLOCKS_ON, BIG_CLOCK_ON):
        v = c.u32(a)
        flags.append(-1 if v == 2 else int(bool(v)))
        c.write(a, 1 if v == 2 else v, 4)
    btns, disps = fx.buttons(c), fx.settled_displays(c)
    for b in btns:
        c.write(b + 0x20, 1 if enabled else 0, 4)
    c.write(FOCUS, btns[focus], 4)
    built = bytes(c.mem)
    widgets, _ = fx.read_widgets(g, c, btns, [])
    draws = [c.u32(d) for d in disps]
    owner = [btns.index(c.u32(d + 0x74)) if c.u32(d + 0x74) in btns else None for d in disps]
    roles = [fx.ITEM_DRAWS.get(c.u32(d)) for d in disps]
    if before_draw:
        before_draw(c, focus)
    ops, errors = fx.settle_and_draw(g, c, disps, frames=max(130, 6 * len(btns) + 60))
    need(not errors, "draw routine errors %s" % errors[:2])
    c.mem[:] = built
    hints = fx.hint_cycle(g, c, disps)
    return {"ops": ops, "buttons": widgets, "draws": draws, "owner": owner, "roles": roles, "hints": hints,
            "clocks": flags[0], "big": flags[1], "focus": focus}


def panel_date_text():
    month, day, year, hour, minute = PANEL_DATE
    return "%d/%d/%d" % (month, day, year), "%d:%02d%s" % ((hour % 12) or 12, minute, "pm" if hour >= 12 else "am")


def save_select_tag(run, op, role, button):
    """role, button, cond override and the op with its values turned into tokens; None drops it."""
    draw = run["draws"][op["widget"]]
    if draw == DRAW_FILE_CELL:
        return ROLE_CELL, run["owner"][op["widget"]], None, op
    if draw != DRAW_FILE_PANEL:
        return role, button, None, op
    # Left out, they belong to the Dreamcast's memory card: the device picture and its socket name
    # below the panel, the refresh rate and the size in blocks.
    if op["op"] == "sprite" and op["id"] in (66, 67):
        return None
    if op["op"] == "quad" and op["box"][1] >= 346 and op["box"][0] < 320:
        return None
    if op["op"] == "text" and (op["y"] >= 346 or op["text"] == "60Hz" or op["text"].endswith(" Blocks")):
        return None
    if op["op"] == "sprite" and 70 <= op["id"] <= 75:
        return None          # the garage cars' wordmarks (a texture loaded per car): not wired, left out
    if op["op"] == "sprite" and op["id"] == KUDOS_SPRITE:
        return ROLE_KUDOS, button, None, dict(op, centre=run["kudos_centre"], x=0)
    if op["op"] == "text" and op["font"] == KUDOS_FONT:
        return ROLE_KUDOS, button, None, dict(op, text="\x01K", centre=run["kudos_centre"], x=KUDOS_GAP)
    if op["op"] == "text":
        date, clock = panel_date_text()
        text = op["text"].replace("~F~", "\x01F").replace("~N~", "\x01N").replace("~L~", "\x01L")
        text = text.replace(date, "\x01m/\x01d/\x01y").replace(clock, "\x01h:\x01n\x01p")
        return role, button, None, dict(op, text=text)
    return role, button, None, op


def kudos_centre(g, fonts):
    """The panel's K sprite and number are centred together: measured at three values."""
    found = []
    for kudos in (0.0, 48.3, 12345.6):
        run = run_save_select(g, True, True, 0, kudos=kudos)
        sprite = next(o for o in run["ops"] if o["op"] == "sprite" and o.get("id") == KUDOS_SPRITE)
        text = next(o for o in run["ops"] if o["op"] == "text" and o["font"] == KUDOS_FONT)
        need(text["text"] == "%.1f" % kudos, "panel Kudos reads %r for %.1f" % (text["text"], kudos))
        need(text["x"] - sprite["x"] == KUDOS_GAP, "panel Kudos gap is %d" % (text["x"] - sprite["x"]))
        found.append(sprite["x"] + (KUDOS_GAP + measure(fonts[KUDOS_FONT], text["text"])) // 2)
    need(max(found) - min(found) <= 1, "panel Kudos is not centred on one x: %s" % found)
    morning = run_save_select(g, True, True, 0, date=(1, 2, 2003, 9, 5))
    need(any(o["op"] == "text" and o["text"].endswith("1/2/2003  at  9:05am") for o in morning["ops"]),
         "the panel's morning time is not as the game formats it")
    print("fe_pack: file panel Kudos centred on x %s, date formats as ported" % found)
    return found[0]


def kept(run_of, keep):
    """Only these buttons of the page exist in the port; the others' help goes with them."""
    def run(cond, enabled, focus):
        r = run_of(cond, enabled, None if focus is None else keep[focus])
        dropped = [i for i, b in enumerate(r["owner"]) if b is not None and b not in keep and r["roles"][i] == "help_text"]
        r["ops"] = [o for o in r["ops"] if o["widget"] not in dropped]
        r["owner"] = [keep.index(b) if b in keep else None for b in r["owner"]]
        r["buttons"] = [r["buttons"][k] for k in keep]
        r["hints"] = r["hints"]
        r["focus"] = keep.index(r["focus"]) if r["focus"] in keep else 0
        return r
    return run


def pack_live_page(g, fonts, sprites, strings, name, variants, run_of, tag, out):
    """A page built once per variant (cond -> run(enabled, focus)), per enabled state and focus. An op
    in every run is part of the page; one in every run of one variant carries that condition; one that
    only some focus shows carries the focus."""
    base = {cond: run_of(cond, True, None) for cond in variants}
    first = base[variants[0]]
    n = len(first["buttons"])
    runs = {(v, e, f): run_of(v, e, f) for v in variants for e in (True, False) for f in range(n)}
    where, sample, order = {}, {}, []
    item_boxes = []
    for rk, run in sorted(runs.items()):
        previous, counts = None, {}
        for op in run["ops"]:
            i = op["widget"]
            if run["draws"][i] in (DRAW_CLOCKS, DRAW_BIG_CLOCK) or op["op"] in ("backdrop", "clock_hands"):
                previous = op
                continue
            role, b = classify(run, i, op)
            if role in (ROLE_HINT_ICON, ROLE_HINT_TEXT):
                previous = op
                continue
            tagged = tag(run, op, role, b)
            if tagged is None:
                previous = op
                continue
            role, b, cond, op2 = tagged
            key = (role, b if role in (ROLE_ITEM, ROLE_HELP, ROLE_CELL) else None, cond,
                   tuple(sorted((k, repr(v)) for k, v in op2.items() if k not in ("widget", "stretch"))),
                   repr(op2.get("stretch", {}).get("x")), repr(op2.get("stretch", {}).get("y")))
            counts[key] = counts.get(key, 0) + 1
            key += (counts[key],)
            where.setdefault(key, set()).add(rk)
            if key not in sample:
                sample[key] = (op2, previous, i)
                order.append(key)
            if role in (ROLE_ITEM, ROLE_CELL):
                item_boxes.append(op_box(g, fonts, op, sprites))
            previous = op
    backdrop = next((o for o in first["ops"] if o["op"] == "backdrop"), None)
    strength = sh.f32(struct.unpack_from("<I", g.exe, BACKDROP_ALPHA - 0x8C010000)[0])
    every = set(runs)
    emitted = []                                   # (key of order, role, button, state, cond)
    for key in order:
        role, b, cond = key[0], key[1], key[2]
        seen = where[key]
        if role in (ROLE_ITEM, ROLE_CELL, ROLE_HELP):
            states = {}
            for v, e, f in seen:
                state = (1 if f == b else 0) | (2 if e else 0)
                if role != ROLE_HELP or f == b:
                    states.setdefault(state, set()).add(v)
            for state, vs in sorted(states.items()):
                for v in ([COND_ALWAYS] if vs == set(variants) else sorted(vs)):
                    emitted.append((key, role, b, state, v if cond is None else cond))
            continue
        if seen == every:
            emitted.append((key, role, None, 0, cond or COND_ALWAYS))
            continue
        vs = {v for v, _, _ in seen}
        if seen == {r for r in every if r[0] in vs}:
            for v in sorted(vs):
                emitted.append((key, role, None, 0, v if cond is None else cond))
            continue
        focuses = {f for _, _, f in seen}
        need(seen == {r for r in every if r[0] in vs and r[2] in focuses},
             "%s: an op depends on more than the variant and the focus: %r" % (name, sample[key][0]))
        for v in sorted(vs):
            for f in sorted(focuses):
                emitted.append((key, role, f, FE_FOCUSED, v if cond is None else cond))
    boxes = {}
    for key, role, b, state, cond in emitted:
        boxes.setdefault((role, sample[key][2]), []).append(op_box(g, fonts, sample[key][0], sprites)
                                                             if role != ROLE_KUDOS else (0, 0, 320, 0))
    group = {}
    for (role, i), bs in boxes.items():
        group.setdefault(role if role in (ROLE_ITEM, ROLE_CELL, ROLE_HELP) else (role, i), []).extend(bs)
    ops = []
    for key, role, b, state, cond in emitted:
        op, previous, i = sample[key]
        anchor = anchor_of(union(group[role if role in (ROLE_ITEM, ROLE_CELL, ROLE_HELP) else (role, i)]))
        box = op_box(g, fonts, op, sprites)
        if role == ROLE_PAGE and b is not None or role == ROLE_KUDOS:
            anchor = ANCHOR_LEFT
        elif role == ROLE_PAGE and box[3] <= 80 and box[2] <= 320:     # the page tab, whatever else its widget draws
            anchor = ANCHOR_LEFT
        ops.append(pack_op(strings, op, role, b, state, anchor, previous, cond))
    ops.sort(key=lambda e: -e[0])
    dx = dy = 0
    buttons = []
    if item_boxes:
        x0, y0, x1, y1 = union(item_boxes)
        dx, dy = round(160 - (x0 + x1) / 2), round((BOTTOM_ITEM_AREA - (y1 - y0)) / 2 - y0)
        need(x1 - x0 <= 320 and y1 - y0 <= BOTTOM_ITEM_AREA, "%s: buttons do not fit the bottom screen (%d x %d)"
             % (name, x1 - x0, y1 - y0))
        buttons = touch_boxes(fonts, first["buttons"], dx, dy)
    hints = [(h["sprite"], h["ticks"], strings.add(h["text"]), f, 0)
             for f in range(n) for h in runs[(variants[0], True, f)]["hints"]]
    out.append({"name": name, "ops": [e[1] for e in ops], "buttons": buttons, "hints": hints,
                "clocks": first["clocks"], "big": first["big"], "backdrop": backdrop["id"] if backdrop else -1,
                "tint": BACKDROP_RGB << 8 | round(255 * strength) if backdrop else 0, "dx": dx, "dy": dy,
                "focus": first["focus"] if buttons else 0})
    print("fe_pack: page %-14s ops %3d buttons %d hints %d" % (name, len(ops), len(buttons), len(hints)), flush=True)


def pack_save_select(g, fonts, sprites, strings, out):
    centre = kudos_centre(g, fonts)

    def run_of(cond, enabled, focus):
        run = run_save_select(g, cond == COND_FILE, enabled, focus)
        run["kudos_centre"] = centre
        return run

    pack_live_page(g, fonts, sprites, strings, "save_select", [COND_FILE, COND_NO_FILE], run_of, save_select_tag, out)


# ---------------------------------------------------------------- player details, keyboard, boxes, file save

PROFILE = 0x8C186044
NAMES_AT = 0x8C54FB30              # points at profile+0x3b4: +3 first, +0xf last, +0x1b nickname
NAME_DEFAULTS = (0x8C1AC280, 0x8C1AC298, 0x8C1AC28C)      # first, nickname, last: restored by END
KEY_CURSOR, KEY_LENGTH, KEY_BUFFER = 0x8C54FAF4, 0x8C54FAF8, 0x8C54FB00
DRAW_KEYS, DRAW_ENTRY, DRAW_BOX = 0x8C0C029E, 0x8C0BFE28, 0x8C0B67BA
KEYS, KEY_COLS, ENTRY_MAX = 66, 11, 11


def player(c, first=b"~F~", nick=b"~N~", last=b"~L~"):
    c.write(NAMES_AT, PROFILE + 0x3B4, 4)
    c.write(SCREEN_W, 640, 4)
    c.write(SCREEN_H, 480, 4)
    poke(c, PROFILE + 0x3B7, first + b"\0")
    poke(c, PROFILE + 0x3C3, last + b"\0")
    poke(c, PROFILE + 0x3CF, nick + b"\0")


def run_built(g, build_it, enabled, focus):
    c = g.machine()
    c.write(BIG_CLOCK_ON, 2, 4)
    c.write(CLOCKS_ON, 2, 4)
    build_it(c)
    btns = fx.buttons(c)
    if focus is None:
        focus = btns.index(c.u32(FOCUS)) if c.u32(FOCUS) in btns else 0
    return finish_run(g, c, enabled, focus)


def tokens(op):
    if op["op"] != "text":
        return op
    return dict(op, text=op["text"].replace("~F~", "\x01F").replace("~N~", "\x01N").replace("~L~", "\x01L"))


def plain_tag(run, op, role, button):
    return role, button, None, tokens(op)


def pack_details(g, fonts, sprites, strings, out):
    def build_it(c):
        player(c)
        c.call(0x8C0C10B0, [0, 0, 0, 0])

    pack_live_page(g, fonts, sprites, strings, "player_details", [COND_ALWAYS],
                   lambda cond, e, f: run_built(g, build_it, e, f), plain_tag, out)


def known_as(g, nick):
    def build_it(c):
        player(c, nick=nick)
        c.call(0x8C0C0FF2, [0, 0, 0, 0])
    return build_it


def pack_boxes(g, fonts, sprites, strings, out):
    short = run_built(g, known_as(g, b"~N~"), True, None)
    wide = run_built(g, known_as(g, b"WWWWWWWWWWW"), True, None)
    line = next(o for o in short["ops"] if o["op"] == "text" and "~N~" in o["text"])
    quads = lambda r: [o["box"] for o in r["ops"] if o["op"] == "quad" and r["draws"][o["widget"]] == DRAW_BOX]
    # Yes and No set the box's least width; past it the box is the line and 13 pixels (read from its output).
    width = max(q[2] for q in quads(short)) - 13
    need(measure(fonts[line["font"]], line["text"]) <= width, "the packed box is already grown")
    grow = max(0, measure(fonts[line["font"]], line["text"].replace("~N~", "WWWWWWWWWWW")) - width) // 2
    worst = 0
    for a, b in zip(quads(short), quads(wide)):
        x, w = a[0], a[2]
        if x < 320 < x + w:
            x, w = x - grow, w + 2 * grow
        else:
            x += -grow if x < 320 else grow
        worst = max(worst, abs(x - b[0]), abs(w - b[2]))
    need(len(quads(short)) == len(quads(wide)) > 0 and worst <= 1, "the box does not grow as ported (%d px)" % worst)
    print("fe_pack: message box grows with the name as the original's (worst %d px)" % worst)

    def known_tag(run, op, role, button):
        if op["op"] == "quad" and run["draws"][op["widget"]] == DRAW_BOX:
            return ROLE_BOX, None, None, dict(op, box_line=tokens(line)["text"], box_width=width, box_font=line["font"])
        return role, button, None, tokens(op)

    def overwrite(c):
        c.write(CARD_LIST + 0x4C, 1, 4)              # the chosen device already holds the file
        c.call(0x8C06FDFA, [CARD_LIST, 0, 0, 0])

    for name, build_it, tag in (("known_as", known_as(g, b"~N~"), known_tag),
                                ("no_save", lambda c: c.call(0x8C06FD18, [0, 0, 0, 0]), plain_tag),
                                ("overwrite", overwrite, plain_tag),
                                ("saving", lambda c: c.call(0x8C06FA92, [0, 0x8C058920, 0, 0]), plain_tag)):
        run_of = lambda cond, e, f, b=build_it: run_built(g, b, e, f)
        if name == "saving":                          # its one widget is not a button the player sees
            def run_of(cond, e, f, b=build_it):
                return run_built(g, b, e, f)
        pack_live_page(g, fonts, sprites, strings, name, [COND_ALWAYS], run_of, tag, out)


def file_tag(run, op, role, button):
    if op["op"] == "sprite" and op["id"] in (66, 67) and run["draws"][op["widget"]] != DRAW_HINTS:
        return None                                   # the controllers and memory cards
    return role, button, None, op


def pack_file_save(g, fonts, sprites, strings, out):
    for name, entry, args, keep in (("file_save_home", 0x8C05F440, [0, 0, 0, 0], [8, 9, 10]),
                                    ("file_save_new", 0x8C0C0A90, [0, 0, 0, 0], [8, 9, 10, 11])):
        def build_it(c, entry=entry):
            c.write(0x8C188F24, 0, 4)                 # single player
            c.write(SCREEN_W, 640, 4)
            c.write(SCREEN_H, 480, 4)
            c.call(entry, args)

        pack_live_page(g, fonts, sprites, strings, name, [COND_ALWAYS],
                       kept(lambda cond, e, f, b=build_it: run_built(g, b, e, f), keep), file_tag, out)
        words = [strings_at(strings, OP.unpack(o)[-1]) for o in out[-1]["ops"] if OP.unpack(o)[4] == ROLE_ITEM]
        need(("PROCEED WITHOUT SAVE" in words) == (name == "file_save_new"), "%s buttons: %s" % (name, sorted(set(words))))


def strings_at(strings, at):
    return bytes(strings.data[at:strings.data.index(0, at)]).decode("latin1")


def entry_ops(g, c, display, typed):
    """What the keyboard's entry display draws for a typed string."""
    poke(c, KEY_BUFFER, typed.encode("latin1") + b"\0" * (32 - len(typed)))
    c.write(KEY_LENGTH, len(typed), 4)
    ops, cur, errors, dead = [], [0], [], set()
    plain = dict(c.hooks)
    fx.draw_hooks(g, c, ops, cur)
    fx.draw_frame(c, [display], cur, errors, dead)
    c.hooks = plain
    need(not errors, "entry display: %s" % errors[:1])
    return ops


def ported_entry(fonts, font, typed):
    """menus_fe_draw.c drawEntry: text x, line rectangles (x, w), cursor x."""
    n, width = len(typed), measure(fonts[font], typed)
    start = 320 - int((width + (ENTRY_MAX - n) * 20) / 2)
    x, w = start + 2, width - 3
    if w < 0:
        x, w = x + w, -w
    lines = [(x, w)] + [(start + width + 2 + 20 * (i - n), 17) for i in range(n, ENTRY_MAX)]
    return start, lines, (start + width + 2 if n < ENTRY_MAX else None)


def pack_keyboard(g, fonts, sprites, strings, name, entry, out):
    c = g.machine()
    c.write(BIG_CLOCK_ON, 2, 4)
    c.write(CLOCKS_ON, 2, 4)
    player(c, b"", b"", b"")
    c.call(entry, [0, 0, 0, 0])
    run = finish_run(g, c, True, 0)
    disps = fx.settled_displays(c)
    fx.settle_and_draw(g, c, disps)
    keys = next(d for d in disps if c.u32(d) == DRAW_KEYS)
    typing = next(d for d in disps if c.u32(d) == DRAW_ENTRY)

    def grid(cursor):
        c.write(KEY_CURSOR, cursor, 4)
        ops, cur, errors, dead = [], [0], [], set()
        plain = dict(c.hooks)
        fx.draw_hooks(g, c, ops, cur)
        fx.draw_frame(c, [keys], cur, errors, dead)
        c.hooks = plain
        need(not errors, "keyboard display: %s" % errors[:1])
        cells = []
        for o in ops:
            if o["op"] != "text" or o["y"] < 150:
                continue
            if not cells or (cells[-1][0]["text"], cells[-1][0]["x"], cells[-1][0]["y"]) != (o["text"], o["x"], o["y"]):
                cells.append([])
            cells[-1].append(o)
        need(len(cells) == KEYS, "%s: %d keys drawn" % (name, len(cells)))
        return cells

    focused = [grid(i)[i] for i in range(KEYS)]
    last, first = grid(KEYS - 1), grid(0)
    unfocused = last[:-1] + [first[-1]]
    need([u[0]["text"] for u in unfocused[:3]] == ["A", "B", "C"] and unfocused[-1][0]["text"] == "END",
         "%s: key order" % name)

    # the entry line: the port's arithmetic against the original's display
    probe = entry_ops(g, c, typing, "abc")
    text = next(o for o in probe if o["op"] == "text")
    quads = [o for o in probe if o["op"] == "quad"]
    line, cursor = quads[-1], quads[0]
    line = next(q for q in quads if q["box"][3] == 4)
    cursor = next(q for q in quads if q["box"][3] == 3)
    for typed in ("", "a", "abc", "Hello World", "WWWWWWWWWWW", "iiiii"):
        ops = entry_ops(g, c, typing, typed)
        start, lines, mark = ported_entry(fonts, text["font"], typed)
        got_text = next((o for o in ops if o["op"] == "text"), None)
        if typed:
            need(got_text and abs(got_text["x"] - start) <= 1, "entry %r: text at %s, ported %d" % (typed, got_text, start))
        got = [(q["box"][0], q["box"][2]) for q in ops if q["op"] == "quad" and q["box"][3] == 4]
        need(len(got) == len(lines) and all(abs(a - x) <= 1 and abs(b - w) <= 1 for (a, b), (x, w) in zip(got, lines)),
             "entry %r: lines %s, ported %s" % (typed, got, lines))
        marks = [q["box"][0] for q in ops if q["op"] == "quad" and q["box"][3] == 3]
        need((not marks) == (mark is None) and (mark is None or abs(marks[0] - mark) <= 1),
             "entry %r: cursor %s, ported %s" % (typed, marks, mark))
    print("fe_pack: %s entry line equals the original at 6 strings" % name)

    ops = []
    for o in run["ops"]:
        i = o["widget"]
        if run["draws"][i] in (DRAW_CLOCKS, DRAW_BIG_CLOCK, DRAW_ENTRY) or o["op"] in ("backdrop", "clock_hands"):
            continue
        if run["draws"][i] == DRAW_KEYS and o["op"] == "text" and o["y"] >= 150:
            continue
        role, _ = classify(run, i, o)
        if role in (ROLE_HINT_ICON, ROLE_HINT_TEXT):
            continue
        ops.append(pack_op(strings, o, role, None, 0, anchor_of(op_box(g, fonts, o, sprites)), None))
    cell_boxes = []
    for i in range(KEYS):
        for state, group in ((2, unfocused[i]), (3, focused[i])):
            previous = None
            for o in group:
                ops.append(pack_op(strings, o, ROLE_CELL, i, state, ANCHOR_CENTRE, previous))
                previous = o
        cell_boxes.append(op_box(g, fonts, unfocused[i][0], sprites))
    for role, o in ((ROLE_ENTRY_TEXT, dict(text, text="\x01E", entry_max=ENTRY_MAX)),
                    (ROLE_ENTRY_LINE, dict(line, box=[0, line["box"][1], 17, line["box"][3]])),
                    (ROLE_ENTRY_CURSOR, dict(cursor, box=[0, cursor["box"][1], 17, cursor["box"][3]]))):
        ops.append(pack_op(strings, o, role, None, 0, ANCHOR_CENTRE, None))
    ops.sort(key=lambda e: -e[0])

    # bottom screen: the entry line and the keys, scaled to fit
    x0, y0, x1, y1 = union(cell_boxes + [(200, text["y"], 440, line["box"][1] + 4)])
    scale = int(1000 * min(1.0, 320 / (x1 - x0 + 16), BOTTOM_ITEM_AREA / (y1 - y0 + 8))) / 1000
    dx, dy = round(160 - scale * (x0 + x1) / 2), round((BOTTOM_ITEM_AREA - scale * (y1 - y0)) / 2 - scale * y0)
    left = unfocused[0][0]["x"] - 12
    top = unfocused[0][0]["y"] - 6
    pitch_x = unfocused[1][0]["x"] - unfocused[0][0]["x"]
    pitch_y = unfocused[KEY_COLS][0]["y"] - unfocused[0][0]["y"]
    buttons = []
    for i in range(KEYS):
        bx, by = left + pitch_x * (i % KEY_COLS), top + pitch_y * (i // KEY_COLS)
        tx, ty = round(dx + scale * bx), round(dy + scale * by)
        buttons.append((unfocused[i][0]["x"], unfocused[i][0]["y"], tx, ty,
                        round(dx + scale * (bx + pitch_x)) - tx, round(dy + scale * (by + pitch_y)) - ty))
    backdrop = next(o for o in run["ops"] if o["op"] == "backdrop")
    strength = sh.f32(struct.unpack_from("<I", g.exe, BACKDROP_ALPHA - 0x8C010000)[0])
    hints = [(h["sprite"], h["ticks"], strings.add(h["text"]), 0xFFFF, 0) for h in run["hints"]]
    out.append({"name": name, "ops": [e[1] for e in ops], "buttons": buttons, "hints": hints,
                "clocks": run["clocks"], "big": run["big"], "backdrop": backdrop["id"],
                "tint": BACKDROP_RGB << 8 | round(255 * strength), "dx": dx, "dy": dy, "focus": KEYS - 1,
                "scale": round(1000 * scale)})
    print("fe_pack: page %-14s ops %3d keys %d scale %.3f" % (name, len(ops), len(buttons), scale), flush=True)


def pack_profile(g, fonts, sprites, strings, out):
    pack_save_select(g, fonts, sprites, strings, out)
    pack_details(g, fonts, sprites, strings, out)
    for name, entry in (("name_first", 0x8C0C0EA8), ("name_nick", 0x8C0C0F78), ("name_last", 0x8C0C0FAE)):
        pack_keyboard(g, fonts, sprites, strings, name, entry, out)
    pack_boxes(g, fonts, sprites, strings, out)
    pack_file_save(g, fonts, sprites, strings, out)


# ---------------------------------------------------------------- clocks

def hand_quads(g, hour, minute, second, big):
    """The polygons FUN_8c0591da submits, centre at 0,0, with the original's own sizes."""
    c = g.machine()
    quads = []

    def poly(c):
        base = fx.VERTS if fx.VERTS <= c.r[4] <= fx.VERTS + 0x90 else c.r[4]
        quads.append([(c.flt(base + 0x30 * i), c.flt(base + 0x30 * i + 4)) for i in range(4)])

    c.hooks[fx.POLY] = poly
    for i, v in enumerate((hour, minute, second)):
        c.write(TIME_WORDS + 4 * i, v, 4)
    f = lambda a: sh.f32(struct.unpack_from("<I", g.exe, a - 0x8C010000)[0])
    if big:         # as 0x8c01b344 calls it: r4 -1, ticks, seconds; radius, hour and second factors
        radius = f(0x8C01B3F4)
        c.call(CLOCK_HANDS, [0xFFFFFFFF, 1, 0], fargs=(0.0, 0.0, radius, f(0x8C01B3F0), f(0x8C01B3EC)))
    else:           # as 0x8c057238 calls it: no ticks, no seconds
        c.call(CLOCK_HANDS, [0xFFFFFFFF, 0, 1], fargs=(0.0, 0.0, f(0x8C112ABC), f(0x8C0575B0), 0.0))
    return quads


def hand_angles(hour, minute, second, big):
    """Degrees clockwise from 12 of the minute, hour and second hands, in the order the original
    submits them (0x8c059228..0x8c0593c0)."""
    s = second if big else 0
    return ((minute * 60 + s) * 0.1, (((hour % 24) % 12 * 60 + minute) * 60 + s) // 12 * 0.1, second * 6.0)


def rotate(quad, degrees):
    a = math.radians(degrees)
    return [(x * math.cos(a) - y * math.sin(a), x * math.sin(a) + y * math.cos(a)) for x, y in quad]


def clock_geometry(g):
    """Base shapes at 00:00:00, checked by rotation against the original code at other times."""
    small, big = hand_quads(g, 0, 0, 0, False), hand_quads(g, 0, 0, 0, True)
    need(len(small) == 2 and len(big) == 15, "clock polygons: %d small, %d big" % (len(small), len(big)))
    worst = 0.0
    for t in ((3, 25, 40), (7, 33, 5), (17, 59, 59), (23, 1, 30)):
        for isbig, base in ((False, small), (True, big)):
            got = hand_quads(g, *t, isbig)
            angles = hand_angles(*t, isbig)
            for k, quad in enumerate(got):
                moving = k < (3 if isbig else 2)
                want = rotate(base[k], angles[k]) if moving else base[k]
                worst = max([worst] + [max(abs(a - c), abs(b - d)) for (a, b), (c, d) in zip(quad, want)])
    need(worst < 0.02, "clock hands differ from the original by %.3f px" % worst)
    print("fe_pack: clock hands equal the original at 4 times, worst %.4f px" % worst)
    return small, big


def legal_alpha(t, at, last):
    """Port of 0x8c05a37a..0x8c05a554 for one line: alpha at t seconds, or None when not drawn."""
    if last and t >= at + 1.5:
        return 1.0
    if not (t >= at and t < at + 6.0):
        return None
    d = t - at
    return d / 1.5 if d < 1.5 else (6.0 - d) / 1.5 if d > 4.5 else 1.0


def check_title(g, legal):
    """The legal lines and the blink of PRESS START, against the original routines tick by tick."""
    c = g.machine()
    fx.build(g, c, PAGES["title"][0], "title")
    disps = fx.settled_displays(c)
    line = next(d for d in disps if c.u32(d) == DRAW_LEGAL)
    press = next(d for d in disps if c.u32(d) == DRAW_PRESS)
    ops, cur = [], [0]
    plain = dict(c.hooks)
    fx.draw_hooks(g, c, ops, cur)
    drawing, start = c.hooks, c.u32(line + 0xB4)
    worst, seen = 0.0, 0
    for tick in range(0, 60 * 34, 7):
        c.write(0x8C545614, start + tick, 4)
        del ops[:]
        for a, v in fx.FRAME_STATE.items():
            c.write(a, v, 4)
        c.hooks = drawing
        c.call(DRAW_LEGAL, [line])
        c.hooks = plain
        want = None
        for i, (text, at) in enumerate(legal):
            a = legal_alpha(tick / 60.0, at, i == 3)
            if a is not None:
                want = (text, a)
        got = (ops[0]["text"], ops[0]["alpha"]) if ops else None
        need((got is None) == (want is None), "legal line at tick %d: %s, expected %s" % (tick, got, want))
        if got:
            need(got[0] == want[0], "legal line at tick %d differs" % tick)
            worst = max(worst, abs(got[1] - want[1]))
            seen += 1
    need(worst < 0.001 and seen > 100, "legal alpha worst %.4f over %d" % (worst, seen))
    button = c.u32(press + 0x74)
    t0 = int(c.flt(button + 0x10))
    need(c.u32(button + 0x48) == 60, "the title button's start delay is not 60 ticks")
    for tick in range(0, 400, 1):
        c.write(0x8C545614, t0 + tick, 4)
        if c.u32(button + 4) == 0x8C05A5A0:       # counts the delay down, then hands over
            c.call(0x8C05A5A0, [button])
        c.call(UPDATE_PRESS, [press])
        want = tick >= 59 and tick % 120 < 80
        need(bool(c.u32(press + 0xB4)) == want, "PRESS START blink at tick %d" % tick)
    print("fe_pack: title legal lines (%d samples) and PRESS START blink equal the original" % seen)


# ---------------------------------------------------------------- global block

# press period, press on | legal x, y, font, pad | 4 x (string, at) | hint gap | slide from, step,
# stagger | help delay, fade | 3 cities | 3 dial centres, name rows, name font, dial sprite |
# 2 small hands, 3 big hands, 12 big ticks (8 floats each)
GLOBAL = struct.Struct("<HHhhHH" + "If" * 4 + "HhhhHH" + "hhhHffffII" * 3 + "hhhhhhHH" + "8f" * 17 + "III")


def global_block(g, strings):
    c = g.machine()
    exe = lambda a: struct.unpack_from("<I", g.exe, a - 0x8C010000)[0]
    legal = [(c.cstr(exe(LEGAL_TEXT + 4 * i)).decode("latin1"), sh.f32(exe(LEGAL_AT + 4 * i))) for i in range(4)]
    check_title(g, legal)
    slide = fx.slide_in(g)
    need(all(t["from_x"] == 640 and set(t["steps"][:-1]) <= {48} for t in slide), "slide-in is not 48 a tick from 640")
    need([t["first_tick"] for t in sorted(slide, key=lambda t: t["y"])] == [6 * k + 1 for k in range(len(slide))], "slide-in is not 6 ticks apart")
    # the city names as the clock draw writes them (it upper-cases the record's text, 0x8c02d9c0)
    seen, frame = [], g.machine()
    face = next(d for d in fx.settled_displays(frame) if frame.u32(d) == DRAW_CLOCKS)
    fx.draw_hooks(g, frame, seen, [0])
    frame.call(DRAW_CLOCKS, [face])
    names = [o["text"] for o in seen if o["op"] == "text"]
    need(len(names) == 6, "city clocks drew %d names" % len(names))
    cities = []
    for i in range(3):
        r = CITY_RECORDS + 0x54 * i
        cities += [sh.s32(c.u32(r + 0x38)), sh.s32(c.u32(r + 0x3C)), sh.s32(c.u32(r + 0x48)), 0,
                   c.flt(r + 0x40), c.flt(r + 0x44), c.flt(r + 0x4C), c.flt(r + 0x50),
                   strings.add(names[2 * i]), strings.add(names[2 * i + 1])]
    need([cities[i * 10] for i in range(3)] == [-8, 0, 9], "city time zones are not -8, 0, 9")
    small, big = clock_geometry(g)
    flat = lambda q: [v for p in q for v in p]
    hands = [v for q in small + big for v in flat(q)]
    values = [120, 80, 320, 412, 4, 0]
    for text, at in legal:
        values += [strings.add(text), at]
    values += [36, 640, 48, 6, 30, 30]
    values += cities + [430, 500, 570, 64, 87, 99, 2, 77] + hands
    defaults = [c.cstr(a).decode("latin1") for a in NAME_DEFAULTS]
    need(all(0 < len(n) <= ENTRY_MAX for n in defaults), "default names: %r" % defaults)
    values += [strings.add(n) for n in defaults]
    return GLOBAL.pack(*values)


# ---------------------------------------------------------------- pack

def ui_blob(g):
    strings = Strings()
    fonts = fonts_of(g)
    body = g.body("SPRS")
    sprites = [struct.unpack_from("<2H", body, i * 14 + 6) for i in range(g.chunk["SPRS"]["count"])]
    glob_ = global_block(g, strings)
    pages = []
    for name in PAGES:
        pack_page(g, fonts, sprites, strings, name, pages)
    pack_profile(g, fonts, sprites, strings, pages)
    home = next(p for p in pages if p["name"] == "home")
    # the two builds must really differ: with a car the STREET RACING button has its own help text
    helps = {}
    for record in home["ops"]:
        f = OP.unpack(record)
        if f[4] == ROLE_HELP and f[5] == 1:
            helps.setdefault(f[6] & 2, []).append(f[-1])
    need(len(helps) == 2 and helps[0] != helps[2], "home: STREET RACING has the same help with and without a car")
    need(len(home["buttons"]) == 8, "home has %d buttons, the menu logic has 8" % len(home["buttons"]))
    saved = next(p for p in pages if p["name"] == "home_saved")
    need(len(saved["buttons"]) == 7, "home_saved has %d buttons, a bound profile has no SAVE GAME (7)" % len(saved["buttons"]))
    records, buttons, hints, ops = b"", b"", b"", b""
    nb = nh = no = 0
    for p in pages:
        records += PAGE.pack(p["name"].encode(), no, len(p["ops"]), nb, nh, len(p["buttons"]), len(p["hints"]),
                             p["clocks"], p["big"], p["backdrop"], p["dx"], p["dy"], p["focus"], p["tint"],
                             p.get("scale", 1000))
        buttons += b"".join(BUTTON.pack(*b) for b in p["buttons"])
        hints += b"".join(HINT.pack(*h) for h in p["hints"])
        ops += b"".join(p["ops"])
        nb += len(p["buttons"])
        nh += len(p["hints"])
        no += len(p["ops"])
    rest = glob_ + records + buttons + hints + ops + bytes(strings.data)
    return HEADER.pack(b"MSUI", VERSION, len(pages), nb, nh, no, len(strings.data), zlib.crc32(rest)) + rest


def check_ui(data):
    magic, version, npages, nb, nh, no, nstr, crc = HEADER.unpack_from(data)
    need((magic, version) == (b"MSUI", VERSION), "fe_ui.bin: wrong magic or version")
    need(crc == zlib.crc32(data[HEADER.size:]), "fe_ui.bin: CRC")
    need(len(data) == HEADER.size + GLOBAL.size + npages * PAGE.size + nb * BUTTON.size + nh * HINT.size
         + no * OP.size + nstr, "fe_ui.bin: size")
    return npages, no


def build(out, files, boot_cache):
    out = pathlib.Path(out).resolve()
    m = art.load(files)
    art.build(m, str(out), files, True)
    art.check(m, str(out))
    g = fx.Game(files, pathlib.Path(boot_cache) if boot_cache else None)
    data = ui_blob(g)
    (out / "fe_ui.bin").write_bytes(data)
    return check_ui(data)
