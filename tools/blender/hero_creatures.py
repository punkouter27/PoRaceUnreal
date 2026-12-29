"""Stylized hero mesh for sideline audience_worm3 spectators, built in headless Blender 5.3.

    "C:\\Program Files\\Blender Foundation\\Blender 5.3\\blender.exe" -b --factory-startup -P tools/blender/hero_creatures.py

Outputs:
    Content/Art/Exports/Stadium/audience_worm3_hero.glb   (unit capsule shell, origin centered, visual only)
    Content/Art/Raw/audience_worm3_hero.blend             (editable master Blender scene)

Visual only — MuJoCo remains the sole physics authority for audience_worm3.
"""

from __future__ import annotations

import os

import bpy

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
OUT = os.path.join(ROOT, "Content", "Art", "Exports", "Stadium")
RAW = os.path.join(ROOT, "Content", "Art", "Raw")


def make_mat(name: str, rgba=(0.5, 0.5, 0.5, 1.0), metallic=0.0, roughness=0.4, emit=None, emit_strength=0.0):
    m = bpy.data.materials.new(name)
    m.use_nodes = True
    bsdf = m.node_tree.nodes.get("Principled BSDF")
    bsdf.inputs["Base Color"].default_value = rgba
    bsdf.inputs["Metallic"].default_value = metallic
    bsdf.inputs["Roughness"].default_value = roughness
    if emit is not None and emit_strength > 0.0:
        if "Emission Color" in bsdf.inputs:
            bsdf.inputs["Emission Color"].default_value = (*emit[:3], 1.0)
        if "Emission Strength" in bsdf.inputs:
            bsdf.inputs["Emission Strength"].default_value = emit_strength
    m.diffuse_color = rgba
    return m


def build_audience_worm3_hero() -> None:
    os.makedirs(OUT, exist_ok=True)
    os.makedirs(RAW, exist_ok=True)
    bpy.ops.wm.read_factory_settings(use_empty=True)

    shell_mat = make_mat("WormShell", (0.12, 0.72, 0.52, 1.0), metallic=0.25, roughness=0.34)
    belly_mat = make_mat("WormBelly", (0.08, 0.24, 0.26, 1.0), metallic=0.15, roughness=0.55)
    trim_mat = make_mat("WormTrim", (0.18, 0.96, 0.80, 1.0), emit=(0.18, 0.96, 0.80), emit_strength=4.5)
    visor_mat = make_mat("WormVisor", (0.98, 0.78, 0.16, 1.0), emit=(0.98, 0.78, 0.16), emit_strength=6.0)
    joint_mat = make_mat("WormJoint", (0.14, 0.17, 0.21, 1.0), metallic=0.82, roughness=0.32)

    parts = []

    # Core tapered segmented armor capsule (normalized radius ~0.5, length ~1.0 along local Z so UE capsule scale works)
    bpy.ops.mesh.primitive_uv_sphere_add(segments=20, ring_count=12, radius=0.5, location=(0.0, 0.0, 0.0))
    core = bpy.context.active_object
    core.name = "worm_core"
    core.scale = (1.0, 0.92, 1.15)
    bpy.ops.object.transform_apply(scale=True)
    core.data.materials.append(shell_mat)
    parts.append(core)

    # Ribbed armor collars for crisp biomechanical silhouette
    for idx, z in enumerate((-0.34, 0.0, 0.34)):
        r = 0.51 if idx == 1 else 0.44
        bpy.ops.mesh.primitive_torus_add(
            major_radius=r,
            minor_radius=0.055,
            major_segments=20,
            minor_segments=8,
            location=(0.0, 0.0, z),
        )
        ring = bpy.context.active_object
        ring.name = f"worm_collar_{idx}"
        ring.data.materials.append(joint_mat if idx != 1 else trim_mat)
        parts.append(ring)

    # Ventral belly plate
    bpy.ops.mesh.primitive_cube_add(size=1.0, location=(0.0, -0.36, 0.0))
    belly = bpy.context.active_object
    belly.name = "worm_belly"
    belly.scale = (0.56, 0.22, 0.88)
    bpy.ops.object.transform_apply(scale=True)
    bev = belly.modifiers.new("bevel", "BEVEL")
    bev.width = 0.05
    bev.segments = 2
    bpy.ops.object.modifier_apply(modifier="bevel")
    belly.data.materials.append(belly_mat)
    parts.append(belly)

    # Glowing side telemetry stripes + dorsal crest
    for sx in (-0.43, 0.43):
        bpy.ops.mesh.primitive_cube_add(size=1.0, location=(sx, 0.06, 0.0))
        stripe = bpy.context.active_object
        stripe.name = f"worm_stripe_{sx}"
        stripe.scale = (0.06, 0.08, 0.82)
        bpy.ops.object.transform_apply(scale=True)
        stripe.data.materials.append(trim_mat)
        parts.append(stripe)

    bpy.ops.mesh.primitive_cube_add(size=1.0, location=(0.0, 0.42, 0.05))
    visor = bpy.context.active_object
    visor.name = "worm_visor"
    visor.scale = (0.48, 0.14, 0.22)
    bpy.ops.object.transform_apply(scale=True)
    visor.data.materials.append(visor_mat)
    parts.append(visor)

    # Subtle glowing eye dots on front hemisphere
    for sx in (-0.18, 0.18):
        bpy.ops.mesh.primitive_uv_sphere_add(segments=12, ring_count=8, radius=0.075, location=(sx, 0.40, 0.36))
        eye = bpy.context.active_object
        eye.name = f"worm_eye_{sx}"
        eye.data.materials.append(visor_mat)
        parts.append(eye)

    # Save editable master scene BEFORE joining so each part remains individually tweakable
    blend_path = os.path.join(RAW, "audience_worm3_hero.blend")
    bpy.ops.wm.save_as_mainfile(filepath=blend_path)
    print(f"[hero_creatures] saved editable {blend_path} ({os.path.getsize(blend_path)} bytes)")

    # Export joined normalized mesh as GLB
    bpy.ops.object.select_all(action="DESELECT")
    for p in parts:
        p.select_set(True)
    bpy.context.view_layer.objects.active = parts[0]
    bpy.ops.object.join()
    hero = bpy.context.active_object
    hero.name = "AudienceWorm3Hero"
    bpy.ops.object.transform_apply(location=False, rotation=True, scale=True)
    for poly in hero.data.polygons:
        poly.use_smooth = True

    glb_path = os.path.join(OUT, "audience_worm3_hero.glb")
    bpy.ops.export_scene.gltf(
        filepath=glb_path,
        use_selection=True,
        export_format="GLB",
        export_apply=True,
        export_yup=True,
        export_materials="EXPORT",
    )
    tris = sum(len(poly.vertices) - 2 for poly in hero.data.polygons)
    print(f"[hero_creatures] exported audience_worm3_hero.glb: {tris} tris ({os.path.getsize(glb_path)} bytes)")


if __name__ == "__main__":
    build_audience_worm3_hero()
