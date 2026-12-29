"""Unreal Editor Python: a race level for one track (Phase 1 Olympic Stadium). Idempotent.

    $env:RACE_TRACK = "planar_sprint"
    UnrealEditor-Cmd.exe PoRaceUnreal.uproject -run=pythonscript -script="<abs path>/Scripts/build_track.py" -unattended

Run from PowerShell, not Git Bash (Git Bash rewrites "/Game/..." values into Windows paths).
Needs:
  - data/assets/tracks/<track>.xml and its fingerprint: python tools/racesim/build_track_model.py <track>
  - Content/Art/Exports/Stadium/*.glb + track_mondo_*.png: blender -b --factory-startup -P tools/blender/stadium_pack.py

Builds /Game/Project/Environments/Levels/L_<Track>:
  - the track model through URLab (floor, rails, every racer) with a URacerController that runs the race
  - Phase 1 stadium visual pack (Mondo rubber track, lane stripes, 8-slot grid boxes, start/finish gantry arch,
    red/white rumble curbs, LED perimeter barriers, Olympic grandstands, floodlight towers, green infield turf)
  - Golden-hour sun with contact shadows, SkyLight/SkyAtmosphere, crisp height fog, and unbound ACES PostProcessVolume
Chaos stays out: nothing placed here collides or simulates. MuJoCo (URLab) owns all physics.
"""

import json
import math
import os
import sys

import unreal

PROJ = unreal.Paths.convert_relative_path_to_full(unreal.Paths.project_dir())
sys.path.insert(0, os.path.join(PROJ, "tools", "racesim"))
from racelib.track import Track  # noqa: E402  (pure Python: math + json)

ASSETS = unreal.EditorAssetLibrary
tools = unreal.AssetToolsHelpers.get_asset_tools()
# a commandlet starts before the asset registry has scanned Content: without this, does_asset_exist() answered False for
# a Blueprint that was there, the old one was never deleted and the new import could not take its name (Slice 3)
unreal.AssetRegistryHelpers.get_asset_registry().scan_paths_synchronous(["/Game"], True)
MEL = unreal.MaterialEditingLibrary
TRACK = os.environ.get("RACE_TRACK", "planar_sprint")
PASCAL = "".join(w.capitalize() for w in TRACK.split("_"))
LEVEL = f"/Game/Project/Environments/Levels/L_{PASCAL}"
FOLDER = f"/Game/Project/Environments/Tracks/{PASCAL}"
STADIUM_DIR = "/Game/Project/Environments/Stadium"
BP = f"{FOLDER}/BP_{PASCAL}_Track"
OPEN_END = 8.0  # m of drawn surface past each end of an open track (as the rails)
SURFACE_TOP = 0.002  # m: the drawn surface sits 2 mm above MuJoCo's floor plane (no z-fighting; the feet hide it)


def log(msg):
    unreal.log(f"[build_track] {msg}")


def import_file(src, dest, name=None):
    t = unreal.AssetImportTask()
    t.filename = os.path.join(PROJ, src)
    if not os.path.isfile(t.filename):  # a missing source crashes ImportAssetTasks
        raise FileNotFoundError(t.filename)
    t.destination_path = dest
    t.destination_name = name or ""
    t.automated = True
    t.replace_existing = True
    t.save = True
    tools.import_asset_tasks([t])
    log(f"imported {src} -> {list(t.imported_object_paths)}")
    return [ASSETS.load_asset(p) for p in t.imported_object_paths]


def import_stadium_mesh(name):
    """Import a headless-Blender GLB once into /Game/Project/Environments/Stadium and return its StaticMesh."""
    glb_rel = f"Content/Art/Exports/Stadium/{name}.glb"
    if not os.path.isfile(os.path.join(PROJ, glb_rel)):
        log(f"WARN missing {glb_rel}; skipping")
        return None
    sub_dest = f"{STADIUM_DIR}/{name}"
    existing = (
        [
            p
            for p in ASSETS.list_assets(sub_dest, recursive=True, include_folder=False)
            if isinstance(ASSETS.load_asset(p), unreal.StaticMesh)
        ]
        if ASSETS.does_directory_exist(sub_dest)
        else []
    )
    if existing:
        return ASSETS.load_asset(existing[0])
    objs = import_file(glb_rel, sub_dest)
    for o in objs:
        if isinstance(o, unreal.StaticMesh):
            return o
    found = (
        [
            p
            for p in ASSETS.list_assets(sub_dest, recursive=True, include_folder=False)
            if isinstance(ASSETS.load_asset(p), unreal.StaticMesh)
        ]
        if ASSETS.does_directory_exist(sub_dest)
        else []
    )
    return ASSETS.load_asset(found[0]) if found else None


def tint(name, rgb):
    """A material instance of the engine's basic shape material in one colour."""
    path = f"{FOLDER}/{name}"
    mi = (
        ASSETS.load_asset(path)
        if ASSETS.does_asset_exist(path)
        else tools.create_asset(
            name, FOLDER, unreal.MaterialInstanceConstant, unreal.MaterialInstanceConstantFactoryNew()
        )
    )
    mi.set_editor_property("parent", unreal.load_asset("/Engine/BasicShapes/BasicShapeMaterial"))
    MEL.set_material_instance_vector_parameter_value(mi, "Color", unreal.LinearColor(*rgb, 1.0))
    ASSETS.save_loaded_asset(mi)
    return mi


def make_mondo_material(name, base_tint, tex_albedo, tex_rough, tile_u=1.0, tile_v=1.0):
    """Textured PBR Mondo rubber track material built cleanly via MaterialEditingLibrary."""
    path = f"{FOLDER}/{name}"
    if ASSETS.does_asset_exist(path):
        ASSETS.delete_asset(path)
    mat = tools.create_asset(name, FOLDER, unreal.Material, unreal.MaterialFactoryNew())
    if tex_albedo and tex_rough:
        tc = MEL.create_material_expression(mat, unreal.MaterialExpressionTextureCoordinate, -600, 0)
        tc.set_editor_property("u_tiling", float(tile_u))
        tc.set_editor_property("v_tiling", float(tile_v))

        sa = MEL.create_material_expression(mat, unreal.MaterialExpressionTextureSample, -340, -140)
        sa.set_editor_property("texture", tex_albedo)
        MEL.connect_material_expressions(tc, "", sa, "UVs")

        col_mul = MEL.create_material_expression(mat, unreal.MaterialExpressionMultiply, -100, -140)
        tint_c = MEL.create_material_expression(mat, unreal.MaterialExpressionConstant3Vector, -340, -300)
        tint_c.set_editor_property("constant", unreal.LinearColor(*base_tint, 1.0))
        MEL.connect_material_expressions(sa, "RGB", col_mul, "A")
        MEL.connect_material_expressions(tint_c, "", col_mul, "B")
        MEL.connect_material_property(col_mul, "", unreal.MaterialProperty.MP_BASE_COLOR)

        sr = MEL.create_material_expression(mat, unreal.MaterialExpressionTextureSample, -340, 140)
        sr.set_editor_property("texture", tex_rough)
        MEL.connect_material_expressions(tc, "", sr, "UVs")
        MEL.connect_material_property(sr, "R", unreal.MaterialProperty.MP_ROUGHNESS)
    else:
        c = MEL.create_material_expression(mat, unreal.MaterialExpressionConstant3Vector, -200, 0)
        c.set_editor_property("constant", unreal.LinearColor(*base_tint, 1.0))
        MEL.connect_material_property(c, "", unreal.MaterialProperty.MP_BASE_COLOR)
        r = MEL.create_material_expression(mat, unreal.MaterialExpressionConstant, -200, 160)
        r.set_editor_property("r", 0.65)
        MEL.connect_material_property(r, "", unreal.MaterialProperty.MP_ROUGHNESS)
    MEL.recompile_material(mat)
    ASSETS.save_loaded_asset(mat)
    return mat


track = Track.load(TRACK)
FP = json.loads(open(os.path.join(PROJ, f"data/models/tracks/{TRACK}_fingerprint.json"), encoding="utf-8").read())


# The level first: wipe and save it so the old Blueprint has no references left (URLab refuses to import over a
# Blueprint the open level still instantiates).
les = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
eas = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
if ASSETS.does_asset_exist(LEVEL):
    les.load_level(LEVEL)
    for a in eas.get_all_level_actors():
        eas.destroy_actor(a)
    les.save_current_level()
else:
    les.new_level(LEVEL)

if os.environ.get("RACE_REUSE_BP") == "1" and ASSETS.does_asset_exist(BP):
    track_bp = ASSETS.load_asset(BP)
    log(f"reusing existing Blueprint {BP}")
else:
    for old in (
        BP,
        f"{FOLDER}/{TRACK}",
    ):  # URLab won't overwrite (the model may have changed); also an import a failed rename left
        disk = os.path.join(PROJ, "Content", old[len("/Game/") :] + ".uasset")
        if os.path.isfile(
            disk
        ):  # the file on disk, not does_asset_exist(): that missed a leftover import once (Slice 3)
            ASSETS.delete_asset(old)
        if os.path.isfile(disk):
            raise RuntimeError(f"{disk} survived its delete: still referenced? URLab refuses to import over it")
    track_bp = next(
        a for a in import_file(f"data/assets/tracks/{TRACK}.xml", FOLDER) if isinstance(a, unreal.Blueprint)
    )
    ASSETS.rename_asset(track_bp.get_path_name().split(".")[0], BP)  # URLab names it after the XML
    track_bp = ASSETS.load_asset(BP)

sub = unreal.get_engine_subsystem(unreal.SubobjectDataSubsystem)
lib = unreal.SubobjectDataBlueprintFunctionLibrary
handles = sub.k2_gather_subobject_data_for_blueprint(track_bp)
if not any(isinstance(lib.get_associated_object(lib.get_data(h)), unreal.RacerController) for h in handles):
    p = unreal.AddNewSubobjectParams(
        parent_handle=handles[0], new_class=unreal.RacerController, blueprint_context=track_bp
    )
    _, fail = sub.add_new_subobject(p)
    log(f"added RacerController ({fail or 'ok'})")
    handles = sub.k2_gather_subobject_data_for_blueprint(track_bp)
for h in handles:
    obj = lib.get_associated_object(lib.get_data(h))
    if isinstance(obj, unreal.RacerController):
        obj.set_editor_property("track_fingerprint", f"data/models/tracks/{TRACK}_fingerprint.json")
        obj.set_editor_property("mode", unreal.RaceControlMode.POLICY)
unreal.BlueprintEditorLibrary.compile_blueprint(track_bp)
ASSETS.save_loaded_asset(track_bp)


def spawn(cls, label, loc=(0, 0, 0), rot=(0, 0, 0)):
    """loc in Unreal cm; rot = (pitch, yaw, roll) degrees."""
    a = eas.spawn_actor_from_class(cls, unreal.Vector(*loc), unreal.Rotator(pitch=rot[0], yaw=rot[1], roll=rot[2]))
    a.set_actor_label(label)
    return a


def spawn_mesh(mesh, label, x, y, z, yaw_rad, scale=(1.0, 1.0, 1.0), folder="Stadium", cast_shadow=True):
    """Spawn a StaticMeshActor in MuJoCo metres/radians (converted to Unreal cm/degrees, mirrored Y)."""
    if mesh is None:
        return None
    a = spawn(unreal.StaticMeshActor, label, ue(x, y, z), (0.0, -math.degrees(yaw_rad), 0.0))
    c = a.static_mesh_component
    c.set_static_mesh(mesh)
    c.set_editor_property("cast_shadow", cast_shadow)
    a.set_actor_scale3d(unreal.Vector(*scale))
    a.set_folder_path(folder)
    return a


def ue(x, y, z=0.0):
    """MuJoCo metres (x forward, y left, z up) -> Unreal cm (Y mirrored)."""
    return (x * 100.0, -y * 100.0, z * 100.0)


mgr = spawn(unreal.AMjManager, "MjManager")
engine = mgr.get_component_by_class(unreal.MjPhysicsEngine)
engine.set_editor_property("save_debug_xml", True)
engine.set_editor_property("is_paused", False)
mgr.set_editor_property("auto_create_simulate_widget", False)
spawn(track_bp.generated_class(), "Track")

# ---- Import procedural Mondo textures & Stadium GLB meshes
tex_alb = None
tex_rgh = None
alb_path = f"{STADIUM_DIR}/track_mondo_albedo"
rgh_path = f"{STADIUM_DIR}/track_mondo_rough"
if ASSETS.does_asset_exist(alb_path):
    tex_alb = ASSETS.load_asset(alb_path)
elif os.path.isfile(os.path.join(PROJ, "Content/Art/Exports/Stadium/track_mondo_albedo.png")):
    res = import_file("Content/Art/Exports/Stadium/track_mondo_albedo.png", STADIUM_DIR, "track_mondo_albedo")
    tex_alb = res[0] if res else None
if ASSETS.does_asset_exist(rgh_path):
    tex_rgh = ASSETS.load_asset(rgh_path)
elif os.path.isfile(os.path.join(PROJ, "Content/Art/Exports/Stadium/track_mondo_rough.png")):
    res = import_file("Content/Art/Exports/Stadium/track_mondo_rough.png", STADIUM_DIR, "track_mondo_rough")
    tex_rgh = res[0] if res else None

m_gantry = import_stadium_mesh("gantry_start")
m_stand = import_stadium_mesh("grandstand")
m_glass_stand = import_stadium_mesh("glass_canopy_grandstand")
m_tower = import_stadium_mesh("floodlight_tower")
m_curb = import_stadium_mesh("curb_segment")
m_barrier = import_stadium_mesh("barrier_led")
m_barrier_glass = import_stadium_mesh("barrier_glass_led")
m_trophy = import_stadium_mesh("trophy_glass")
m_pennant = import_stadium_mesh("pennant_flag")
m_tape = import_stadium_mesh("finish_tape")
m_scoreboard = import_stadium_mesh("scoreboard_tower")
import_stadium_mesh("audience_worm3_hero")

# ---- PCG arena preset (ue_pcg_arena.json) & shader assets (MPC + Glass + Fluid Puddles + Cloth WPO + Soft Turf)
pcg_preset_path = os.path.join(PROJ, "unite/brains/go2_hold_centre_v1/ue_pcg_arena.json")
pcg_seed = 20261204
if os.path.isfile(pcg_preset_path):
    pcg_data = json.loads(open(pcg_preset_path, encoding="utf-8").read())
    pcg_seed = int(pcg_data.get("seed", pcg_seed))
    log(f"loaded PCG arena preset: seed={pcg_seed}, lighting={pcg_data.get('lighting_profile')}")

mpc_path = f"{STADIUM_DIR}/MPC_RaceTelemetry"
if not ASSETS.does_asset_exist(mpc_path) and hasattr(unreal, "MaterialParameterCollectionFactoryNew"):
    mpc = tools.create_asset(
        "MPC_RaceTelemetry",
        STADIUM_DIR,
        unreal.MaterialParameterCollection,
        unreal.MaterialParameterCollectionFactoryNew(),
    )
    if mpc:
        for s_name, s_val in (
            ("RaceTime", 0.0),
            ("Wetness", 0.2),
            ("YellowFlag", 0.0),
            ("RippleTime", 10.0),
            ("TorqueStressRatio", 0.0),
        ):
            p = unreal.CollectionScalarParameter()
            p.set_editor_property("parameter_name", s_name)
            p.set_editor_property("default_value", float(s_val))
            mpc.get_editor_property("scalar_parameters").append(p)
        vp = unreal.CollectionVectorParameter()
        vp.set_editor_property("parameter_name", "RipplePos")
        vp.set_editor_property("default_value", unreal.LinearColor(0.0, 0.0, 0.0, 0.0))
        mpc.get_editor_property("vector_parameters").append(vp)
        ASSETS.save_loaded_asset(mpc)
        log("created MPC_RaceTelemetry")


def make_glass_material(name):
    path = f"{STADIUM_DIR}/{name}"
    if ASSETS.does_asset_exist(path):
        ASSETS.delete_asset(path)
    mat = tools.create_asset(name, STADIUM_DIR, unreal.Material, unreal.MaterialFactoryNew())
    mat.set_editor_property("blend_mode", unreal.BlendMode.BLEND_TRANSLUCENT)
    mat.set_editor_property("translucency_lighting_mode", unreal.TranslucencyLightingMode.TLM_SURFACE)
    c = MEL.create_material_expression(mat, unreal.MaterialExpressionConstant3Vector, -300, -120)
    c.set_editor_property("constant", unreal.LinearColor(0.75, 0.90, 1.0, 1.0))
    MEL.connect_material_property(c, "", unreal.MaterialProperty.MP_BASE_COLOR)
    r = MEL.create_material_expression(mat, unreal.MaterialExpressionConstant, -300, 0)
    r.set_editor_property("r", 0.05)
    MEL.connect_material_property(r, "", unreal.MaterialProperty.MP_ROUGHNESS)
    op = MEL.create_material_expression(mat, unreal.MaterialExpressionConstant, -300, 100)
    op.set_editor_property("r", 0.34)
    MEL.connect_material_property(op, "", unreal.MaterialProperty.MP_OPACITY)
    ior = MEL.create_material_expression(mat, unreal.MaterialExpressionConstant, -300, 200)
    ior.set_editor_property("r", 1.52)
    MEL.connect_material_property(ior, "", unreal.MaterialProperty.MP_REFRACTION)
    MEL.recompile_material(mat)
    ASSETS.save_loaded_asset(mat)
    return mat


def make_cloth_wpo_material(name, base_rgb):
    path = f"{STADIUM_DIR}/{name}"
    if ASSETS.does_asset_exist(path):
        ASSETS.delete_asset(path)
    mat = tools.create_asset(name, STADIUM_DIR, unreal.Material, unreal.MaterialFactoryNew())
    mat.set_editor_property("two_sided", True)
    c = MEL.create_material_expression(mat, unreal.MaterialExpressionConstant3Vector, -300, -100)
    c.set_editor_property("constant", unreal.LinearColor(*base_rgb, 1.0))
    MEL.connect_material_property(c, "", unreal.MaterialProperty.MP_BASE_COLOR)
    t_node = MEL.create_material_expression(mat, unreal.MaterialExpressionTime, -500, 160)
    sin_n = MEL.create_material_expression(mat, unreal.MaterialExpressionSine, -320, 160)
    MEL.connect_material_expressions(t_node, "", sin_n, "")
    amp = MEL.create_material_expression(mat, unreal.MaterialExpressionConstant3Vector, -320, 260)
    amp.set_editor_property("constant", unreal.LinearColor(0.0, 6.0, 1.5, 1.0))
    mul_n = MEL.create_material_expression(mat, unreal.MaterialExpressionMultiply, -120, 180)
    MEL.connect_material_expressions(sin_n, "", mul_n, "A")
    MEL.connect_material_expressions(amp, "", mul_n, "B")
    MEL.connect_material_property(mul_n, "", unreal.MaterialProperty.MP_WORLD_POSITION_OFFSET)
    MEL.recompile_material(mat)
    ASSETS.save_loaded_asset(mat)
    return mat


def make_wet_puddle_material(name):
    path = f"{STADIUM_DIR}/{name}"
    if ASSETS.does_asset_exist(path):
        ASSETS.delete_asset(path)
    mat = tools.create_asset(name, STADIUM_DIR, unreal.Material, unreal.MaterialFactoryNew())
    mat.set_editor_property("blend_mode", unreal.BlendMode.BLEND_TRANSLUCENT)
    c = MEL.create_material_expression(mat, unreal.MaterialExpressionConstant3Vector, -300, -100)
    c.set_editor_property("constant", unreal.LinearColor(0.18, 0.24, 0.30, 1.0))
    MEL.connect_material_property(c, "", unreal.MaterialProperty.MP_BASE_COLOR)
    r = MEL.create_material_expression(mat, unreal.MaterialExpressionConstant, -300, 20)
    r.set_editor_property("r", 0.04)
    MEL.connect_material_property(r, "", unreal.MaterialProperty.MP_ROUGHNESS)
    op = MEL.create_material_expression(mat, unreal.MaterialExpressionConstant, -300, 120)
    op.set_editor_property("r", 0.42)
    MEL.connect_material_property(op, "", unreal.MaterialProperty.MP_OPACITY)
    MEL.recompile_material(mat)
    ASSETS.save_loaded_asset(mat)
    return mat


make_glass_material("M_StadiumGlassRefract")
make_cloth_wpo_material("M_ClothWaveBanner", (0.98, 0.62, 0.08))
make_wet_puddle_material("M_WetPuddleFluid")

# ---- Materials: rich Olympic Mondo track surface + turf apron + crisp stripes
cube = unreal.load_asset("/Engine/BasicShapes/Cube")
mats = {
    "A": make_mondo_material("M_MondoTrackA", (0.85, 0.42, 0.34), tex_alb, tex_rgh, tile_u=2.0, tile_v=2.0),
    "B": make_mondo_material("M_MondoTrackB", (0.98, 0.50, 0.40), tex_alb, tex_rgh, tile_u=2.0, tile_v=2.0),
    "line": tint("MI_Line", (0.96, 0.96, 0.96)),
    "lane": tint("MI_Lane", (0.92, 0.92, 0.94)),
    "mark": tint("MI_Marker", (0.98, 0.78, 0.12)),
    "chk_blk": tint("MI_CheckerBlack", (0.04, 0.04, 0.05)),
    "turf_a": tint("MI_TurfA", (0.11, 0.28, 0.10)),
    "turf_b": tint("MI_TurfB", (0.15, 0.34, 0.13)),
}
width = 2.0 * track.half_width + 0.3


def slab(label, x, y, yaw, length, wide, thick, top, mat, folder="TrackSurface"):
    """A flat box, MuJoCo frame centre (x, y), its top at `top` metres, turned yaw radians."""
    a = spawn(unreal.StaticMeshActor, label, ue(x, y, top - 0.5 * thick), (0, -math.degrees(yaw), 0))
    c = a.static_mesh_component
    c.set_static_mesh(cube)
    c.set_material(0, mat)
    a.set_actor_scale3d(unreal.Vector(length, wide, thick))  # the engine cube is 1 m
    c.set_editor_property("cast_shadow", False)
    a.set_folder_path(folder)
    return a


# ---- Lush stadium turf ground apron below z = 0 (eliminates empty horizon void)
xs = [track.P(i)[0] for i in range(track.n + (0 if track.closed else 1))]
ys = [track.P(i)[1] for i in range(track.n + (0 if track.closed else 1))]
cx_all = 0.5 * (min(xs) + max(xs))
cy_all = 0.5 * (min(ys) + max(ys))
span_x = (max(xs) - min(xs)) + 90.0
span_y = (max(ys) - min(ys)) + 90.0
n_mow = 12
mow_step = span_x / n_mow
for mi_idx in range(n_mow):
    mx = (cx_all - 0.5 * span_x) + (mi_idx + 0.5) * mow_step
    slab(
        f"turf_{mi_idx}",
        mx,
        cy_all,
        0.0,
        mow_step + 0.02,
        span_y,
        0.06,
        -0.025,
        mats["turf_a"] if mi_idx % 2 == 0 else mats["turf_b"],
        folder="Stadium",
    )

# ---- Mondo track surface tiles
tiles = 0
for i in range(track.n):
    a, b = track.P(i), track.P(i + 1)
    dx, dy = b[0] - a[0], b[1] - a[1]
    ln = math.sqrt(dx * dx + dy * dy)
    d = (dx / ln, dy / ln)
    s0, s1 = 0.0, ln
    if not track.closed and i == 0:
        s0 -= OPEN_END
    if not track.closed and i == track.n - 1:
        s1 += OPEN_END
    count = max(1, round((s1 - s0) / 5.0))
    step = (s1 - s0) / count
    for t in range(count):
        mid = s0 + (t + 0.5) * step
        slab(
            f"tile_{i}_{t}",
            a[0] + d[0] * mid,
            a[1] + d[1] * mid,
            math.atan2(d[1], d[0]),
            step + 0.01,
            width,
            0.02,
            SURFACE_TOP,
            mats["A" if (i + t) % 2 == 0 else "B"],
        )
        tiles += 1
    # Crisp outer sidelines + 3 inner lane dividers
    for frac in (-0.92, -0.31, 0.31, 0.92):
        off = track.half_width * frac
        mid_all = 0.5 * (s0 + s1)
        nx, ny = -d[1], d[0]
        slab(
            f"lane_{i}_{frac:.2f}",
            a[0] + d[0] * mid_all + nx * off,
            a[1] + d[1] * mid_all + ny * off,
            math.atan2(d[1], d[0]),
            (s1 - s0) + 0.01,
            0.08 if abs(frac) > 0.8 else 0.04,
            0.003,
            SURFACE_TOP + 0.0025,
            mats["line"] if abs(frac) > 0.8 else mats["lane"],
        )


def stripe(label, s, along, mat, z_off=0.004):
    p, t = track.point_at(s)
    slab(label, p[0], p[1], math.atan2(t[1], t[0]), along, width, 0.004, SURFACE_TOP + z_off, mat)


def checkered_line(label, s):
    p, t = track.point_at(s)
    yaw = math.atan2(t[1], t[0])
    nx, ny = -t[1], t[0]
    n_sq = 12
    sq_w = width / n_sq
    for r in (0, 1):
        ds = (r - 0.5) * 0.24
        for c_i in range(n_sq):
            off = -0.5 * width + (c_i + 0.5) * sq_w
            slab(
                f"{label}_{r}_{c_i}",
                p[0] + t[0] * ds + nx * off,
                p[1] + t[1] * ds + ny * off,
                yaw,
                0.24,
                sq_w,
                0.004,
                SURFACE_TOP + 0.005,
                mats["line"] if (r + c_i) % 2 == 0 else mats["chk_blk"],
            )


checkered_line("start_line", 0.0)
if not track.closed:
    checkered_line("finish_line", track.length)

# Subtle starting grid row tick bars matching staggered rows at s = 0, -1.5, -3.0, -4.5
for r_idx, row_s in enumerate((0.0, -1.5, -3.0, -4.5)):
    if not track.closed or r_idx > 0:
        rp, rt = track.point_at(row_s if row_s >= 0.0 or track.closed else 0.0)
        if not track.closed and row_s < 0.0:
            rp = (rp[0] + rt[0] * row_s, rp[1] + rt[1] * row_s)
        ryaw = math.atan2(rt[1], rt[0])
        nx, ny = -rt[1], rt[0]
        for side in (-0.55, 0.55):
            slab(
                f"grid_box_{r_idx}_{side:+.2f}",
                rp[0] + nx * side,
                rp[1] + ny * side,
                ryaw,
                0.14,
                0.65,
                0.003,
                SURFACE_TOP + 0.003,
                mats["line"],
            )

marks = 0
s = track.checkpoint_spacing
while s < track.length - 0.5:
    stripe(f"mark_{s:.0f}", s, 0.28, mats["mark"], z_off=0.0035)
    marks += 1
    s += track.checkpoint_spacing
log(f"{track.name}: {tiles} Mondo tiles, {marks} checkpoint marks")

# ---- Phase 1 Stadium props (100% visual, NO_COLLISION)
# 1. Start / Finish gantry arch
p0, t0 = track.point_at(0.0)
gantry_scale_y = max(1.0, (2.0 * track.half_width + 2.4) / 7.4)
spawn_mesh(m_gantry, "Gantry_Start", p0[0], p0[1], 0.0, math.atan2(t0[1], t0[0]), (1.0, gantry_scale_y, 1.0))
if not track.closed:
    pf, tf = track.point_at(track.length)
    spawn_mesh(m_gantry, "Gantry_Finish", pf[0], pf[1], 0.0, math.atan2(tf[1], tf[0]), (1.0, gantry_scale_y, 1.0))

# 2. Bevelled red/white FIA rumble curbs hugging outer rail edges
curb_step = 2.0
curb_off = track.half_width + 0.19
s_c = 0.0
c_count = 0
while s_c < track.length - 0.5:
    cp, ct = track.point_at(s_c + 1.0)
    cyaw = math.atan2(ct[1], ct[0])
    nx, ny = -ct[1], ct[0]
    for side_lbl, sgn in (("L", 1.0), ("R", -1.0)):
        spawn_mesh(
            m_curb,
            f"Curb_{side_lbl}_{c_count}",
            cp[0] + nx * sgn * curb_off,
            cp[1] + ny * sgn * curb_off,
            0.0,
            cyaw,
            (1.0, 1.0, 1.0),
            cast_shadow=False,
        )
    c_count += 1
    s_c += curb_step

# 3. Slanted LED perimeter barriers outside the AudienceWorm3 patrol lane (half_width + 1.65 m)
bar_step = 4.2
bar_off = track.half_width + 1.65
s_b = 2.0
b_count = 0
while s_b < track.length - 2.0:
    bp, bt = track.point_at(s_b)
    byaw = math.atan2(bt[1], bt[0])
    nx, ny = -bt[1], bt[0]
    for side_lbl, sgn in (("L", 1.0), ("R", -1.0)):
        # Barrier front (-Y in Blender) faces track center: flip yaw on right side so front points inward
        face_yaw = byaw + (0.0 if sgn > 0 else math.pi)
        spawn_mesh(
            m_barrier,
            f"Barrier_{side_lbl}_{b_count}",
            bp[0] + nx * sgn * bar_off,
            bp[1] + ny * sgn * bar_off,
            0.0,
            face_yaw,
        )
    b_count += 1
    s_b += bar_step

# 4. Olympic grandstands along straight sections / flanks
stand_off = track.half_width + 3.1
stand_spots = (
    [(track.length * f, 1.0) for f in (0.12, 0.25, 0.62, 0.75)] + [(track.length * f, -1.0) for f in (0.18, 0.68)]
    if track.closed
    else [(s_v, 1.0) for s_v in (8.0, 18.0, 28.0)] + [(s_v, -1.0) for s_v in (12.0, 24.0)]
)
for idx, (sv, sgn) in enumerate(stand_spots):
    if sv > track.length - 3.0:
        continue
    sp, st = track.point_at(sv)
    syaw = math.atan2(st[1], st[0]) + (0.0 if sgn > 0 else math.pi)
    nx, ny = -st[1], st[0]
    chosen_stand = m_glass_stand if (m_glass_stand and idx % 2 == 0) else m_stand
    spawn_mesh(chosen_stand, f"Grandstand_{idx}", sp[0] + nx * sgn * stand_off, sp[1] + ny * sgn * stand_off, 0.0, syaw)

# 6. Hero props: refractive winner's glass trophy, scoreboard monolith, pennants & finish tape (100% visual, NO_COLLISION)
spawn_mesh(m_trophy, "WinnerTrophy_Glass", p0[0] + 1.5, p0[1] + (track.half_width + 2.4), 0.0, 0.0)
spawn_mesh(
    m_scoreboard,
    "ScoreboardTower_Main",
    p0[0] + track.length * 0.45,
    p0[1] + (track.half_width + 3.8),
    0.0,
    math.atan2(t0[1], t0[0]),
)
for pf_i, pf_s in enumerate((2.0, track.length * 0.33, track.length * 0.66, track.length - 2.0)):
    pp, pt = track.point_at(min(max(pf_s, 0.0), track.length))
    pyaw = math.atan2(pt[1], pt[0])
    nx, ny = -pt[1], pt[0]
    spawn_mesh(
        m_pennant,
        f"Pennant_{pf_i}",
        pp[0] + nx * (track.half_width + 2.05),
        pp[1] + ny * (track.half_width + 2.05),
        0.0,
        pyaw,
        cast_shadow=False,
    )
if not track.closed:
    pf_end, tf_end = track.point_at(track.length)
    spawn_mesh(
        m_tape,
        "FinishTape_Cloth",
        pf_end[0],
        pf_end[1],
        0.0,
        math.atan2(tf_end[1], tf_end[0]) + math.pi * 0.5,
        cast_shadow=False,
    )
if m_barrier_glass:
    spawn_mesh(
        m_barrier_glass,
        "BarrierGlass_Hero",
        p0[0] + 4.0,
        p0[1] - (track.half_width + 1.65),
        0.0,
        math.atan2(t0[1], t0[0]) + math.pi,
    )

# 5. Floodlight towers at stadium corners / ends
tower_off = track.half_width + 4.4
tower_spots = (
    [(track.length * f, sgn) for f, sgn in ((0.06, 1.0), (0.38, -1.0), (0.56, 1.0), (0.88, -1.0))]
    if track.closed
    else [(2.0, 1.0), (2.0, -1.0), (track.length * 0.5, 1.0), (track.length - 2.0, -1.0), (track.length - 2.0, 1.0)]
)
for idx, (tv, sgn) in enumerate(tower_spots):
    tp, tt = track.point_at(min(max(tv, 0.0), track.length))
    tyaw = math.atan2(tt[1], tt[0]) + (0.0 if sgn > 0 else math.pi)
    nx, ny = -tt[1], tt[0]
    spawn_mesh(m_tower, f"Floodlight_{idx}", tp[0] + nx * sgn * tower_off, tp[1] + ny * sgn * tower_off, 0.0, tyaw)

log(
    f"stadium props placed: {c_count * 2} curbs, {b_count * 2} LED barriers, {len(stand_spots)} grandstands, {len(tower_spots)} floodlights"
)

# ---- sideline UNITE v4 audience worms (dedicated MuJoCo 4.1.0 simulations; outside track rails)
if hasattr(unreal, "RaceAudienceWorm"):
    L = track.length
    clearance = track.half_width + 0.65
    slots = (
        (
            (min(6.0, L * 0.12), 1.0, 1.0),
            (min(14.0, L * 0.22), -1.0, -1.0),
            (L * 0.56, 1.0, 1.0),
            (L * 0.64, -1.0, -1.0),
        )
        if track.closed
        else (
            (min(6.0, L * 0.10), 1.0, 1.0),
            (min(14.0, L * 0.20), -1.0, -1.0),
            (L * 0.45, 1.0, 1.0),
            (L * 0.75, -1.0, -1.0),
        )
    )
    for idx, (s, side, init_dir) in enumerate(slots):
        wp, wt = track.point_at(s)
        wx = wp[0] - wt[1] * (side * clearance)
        wy = wp[1] + wt[0] * (side * clearance)
        wyaw = math.atan2(wt[1], wt[0])
        worm = spawn(unreal.RaceAudienceWorm, f"AudienceWorm3_{idx}")
        worm.set_editor_property("start_pos_mj", unreal.Vector2D(wx, wy))
        worm.set_editor_property("start_yaw_rad", wyaw)
        worm.set_editor_property("initial_patrol_dir", init_dir)
    log(f"placed {len(slots)} AudienceWorm3 sideline spectators")

# ---- Bright broadcast 3-point stadium lighting, contact shadows & ACES PostProcessVolume
sun = spawn(unreal.DirectionalLight, "Sun", rot=(-42, 42, 0))
sun_c = sun.light_component
sun_c.set_editor_property("intensity", 3.8)
sun_c.set_editor_property("light_color", unreal.Color(255, 244, 224, 255))
sun_c.set_editor_property("atmosphere_sun_light", True)
sun_c.set_editor_property("forward_shading_priority", 1)
sun_c.set_editor_property("contact_shadow_length", 0.08)

fill_sun = spawn(unreal.DirectionalLight, "FillSun", rot=(-28, -138, 0))
fill_c = fill_sun.light_component
fill_c.set_editor_property("intensity", 0.75)
fill_c.set_editor_property("light_color", unreal.Color(195, 220, 255, 255))
fill_c.set_editor_property("cast_shadows", False)
fill_c.set_editor_property("atmosphere_sun_light", False)
fill_c.set_editor_property("forward_shading_priority", 0)
fill_c.set_editor_property("affect_translucent_lighting", False)

sky_light = spawn(unreal.SkyLight, "SkyLight").light_component
sky_light.set_editor_property("real_time_capture", True)
sky_light.set_editor_property("intensity", 0.85)
sky_light.set_editor_property("lower_hemisphere_is_black", False)
sky_light.set_editor_property("lower_hemisphere_color", unreal.LinearColor(0.10, 0.11, 0.13, 1.0))
spawn(unreal.SkyAtmosphere, "SkyAtmosphere")
fog_actor = spawn(unreal.ExponentialHeightFog, "Fog")
fog_actor.component.set_editor_property("fog_density", 0.0006)
if hasattr(fog_actor.component, "set_volumetric_fog"):
    fog_actor.component.set_volumetric_fog(True)
elif hasattr(fog_actor.component, "enable_volumetric_fog"):
    fog_actor.component.set_editor_property("enable_volumetric_fog", True)
if hasattr(fog_actor.component, "volumetric_fog_scattering_distribution"):
    fog_actor.component.set_editor_property("volumetric_fog_scattering_distribution", 0.55)

# Mobile SkyAtmosphere requires a sky dome mesh with an IsSky material using SkyAtmosphereViewLuminance.
sky_mat_path = f"{FOLDER}/M_MobileSky"
if ASSETS.does_asset_exist(sky_mat_path):
    ASSETS.delete_asset(sky_mat_path)
sky_mat = tools.create_asset("M_MobileSky", FOLDER, unreal.Material, unreal.MaterialFactoryNew())
sky_mat.set_editor_property("shading_model", unreal.MaterialShadingModel.MSM_UNLIT)
sky_mat.set_editor_property("two_sided", True)
if hasattr(sky_mat, "is_sky"):
    sky_mat.set_editor_property("is_sky", True)
elif hasattr(sky_mat, "b_is_sky"):
    sky_mat.set_editor_property("b_is_sky", True)
else:
    sky_mat.set_editor_property("is_sky", True)
sky_expr_cls = getattr(unreal, "MaterialExpressionSkyAtmosphereViewLuminance", None)
if sky_expr_cls is not None:
    sky_node = MEL.create_material_expression(sky_mat, sky_expr_cls, -300, 0)
    MEL.connect_material_property(sky_node, "", unreal.MaterialProperty.MP_EMISSIVE_COLOR)
else:
    c_node = MEL.create_material_expression(sky_mat, unreal.MaterialExpressionConstant3Vector, -300, 0)
    c_node.set_editor_property("constant", unreal.LinearColor(0.32, 0.50, 0.78, 1.0))
    MEL.connect_material_property(c_node, "", unreal.MaterialProperty.MP_EMISSIVE_COLOR)
MEL.recompile_material(sky_mat)
ASSETS.save_loaded_asset(sky_mat)
sky_mesh = unreal.load_asset("/Engine/EngineSky/SM_SkySphere") or unreal.load_asset("/Engine/BasicShapes/Sphere")
if sky_mesh:
    sky_dome = spawn(unreal.StaticMeshActor, "MobileSkyDome", loc=(0, 0, 0))
    sky_smc = sky_dome.static_mesh_component
    sky_smc.set_static_mesh(sky_mesh)
    sky_smc.set_material(0, sky_mat)
    sky_smc.set_world_scale3d(unreal.Vector(500.0, 500.0, 500.0))
    sky_smc.set_editor_property("cast_shadow", False)
    sky_smc.set_collision_enabled(unreal.CollisionEnabled.NO_COLLISION)
    sky_smc.set_simulate_physics(False)
    log("placed MobileSkyDome (IsSky) for mobile SkyAtmosphere")

ppv = spawn(unreal.PostProcessVolume, "StadiumPostProcess")
ppv.set_editor_property("unbound", True)
ps = ppv.get_editor_property("settings")
ps.set_editor_property("override_bloom_intensity", True)
ps.set_editor_property("bloom_intensity", 0.18)
ps.set_editor_property("override_bloom_threshold", True)
ps.set_editor_property("bloom_threshold", 2.0)
ps.set_editor_property("override_vignette_intensity", True)
ps.set_editor_property("vignette_intensity", 0.22)
ps.set_editor_property("override_auto_exposure_bias", True)
ps.set_editor_property("auto_exposure_bias", -0.35)
ps.set_editor_property("override_auto_exposure_min_brightness", True)
ps.set_editor_property("auto_exposure_min_brightness", 0.35)
ps.set_editor_property("override_auto_exposure_max_brightness", True)
ps.set_editor_property("auto_exposure_max_brightness", 3.5)
ppv.set_editor_property("settings", ps)

# ---- director and its chase camera, starting behind the grid
cam = spawn(
    unreal.CameraActor,
    "RaceCamera",
    ue(p0[0] - 4.8 * t0[0], p0[1] - 4.8 * t0[1], 1.9),
    (-18, -math.degrees(math.atan2(t0[1], t0[0])), 0),
)
cam.camera_component.set_editor_property("field_of_view", 72.0)
director = spawn(unreal.RaceDirector, "RaceDirector")
director.set_editor_property("camera", cam)

n = 0
for a in eas.get_all_level_actors():
    for c in a.get_components_by_class(unreal.PrimitiveComponent):
        c.set_collision_enabled(unreal.CollisionEnabled.NO_COLLISION)
        c.set_simulate_physics(False)
        n += 1
log(f"Chaos off on {n} primitive components")

les.save_current_level()
unreal.get_editor_subsystem(unreal.EditorAssetSubsystem).save_directory("/Game", only_if_is_dirty=True, recursive=True)
log("done")
