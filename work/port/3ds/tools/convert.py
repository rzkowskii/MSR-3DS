"""Convert a scene and its vehicle using a local, extracted disc.

Each caller owns one worker process. Tools run in that process so hundreds
of variants can share the interpreter and the expensive texture encodings.
"""
import json
from pathlib import Path
import runpy
import sys
import tempfile
from functools import lru_cache

TOOLS = Path(__file__).resolve().parent
SCRIPTS = TOOLS.parents[2] / "scripts"
sys.path.insert(0, str(SCRIPTS))
import pak_unpack
import pica_tex
from pvr_to_tex import decode_pvr


def tool(name, *args):
    script = TOOLS / f"{name}.py"
    saved_argv, saved_path = sys.argv, sys.path[:]
    try:
        sys.argv = [str(script), *map(str, args)]
        runpy.run_path(str(script), run_name="__main__")
    except SystemExit as exc:
        if exc.code:
            raise ValueError(f"{name} failed ({exc.code})") from exc
    finally:
        sys.argv = saved_argv
        sys.path[:] = saved_path


@lru_cache(maxsize=40)
def unpack(src):
    return pak_unpack.unpak(src.read_bytes())


def unpack_to(source, target, files):
    for src in files:
        file = source / src
        (target / (file.name + ".unpak")).write_bytes(unpack(file))


@lru_cache(maxsize=8)
def shared_model_files(files, model, race_file, car):
    """Wheel poses, physics, windows and reflections are independent of paint and plates."""
    with tempfile.TemporaryDirectory(prefix="model-") as folder:
        target = Path(folder)
        cars = files / "FRONTEND/CARS.INI"
        tool("carpose_parts", "--model", model, "--pack", target)
        tool("prepare_car_params", cars, target / "selected_carparams.bin", "--game-cars", race_file,
             "--car-id", car, "--check-source-model")
        for name in ("prepare_window", "prepare_highlight"):
            tool(name, model, files / "GAME/OTHER/COMMON.GHD", target)
        return {path.relative_to(target): path.read_bytes() for path in target.rglob("*") if path.is_file()}


def vehicle(env):
    files = Path(env["MSR_SOURCE_ROOT"]) / "work/files"
    target = Path(env["MSR_PORT_ROOT"])
    if "MSR_VEHICLE_ONLY" not in env:
        target /= "romfs"
    tmp = Path(env["MSR_TMP_ROOT"])
    pak = tmp / "pak"
    pak.mkdir(parents=True, exist_ok=True)
    from prepare_user_assets import vehicle_plate_region
    region = vehicle_plate_region(env["MSR_CIRCUIT"])
    front, rear = {"uk": ("REG_UK_F", "REG_UK"), "sf": ("REG_SF", "REG_SF"),
                   "jp": ("REG_JP", "REG_JP")}[region]
    unpack_to(files, pak, {"FRONTEND/CARS.INI", f"IMAGES/{front}.TGA", f"IMAGES/{rear}.TGA"})
    car = env["MSR_PACK_CAR_ID"]
    render = env["MSR_PACK_RENDER_MODEL"]
    race_file = files / "GAME/CARS" / render.rsplit("_", 1)[0]
    model = files / "ASYNC" / render
    if render.endswith("_RAC"):
        model = tmp / render
        tool("car_model", race_file, "--race-level", "1", "--out-model", model)
    cars = pak / "CARS.INI.unpak"
    tool("prepare_car", model, target, "--cars-ini", cars, "--car-id", car,
         "--check-source-model", "--plate-part", "NP" if region == "uk" else "NP2",
         "--plate-atlas-front", pak / f"{front}.TGA.unpak",
         "--plate-atlas-rear", pak / f"{rear}.TGA.unpak", "--paint-name", env["MSR_PACK_PAINT_NAME"])
    for rel, data in shared_model_files(files, model, race_file, car).items():
        (target / rel).parent.mkdir(parents=True, exist_ok=True)
        (target / rel).write_bytes(data)


@lru_cache(maxsize=1)
def browser_texture(src):
    image = decode_pvr(src.read_bytes())
    w, h = image["w"], image["h"]
    return w, h, pica_tex.encode("rgba5551", w, h, image["rgba"])[2]


def scene(env, inputs):
    files = Path(env["MSR_SOURCE_ROOT"]) / "work/files"
    out = Path(env["MSR_PORT_ROOT"])
    tmp = Path(env["MSR_TMP_ROOT"])
    pak = tmp / "pak"
    target = out / "romfs"
    for child in (pak, target / "textures", target / "models"):
        child.mkdir(parents=True)
    circuit = env["MSR_CIRCUIT"]
    area = circuit.split()[0]
    for name, file in inputs.items():
        (pak / (name + ".unpak")).write_bytes(unpack(file))
    unpack_to(files, pak, ["GAME/AREAS/ROUTES.INI", "GAME/AREAS/ROUTES.PTS"])
    ini, pts = pak / "ROUTES.INI.unpak", pak / "ROUTES.PTS.unpak"
    p, t, r = (pak / f"{area}.DY{kind}.unpak" for kind in "PTR")
    route, event = target / "selected_route.txt", target / "selected_event.bin"
    collision = target / "selected_collision.bin"
    course = tmp / "course.json"
    tool("area_routes", ini, pts, tmp / "routes.json", "--selected-route", circuit, "--runtime-output", route)
    if area == "STJAMES":
        tool("race_course", ini, pts, r, course, "--circuit", circuit)
    else:
        flags = ["--accept-caveats"] if "MSR_ACCEPT_CAVEATS" in env else []
        tool("route_pack", "course", circuit, "--ini", ini, "--pts", pts,
             "--dyr", r, "--dyt", t, "--out", course, *flags)
    slot = json.loads(course.read_text())["selected"]["area_slot"]
    # The hardware build keeps the day bank at its base resolution and
    # includes the authored lower texture levels in the night bank.
    mips = ["--mipmaps"] if inputs[f"{area}.DYT"].suffix == ".NTT" else []
    tool("world_materials", p, t, target, "--route-data", r, "--route-index", slot, *mips)
    tool("area_collision", p, "--route-data", r, "--route-index", slot, "--output", collision)
    if circuit == "STJAMES 27":
        unpack_to(files, pak, ["FRONTEND/CHAPTER01.INI"])
        tool("race_event", pak / "CHAPTER01.INI.unpak", tmp / "event.json")
        tool("prepare_race_event", course, tmp / "event.json", route, event)
    elif circuit != "STJAMES 01":
        unpack_to(files, pak, (f"FRONTEND/CHAPTER{i:02}.INI" for i in range(1, 26)))
        tool("route_pack", "event", circuit, "--course", course, "--chapters", pak,
             "--route", route, "--collision", collision, "--out", event)
    tool("route_pack", "events", circuit, "--course", course, "--route", route, "--collision", collision,
         "--files", files, "--out-dir", target / "events")
    tool("make_proxy_vehicle", target / "models/vehicle_proxy.msh")
    vehicle(env)
    car, cars = env["MSR_PACK_CAR_ID"], pak / "CARS.INI.unpak"
    model = target / "models/vehicle_source.msh"
    if circuit == "STJAMES 27":
        tool("prepare_kudos", cars, env["MSR_MANIFEST"], event, model, target / "selected_kudos.bin",
             "--named-event", target / "events/R001_C0.bin", "--race-index", 1, "--route", route,
             "--car-id", car)
    if (target / "events").is_dir():
        tool("prepare_kudos", "named", cars, env["MSR_MANIFEST"], target / "events", model, route,
             "--car-id", car, "--files", files)
    pica_tex.write_tex(target / "textures/dptex_c_m_s.tex", "rgba5551",
                       *browser_texture(files / "BROWSER/DPTEX/C_M_S.PVR"))
