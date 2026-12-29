"""Phase 1+ Stadium GFX Pack built in headless Blender 5.3.

    "C:\\Program Files\\Blender Foundation\\Blender 5.3\\blender.exe" -b --factory-startup -P tools/blender/stadium_pack.py

Outputs clean PBR GLB assets + seamless procedural Mondo rubber track textures to:
    Content/Art/Exports/Stadium/
      - gantry_start.glb            (7.4 m span x 4.2 m tall steel truss arch + 5 glowing countdown lamp pods)
      - grandstand.glb              (8.0 m x 3.4 m x 3.8 m 4-tier Olympic seating + Okabe-Ito seats + roof canopy)
      - floodlight_tower.glb        (9.0 m steel mast + angled warm-white LED luminaire bank)
      - curb_segment.glb            (2.0 m x 0.36 m x 0.08 m bevelled red/white FIA rumble curb)
      - barrier_led.glb             (4.0 m x 0.35 m x 0.85 m slanted perimeter LED barrier)
      - glass_canopy_grandstand.glb (curved translucent glass canopy + steel ribs + Okabe-Ito seats)
      - barrier_glass_led.glb       (slanted LED barrier + translucent protective glazing pane)
      - trophy_glass.glb            (faceted refractive winner's glass trophy + metallic pedestal)
      - pennant_flag.glb            (cloth-weighted subdivided pennant banner; vertex color R = pin weight 0..1)
      - finish_tape.glb             (cloth-weighted breakable-look finish tape; vertex color R = center free weight)
      - scoreboard_tower.glb        (overhead dual-face LED race clock / standings monolith)
      - track_mondo_albedo.png      (512x512 seamless granular rubber track albedo)
      - track_mondo_rough.png       (512x512 seamless roughness map)

Also saves editable master .blend scenes to Content/Art/Raw/:
    - stadium_master.blend
    - stadium_glass_props.blend

Coordinate convention: Blender +X right/along, +Y away/depth, +Z up (glTF exporter converts Z-up -> Y-up;
UE Interchange imports back to Z-up automatically in metres->cm). All origins sit at ground center (z = 0).
Visual only — zero physics/collision.
"""

from __future__ import annotations

import math
import os
import random

import bpy

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
OUT = os.path.join(ROOT, "Content", "Art", "Exports", "Stadium")
RAW = os.path.join(ROOT, "Content", "Art", "Raw")


def clear_scene() -> None:
    bpy.ops.wm.read_factory_settings(use_empty=True)


def make_mat(
    name: str,
    rgba=(0.5, 0.5, 0.5, 1.0),
    metallic=0.0,
    roughness=0.5,
    emit=None,
    emit_strength=0.0,
    transmission=0.0,
    ior=1.45,
    alpha=1.0,
):
    m = bpy.data.materials.new(name)
    m.use_nodes = True
    bsdf = m.node_tree.nodes.get("Principled BSDF")
    bsdf.inputs["Base Color"].default_value = rgba
    bsdf.inputs["Metallic"].default_value = metallic
    bsdf.inputs["Roughness"].default_value = roughness
    if transmission > 0.0 and "Transmission Weight" in bsdf.inputs:
        bsdf.inputs["Transmission Weight"].default_value = transmission
    elif transmission > 0.0 and "Transmission" in bsdf.inputs:
        bsdf.inputs["Transmission"].default_value = transmission
    if "IOR" in bsdf.inputs:
        bsdf.inputs["IOR"].default_value = ior
    if alpha < 1.0 and "Alpha" in bsdf.inputs:
        bsdf.inputs["Alpha"].default_value = alpha
    if emit is not None and emit_strength > 0.0:
        if "Emission Color" in bsdf.inputs:
            bsdf.inputs["Emission Color"].default_value = (*emit[:3], 1.0)
        if "Emission Strength" in bsdf.inputs:
            bsdf.inputs["Emission Strength"].default_value = emit_strength
    m.diffuse_color = (*rgba[:3], alpha if alpha < 1.0 else rgba[3])
    return m


def add_box(name: str, size, loc, mat, rot=(0.0, 0.0, 0.0), bevel=0.0):
    bpy.ops.mesh.primitive_cube_add(size=1.0, location=loc, rotation=rot)
    ob = bpy.context.active_object
    ob.name = name
    ob.scale = size
    bpy.ops.object.transform_apply(scale=True)
    if bevel > 0.0:
        mod = ob.modifiers.new("bevel", "BEVEL")
        mod.width = bevel
        mod.segments = 2
        bpy.ops.object.modifier_apply(modifier="bevel")
    ob.data.materials.append(mat)
    return ob


def add_cyl(name: str, radius, depth, loc, mat, rot=(0.0, 0.0, 0.0), verts=16):
    bpy.ops.mesh.primitive_cylinder_add(vertices=verts, radius=radius, depth=depth, location=loc, rotation=rot)
    ob = bpy.context.active_object
    ob.name = name
    ob.data.materials.append(mat)
    return ob


def join_and_export(name: str, parts, filename: str) -> None:
    bpy.ops.object.select_all(action="DESELECT")
    for p in parts:
        p.select_set(True)
    bpy.context.view_layer.objects.active = parts[0]
    bpy.ops.object.join()
    ob = bpy.context.active_object
    ob.name = name
    bpy.ops.object.transform_apply(location=False, rotation=True, scale=True)
    path = os.path.join(OUT, filename)
    bpy.ops.export_scene.gltf(
        filepath=path,
        use_selection=True,
        export_format="GLB",
        export_apply=True,
        export_yup=True,
        export_materials="EXPORT",
    )
    tris = sum(len(poly.vertices) - 2 for poly in ob.data.polygons)
    print(f"[stadium_pack] exported {filename}: {tris} tris ({os.path.getsize(path)} bytes)")


def build_gantry_start() -> None:
    clear_scene()
    steel_dark = make_mat("GantrySteel", (0.14, 0.16, 0.19, 1.0), metallic=0.85, roughness=0.35)
    steel_trim = make_mat("GantryTrim", (0.76, 0.79, 0.84, 1.0), metallic=0.90, roughness=0.25)
    fascia_blk = make_mat("GantryBlack", (0.04, 0.045, 0.055, 1.0), metallic=0.2, roughness=0.45)
    fascia_wht = make_mat("GantryWhite", (0.94, 0.94, 0.96, 1.0), metallic=0.1, roughness=0.4)
    cyan_strip = make_mat("GantryCyan", (0.0, 0.85, 1.0, 1.0), emit=(0.0, 0.85, 1.0), emit_strength=6.0)
    lamp_red = make_mat("CountdownRed", (1.0, 0.12, 0.08, 1.0), emit=(1.0, 0.15, 0.08), emit_strength=8.0)
    lamp_grn = make_mat("CountdownGreen", (0.12, 1.0, 0.35, 1.0), emit=(0.12, 1.0, 0.35), emit_strength=8.0)

    span = 7.4
    half = span * 0.5
    h = 4.2
    parts = []

    # Two sturdy twin-column truss legs (straddling track rails along Y; robots run along X)
    for sy in (-half, half):
        # Heavy anchor plinth
        parts.append(add_box(f"plinth_{sy}", (0.75, 0.65, 0.24), (0.0, sy, 0.12), steel_dark, bevel=0.02))
        for dx in (-0.22, 0.22):
            parts.append(add_box(f"col_{sy}_{dx}", (0.12, 0.14, h), (dx, sy, h * 0.5), steel_dark, bevel=0.01))
        for z in (0.8, 1.6, 2.4, 3.2, 4.0):
            parts.append(add_box(f"brace_{sy}_{z}", (0.52, 0.10, 0.08), (0.0, sy, z), steel_trim))
        # Accent vertical light strip on inner face of each leg
        inner_y = sy - math.copysign(0.08, sy)
        parts.append(add_box(f"strip_{sy}", (0.06, 0.03, h - 0.5), (0.0, inner_y, h * 0.5 + 0.1), cyan_strip))

    # Overhead box-truss beam
    for dx in (-0.24, 0.24):
        for dz in (h - 0.25, h + 0.45):
            parts.append(add_box(f"beam_{dx}_{dz}", (0.10, span + 0.5, 0.10), (dx, 0.0, dz), steel_dark))
    for i in range(11):
        y = -half + i * (span / 10.0)
        parts.append(add_box(f"rib_{i}", (0.56, 0.07, 0.72), (0.0, y, h + 0.10), steel_trim))

    # Header fascia board with crisp checkered racing motif on both faces
    parts.append(add_box("fascia_core", (0.64, span - 0.3, 0.76), (0.0, 0.0, h + 0.10), fascia_blk, bevel=0.02))
    n_chk = 18
    cw = (span - 0.6) / n_chk
    for i in range(n_chk):
        cy = -(span - 0.6) * 0.5 + (i + 0.5) * cw
        for row in (0, 1):
            cz = h + 0.10 + (row - 0.5) * 0.26
            m = fascia_wht if (i + row) % 2 == 0 else fascia_blk
            for face_x in (-0.33, 0.33):
                parts.append(add_box(f"chk_{i}_{row}_{face_x}", (0.02, cw * 0.96, 0.24), (face_x, cy, cz), m))

    # 5 countdown lamp pods suspended below the arch (4 red, center green accent)
    for idx in range(5):
        py = -1.6 + idx * 0.8
        parts.append(add_box(f"pod_{idx}", (0.34, 0.36, 0.32), (0.0, py, h - 0.45), steel_dark, bevel=0.02))
        lm = lamp_grn if idx == 4 else lamp_red
        for face_x in (-0.18, 0.18):
            parts.append(
                add_cyl(
                    f"lens_{idx}_{face_x}",
                    0.11,
                    0.04,
                    (face_x, py, h - 0.45),
                    lm,
                    rot=(0.0, math.pi * 0.5, 0.0),
                    verts=16,
                )
            )

    # Full-width top/bottom glowing cyan edge trim
    for z in (h - 0.30, h + 0.50):
        for face_x in (-0.33, 0.33):
            parts.append(add_box(f"edge_{z}_{face_x}", (0.03, span - 0.2, 0.04), (face_x, 0.0, z), cyan_strip))

    join_and_export("GantryStart", parts, "gantry_start.glb")


def build_grandstand() -> None:
    clear_scene()
    concrete = make_mat("StandConcrete", (0.48, 0.49, 0.52, 1.0), metallic=0.0, roughness=0.88)
    concrete_dk = make_mat("StandConcreteDark", (0.30, 0.31, 0.34, 1.0), metallic=0.0, roughness=0.92)
    steel = make_mat("StandSteel", (0.18, 0.20, 0.24, 1.0), metallic=0.82, roughness=0.35)
    roof_mat = make_mat("StandRoof", (0.90, 0.91, 0.93, 1.0), metallic=0.25, roughness=0.40)
    # Okabe-Ito color-blind-safe seat bands matching racer palette
    seat_mats = [
        make_mat("SeatBlue", (0.00, 0.45, 0.70, 1.0), roughness=0.45),
        make_mat("SeatOrange", (0.90, 0.62, 0.00, 1.0), roughness=0.45),
        make_mat("SeatSky", (0.34, 0.71, 0.91, 1.0), roughness=0.45),
        make_mat("SeatVermilion", (0.84, 0.37, 0.00, 1.0), roughness=0.45),
    ]
    accent_led = make_mat("StandLed", (0.10, 0.72, 1.0, 1.0), emit=(0.10, 0.72, 1.0), emit_strength=3.5)

    L = 8.0
    depth = 0.72
    rise = 0.46
    parts = []

    # Front safety parapet
    parts.append(add_box("parapet", (L, 0.14, 0.65), (0.0, 0.07, 0.325), concrete_dk, bevel=0.015))
    parts.append(add_box("parapet_led", (L - 0.1, 0.03, 0.08), (0.0, -0.01, 0.56), accent_led))

    # 4 stepped concrete tiers + bevelled bench seats
    for t in range(4):
        y0 = 0.16 + t * depth
        th = rise * (t + 1)
        parts.append(
            add_box(
                f"tier_{t}", (L - 0.01 * t, depth - 0.01, th), (0.0, y0 + depth * 0.5, th * 0.5), concrete, bevel=0.015
            )
        )
        parts.append(
            add_box(f"seat_{t}", (L - 0.32, 0.28, 0.14), (0.0, y0 + 0.26, th + 0.075), seat_mats[t], bevel=0.02)
        )
        parts.append(
            add_box(f"back_{t}", (L - 0.32, 0.07, 0.24), (0.0, y0 + 0.40, th + 0.22), seat_mats[t], bevel=0.015)
        )

    back_y = 0.16 + 4 * depth + 0.12
    parts.append(add_box("backwall", (L + 0.04, 0.18, 3.65), (0.0, back_y, 1.825), concrete_dk, bevel=0.02))

    # Steel support columns + cantilevered roof canopy
    for x in (-L * 0.5 + 0.22, 0.0, L * 0.5 - 0.22):
        parts.append(add_box(f"post_b_{x}", (0.14, 0.14, 3.95), (x, back_y - 0.14, 1.975), steel))
        parts.append(
            add_box(
                f"rafter_{x}",
                (0.12, back_y + 0.85, 0.16),
                (x, back_y * 0.5 - 0.08, 3.95),
                steel,
                rot=(math.radians(-6), 0.0, 0.0),
            )
        )
    parts.append(
        add_box(
            "roof",
            (L + 0.5, back_y + 1.0, 0.11),
            (0.0, back_y * 0.5 - 0.10, 4.06),
            roof_mat,
            rot=(math.radians(-6), 0.0, 0.0),
            bevel=0.02,
        )
    )
    parts.append(add_box("roof_fascia", (L + 0.52, 0.08, 0.20), (0.0, -0.52, 4.24), steel))
    parts.append(add_box("roof_led", (L + 0.44, 0.03, 0.06), (0.0, -0.57, 4.24), accent_led))

    join_and_export("Grandstand", parts, "grandstand.glb")


def build_floodlight_tower() -> None:
    clear_scene()
    steel = make_mat("MastSteel", (0.20, 0.22, 0.26, 1.0), metallic=0.88, roughness=0.32)
    housing = make_mat("LampHousing", (0.10, 0.11, 0.13, 1.0), metallic=0.75, roughness=0.38)
    led = make_mat("FloodLED", (1.0, 0.96, 0.88, 1.0), emit=(1.0, 0.96, 0.86), emit_strength=14.0)

    parts = []
    # Concrete base + tapered steel mast (9.0 m tall)
    parts.append(add_box("base", (0.95, 0.95, 0.45), (0.0, 0.0, 0.225), housing, bevel=0.03))
    parts.append(add_cyl("mast_low", 0.20, 4.6, (0.0, 0.0, 2.7), steel, verts=12))
    parts.append(add_cyl("mast_hi", 0.14, 4.4, (0.0, 0.0, 6.9), steel, verts=12))
    for z in (1.5, 3.0, 4.8, 6.5, 8.2):
        parts.append(add_cyl(f"collar_{z}", 0.22 if z < 4.5 else 0.17, 0.14, (0.0, 0.0, z), housing, verts=12))

    # Cross-arm + tilted LED floodlight bank (faces -Y toward track center)
    parts.append(add_box("crossarm", (2.6, 0.18, 0.18), (0.0, 0.0, 8.95), steel))
    parts.append(
        add_box(
            "head_frame", (2.8, 0.34, 1.15), (0.0, -0.22, 9.15), housing, rot=(math.radians(24), 0.0, 0.0), bevel=0.02
        )
    )
    for r in (-0.28, 0.28):
        for c in (-0.95, -0.32, 0.32, 0.95):
            parts.append(
                add_box(
                    f"led_{r}_{c}",
                    (0.50, 0.06, 0.40),
                    (c, -0.40 + r * math.sin(math.radians(24)), 9.15 + r * math.cos(math.radians(24))),
                    led,
                    rot=(math.radians(24), 0.0, 0.0),
                )
            )

    join_and_export("FloodlightTower", parts, "floodlight_tower.glb")


def build_curb_segment() -> None:
    clear_scene()
    red = make_mat("CurbRed", (0.86, 0.11, 0.09, 1.0), metallic=0.0, roughness=0.58)
    wht = make_mat("CurbWhite", (0.94, 0.94, 0.95, 1.0), metallic=0.0, roughness=0.58)

    parts = []
    # 4 alternating red/white bevelled curb blocks totaling 2.0 m length along X
    n = 4
    seg = 2.0 / n
    for i in range(n):
        cx = -1.0 + (i + 0.5) * seg
        m = red if i % 2 == 0 else wht
        parts.append(add_box(f"kerb_{i}", (seg - 0.008, 0.34, 0.075), (cx, 0.0, 0.0375), m, bevel=0.014))

    join_and_export("CurbSegment", parts, "curb_segment.glb")


def build_barrier_led() -> None:
    clear_scene()
    frame = make_mat("BarrierFrame", (0.12, 0.13, 0.16, 1.0), metallic=0.75, roughness=0.38)
    panel = make_mat("BarrierPanel", (0.06, 0.08, 0.11, 1.0), metallic=0.30, roughness=0.45)
    stripe = make_mat("BarrierBlueStripe", (0.06, 0.45, 0.95, 1.0), emit=(0.06, 0.50, 1.0), emit_strength=2.8)
    cap = make_mat("BarrierWhiteCap", (0.90, 0.91, 0.94, 1.0), roughness=0.42)

    parts = []
    # Main slanted LED billboard facing -Y toward track
    parts.append(
        add_box("board", (3.96, 0.16, 0.72), (0.0, 0.0, 0.46), panel, rot=(math.radians(-10), 0.0, 0.0), bevel=0.015)
    )
    parts.append(
        add_box("stripe_main", (3.88, 0.03, 0.18), (0.0, -0.095, 0.50), stripe, rot=(math.radians(-10), 0.0, 0.0))
    )
    parts.append(add_box("cap_top", (3.98, 0.18, 0.07), (0.0, 0.065, 0.83), cap, bevel=0.01))
    # Support feet
    for fx in (-1.55, 0.0, 1.55):
        parts.append(add_box(f"foot_{fx}", (0.14, 0.46, 0.10), (fx, 0.10, 0.05), frame, bevel=0.01))
        parts.append(
            add_box(f"strut_{fx}", (0.10, 0.10, 0.65), (fx, 0.22, 0.36), frame, rot=(math.radians(16), 0.0, 0.0))
        )

    join_and_export("BarrierLED", parts, "barrier_led.glb")


def build_mondo_textures() -> None:
    """Write 512x512 seamless procedural Mondo rubber track albedo + roughness PNGs."""
    size = 512
    rng = random.Random(42)

    albedo = bpy.data.images.new("track_mondo_albedo", size, size, alpha=False)
    rough = bpy.data.images.new("track_mondo_rough", size, size, alpha=False)
    apx = [0.0] * (size * size * 4)
    rpx = [0.0] * (size * size * 4)

    for y in range(size):
        row_streak = 0.015 * math.sin(y * 0.25)
        for x in range(size):
            grain = (rng.random() - 0.5) * 0.065
            # Deep Olympic slate-blue/terracotta rubber with fine aggregate speckling
            speck = 0.04 if rng.random() > 0.94 else 0.0
            r = min(1.0, max(0.0, 0.22 + grain + row_streak + speck))
            g = min(1.0, max(0.0, 0.24 + grain + row_streak + speck))
            b = min(1.0, max(0.0, 0.28 + grain + row_streak + speck))
            rg = min(1.0, max(0.25, 0.66 - speck * 2.0 + (rng.random() - 0.5) * 0.10))
            idx = (y * size + x) * 4
            apx[idx], apx[idx + 1], apx[idx + 2], apx[idx + 3] = r, g, b, 1.0
            rpx[idx], rpx[idx + 1], rpx[idx + 2], rpx[idx + 3] = rg, rg, rg, 1.0

    albedo.pixels = apx
    albedo.filepath_raw = os.path.join(OUT, "track_mondo_albedo.png")
    albedo.file_format = "PNG"
    albedo.save()

    rough.pixels = rpx
    rough.filepath_raw = os.path.join(OUT, "track_mondo_rough.png")
    rough.file_format = "PNG"
    rough.save()
    print("[stadium_pack] wrote track_mondo_albedo.png & track_mondo_rough.png")


def add_cloth_plane(name: str, width: float, height: float, nx: int, ny: int, loc, mat, pin_mode: str = "left"):
    """Subdivided plane with vertex color attribute `Col` storing cloth weight in R (0 = pinned, 1 = free)."""
    bpy.ops.mesh.primitive_grid_add(x_subdivisions=nx, y_subdivisions=ny, size=1.0, location=loc)
    ob = bpy.context.active_object
    ob.name = name
    ob.scale = (width, height, 1.0)
    bpy.ops.object.transform_apply(scale=True)
    ob.data.materials.append(mat)
    mesh = ob.data
    col_attr = mesh.color_attributes.new(name="Col", type="FLOAT_COLOR", domain="CORNER")
    for poly in mesh.polygons:
        for li in poly.loop_indices:
            vi = mesh.loops[li].vertex_index
            co = mesh.vertices[vi].co
            if pin_mode == "left":
                w = min(1.0, max(0.0, (co.x + width * 0.5) / max(width, 1e-4)))
            else:  # center free, ends pinned (finish tape)
                w = max(0.0, 1.0 - abs(co.x) / max(width * 0.5, 1e-4))
            col_attr.data[li].color = (w, 1.0 - w, 0.0, 1.0)
    return ob


def append_blend_collection(blend_path: str, col_name: str, objs) -> None:
    col = bpy.data.collections.new(col_name)
    bpy.context.scene.collection.children.link(col)
    for o in objs:
        for c in list(o.users_collection):
            c.objects.unlink(o)
        col.objects.link(o)


def build_glass_canopy_grandstand() -> None:
    clear_scene()
    concrete = make_mat("StandConcrete", (0.46, 0.48, 0.52, 1.0), metallic=0.0, roughness=0.88)
    steel = make_mat("StandSteel", (0.16, 0.19, 0.24, 1.0), metallic=0.88, roughness=0.28)
    glass = make_mat(
        "CanopyGlass",
        (0.72, 0.89, 1.0, 0.36),
        metallic=0.05,
        roughness=0.06,
        transmission=0.92,
        ior=1.52,
        alpha=0.36,
    )
    seat_mats = [
        make_mat("SeatBlue", (0.00, 0.45, 0.70, 1.0), roughness=0.42),
        make_mat("SeatOrange", (0.90, 0.62, 0.00, 1.0), roughness=0.42),
        make_mat("SeatSky", (0.34, 0.71, 0.91, 1.0), roughness=0.42),
        make_mat("SeatVermilion", (0.84, 0.37, 0.00, 1.0), roughness=0.42),
    ]
    L, depth, rise = 8.0, 0.72, 0.46
    parts = []
    for t in range(4):
        y0 = 0.16 + t * depth
        th = rise * (t + 1)
        parts.append(
            add_box(
                f"gtier_{t}", (L - 0.01 * t, depth - 0.01, th), (0.0, y0 + depth * 0.5, th * 0.5), concrete, bevel=0.015
            )
        )
        parts.append(
            add_box(f"gseat_{t}", (L - 0.32, 0.28, 0.14), (0.0, y0 + 0.26, th + 0.075), seat_mats[t], bevel=0.02)
        )
    back_y = 0.16 + 4 * depth + 0.12
    for x in (-L * 0.5 + 0.25, -L * 0.17, L * 0.17, L * 0.5 - 0.25):
        parts.append(add_box(f"gpost_{x:.2f}", (0.14, 0.16, 4.15), (x, back_y - 0.1, 2.075), steel))
        # Curved arched canopy ribs (4 segments)
        for seg in range(4):
            u = (seg + 0.5) / 4.0
            ry = back_y - u * (back_y + 0.9)
            rz = 4.05 + 0.55 * math.sin(u * math.pi) - 0.18 * u
            pitch = math.radians(-16 + u * 28)
            parts.append(
                add_box(
                    f"grib_{x:.2f}_{seg}",
                    (0.10, (back_y + 0.95) / 4.0, 0.10),
                    (x, ry, rz),
                    steel,
                    rot=(pitch, 0.0, 0.0),
                )
            )
    # Curved refractive glass canopy panels
    for seg in range(4):
        u = (seg + 0.5) / 4.0
        ry = back_y - u * (back_y + 0.9)
        rz = 4.14 + 0.55 * math.sin(u * math.pi) - 0.18 * u
        pitch = math.radians(-16 + u * 28)
        parts.append(
            add_box(
                f"gglass_{seg}", (L + 0.35, (back_y + 0.92) / 4.0, 0.045), (0.0, ry, rz), glass, rot=(pitch, 0.0, 0.0)
            )
        )
    join_and_export("GlassCanopyGrandstand", parts, "glass_canopy_grandstand.glb")


def build_barrier_glass_led() -> None:
    clear_scene()
    frame = make_mat("BarrierFrame", (0.12, 0.13, 0.16, 1.0), metallic=0.80, roughness=0.35)
    panel = make_mat("BarrierPanel", (0.05, 0.07, 0.11, 1.0), metallic=0.30, roughness=0.45)
    stripe = make_mat("BarrierCyanStripe", (0.08, 0.72, 1.0, 1.0), emit=(0.08, 0.72, 1.0), emit_strength=3.2)
    glass = make_mat(
        "BarrierGlazing",
        (0.78, 0.92, 1.0, 0.30),
        metallic=0.0,
        roughness=0.05,
        transmission=0.95,
        ior=1.50,
        alpha=0.30,
    )
    parts = [
        add_box("board", (3.96, 0.16, 0.58), (0.0, 0.0, 0.34), panel, rot=(math.radians(-8), 0.0, 0.0), bevel=0.015),
        add_box("stripe", (3.88, 0.03, 0.14), (0.0, -0.09, 0.38), stripe, rot=(math.radians(-8), 0.0, 0.0)),
        add_box("glass_shield", (3.92, 0.035, 0.44), (0.0, 0.06, 0.85), glass, bevel=0.006),
        add_box("glass_cap", (3.96, 0.06, 0.04), (0.0, 0.06, 1.08), frame, bevel=0.008),
    ]
    for fx in (-1.55, 0.0, 1.55):
        parts.append(add_box(f"foot_{fx}", (0.14, 0.44, 0.09), (fx, 0.09, 0.045), frame, bevel=0.01))
        parts.append(add_box(f"mullion_{fx}", (0.05, 0.05, 0.46), (fx, 0.06, 0.85), frame))
    join_and_export("BarrierGlassLED", parts, "barrier_glass_led.glb")


def build_trophy_glass() -> None:
    clear_scene()
    pedestal = make_mat("TrophyPedestal", (0.12, 0.14, 0.18, 1.0), metallic=0.85, roughness=0.22)
    gold = make_mat("TrophyGold", (0.98, 0.78, 0.22, 1.0), metallic=1.0, roughness=0.16)
    crystal = make_mat(
        "TrophyCrystalGlass",
        (0.82, 0.94, 1.0, 0.28),
        metallic=0.0,
        roughness=0.03,
        transmission=0.98,
        ior=1.58,
        alpha=0.28,
    )
    parts = [
        add_cyl("ped_base", 0.34, 0.14, (0.0, 0.0, 0.07), pedestal, verts=8),
        add_cyl("ped_ring", 0.29, 0.05, (0.0, 0.0, 0.165), gold, verts=16),
        add_cyl("stem", 0.07, 0.38, (0.0, 0.0, 0.38), crystal, verts=8),
        add_cyl("collar", 0.12, 0.04, (0.0, 0.0, 0.57), gold, verts=16),
    ]
    bpy.ops.mesh.primitive_cone_add(vertices=8, radius1=0.11, radius2=0.30, depth=0.46, location=(0.0, 0.0, 0.82))
    cup = bpy.context.active_object
    cup.name = "crystal_cup"
    cup.data.materials.append(crystal)
    parts.append(cup)
    bpy.ops.mesh.primitive_ico_sphere_add(subdivisions=1, radius=0.11, location=(0.0, 0.0, 1.18))
    gem = bpy.context.active_object
    gem.name = "crown_prism"
    gem.data.materials.append(crystal)
    parts.append(gem)
    join_and_export("TrophyGlass", parts, "trophy_glass.glb")


def build_pennant_flag() -> None:
    clear_scene()
    pole_mat = make_mat("FlagPole", (0.24, 0.27, 0.32, 1.0), metallic=0.88, roughness=0.28)
    cloth_mat = make_mat("FlagCloth", (0.98, 0.62, 0.08, 1.0), metallic=0.0, roughness=0.68)
    pole = add_cyl("pole", 0.045, 3.8, (0.0, 0.0, 1.9), pole_mat, verts=10)
    flag = add_cloth_plane("pennant_cloth", 1.5, 0.72, 12, 6, (0.75, 0.0, 3.35), cloth_mat, pin_mode="left")
    flag.rotation_euler = (math.pi * 0.5, 0.0, 0.0)
    bpy.ops.object.transform_apply(rotation=True)
    join_and_export("PennantFlag", [pole, flag], "pennant_flag.glb")


def build_finish_tape() -> None:
    clear_scene()
    tape_mat = make_mat(
        "FinishTapeCloth", (0.98, 0.94, 0.84, 1.0), emit=(0.98, 0.82, 0.25), emit_strength=0.6, roughness=0.72
    )
    tape = add_cloth_plane("finish_tape_cloth", 3.6, 0.16, 18, 2, (0.0, 0.0, 0.55), tape_mat, pin_mode="ends")
    tape.rotation_euler = (math.pi * 0.5, 0.0, 0.0)
    bpy.ops.object.transform_apply(rotation=True)
    join_and_export("FinishTape", [tape], "finish_tape.glb")


def build_scoreboard_tower() -> None:
    clear_scene()
    steel = make_mat("BoardSteel", (0.11, 0.13, 0.17, 1.0), metallic=0.86, roughness=0.32)
    screen = make_mat("BoardScreen", (0.02, 0.04, 0.08, 1.0), metallic=0.2, roughness=0.22)
    cyan = make_mat("BoardCyan", (0.08, 0.78, 1.0, 1.0), emit=(0.08, 0.78, 1.0), emit_strength=5.5)
    gold = make_mat("BoardGold", (1.0, 0.78, 0.16, 1.0), emit=(1.0, 0.78, 0.16), emit_strength=6.5)
    parts = [
        add_box("base", (1.2, 1.2, 0.35), (0.0, 0.0, 0.175), steel, bevel=0.03),
        add_cyl("mast", 0.22, 4.4, (0.0, 0.0, 2.55), steel, verts=12),
        add_box("housing", (3.2, 0.52, 2.1), (0.0, 0.0, 5.25), steel, bevel=0.04),
    ]
    for fx in (-0.27, 0.27):
        parts.append(add_box(f"screen_{fx}", (3.0, 0.04, 1.88), (0.0, fx, 5.25), screen))
        parts.append(add_box(f"hdr_{fx}", (2.8, 0.05, 0.16), (0.0, fx * 1.02, 6.02), gold))
        parts.append(add_box(f"trim_b_{fx}", (3.05, 0.05, 0.06), (0.0, fx * 1.02, 4.26), cyan))
    join_and_export("ScoreboardTower", parts, "scoreboard_tower.glb")


def save_master_blends() -> None:
    """Import exported GLBs into organized editable .blend scenes in Content/Art/Raw/."""
    os.makedirs(RAW, exist_ok=True)
    # 1. stadium_glass_props.blend (glass & cloth hero props)
    clear_scene()
    glass_files = [
        ("glass_canopy_grandstand.glb", (0.0, 0.0, 0.0)),
        ("barrier_glass_led.glb", (10.0, 0.0, 0.0)),
        ("trophy_glass.glb", (14.5, 0.0, 0.0)),
        ("pennant_flag.glb", (17.0, 0.0, 0.0)),
        ("finish_tape.glb", (21.5, 0.0, 0.0)),
    ]
    for fname, offset in glass_files:
        fp = os.path.join(OUT, fname)
        if not os.path.isfile(fp):
            continue
        before = set(bpy.data.objects)
        bpy.ops.import_scene.gltf(filepath=fp)
        added = [o for o in bpy.data.objects if o not in before]
        for o in added:
            if o.parent is None:
                o.location = (o.location.x + offset[0], o.location.y + offset[1], o.location.z + offset[2])
        append_blend_collection("", os.path.splitext(fname)[0], added)
    gp_path = os.path.join(RAW, "stadium_glass_props.blend")
    bpy.ops.wm.save_as_mainfile(filepath=gp_path)
    print(f"[stadium_pack] saved editable {gp_path} ({os.path.getsize(gp_path)} bytes)")

    # 2. stadium_master.blend (all stadium assets laid out in catalog formation)
    clear_scene()
    all_files = [
        ("gantry_start.glb", (0.0, 0.0, 0.0)),
        ("grandstand.glb", (0.0, 8.0, 0.0)),
        ("glass_canopy_grandstand.glb", (10.0, 8.0, 0.0)),
        ("floodlight_tower.glb", (-8.0, 6.0, 0.0)),
        ("curb_segment.glb", (0.0, -5.0, 0.0)),
        ("barrier_led.glb", (4.0, -5.0, 0.0)),
        ("barrier_glass_led.glb", (9.0, -5.0, 0.0)),
        ("trophy_glass.glb", (14.0, -5.0, 0.0)),
        ("pennant_flag.glb", (16.5, -5.0, 0.0)),
        ("finish_tape.glb", (21.0, -5.0, 0.0)),
        ("scoreboard_tower.glb", (-6.0, -6.0, 0.0)),
    ]
    for fname, offset in all_files:
        fp = os.path.join(OUT, fname)
        if not os.path.isfile(fp):
            continue
        before = set(bpy.data.objects)
        bpy.ops.import_scene.gltf(filepath=fp)
        added = [o for o in bpy.data.objects if o not in before]
        for o in added:
            if o.parent is None:
                o.location = (o.location.x + offset[0], o.location.y + offset[1], o.location.z + offset[2])
        append_blend_collection("", os.path.splitext(fname)[0], added)
    ms_path = os.path.join(RAW, "stadium_master.blend")
    bpy.ops.wm.save_as_mainfile(filepath=ms_path)
    print(f"[stadium_pack] saved editable {ms_path} ({os.path.getsize(ms_path)} bytes)")


def main() -> None:
    os.makedirs(OUT, exist_ok=True)
    os.makedirs(RAW, exist_ok=True)
    build_gantry_start()
    build_grandstand()
    build_floodlight_tower()
    build_curb_segment()
    build_barrier_led()
    build_glass_canopy_grandstand()
    build_barrier_glass_led()
    build_trophy_glass()
    build_pennant_flag()
    build_finish_tape()
    build_scoreboard_tower()
    build_mondo_textures()
    save_master_blends()
    print("[stadium_pack] ALL DONE ->", OUT)


if __name__ == "__main__":
    main()
