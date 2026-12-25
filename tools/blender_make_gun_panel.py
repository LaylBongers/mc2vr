"""Generates assets/models/gun_panel.blend (docs/gun_panels.md, docs/mod_assets.md): the in-world gun
panel, a flat 8 x 4 cm quad (2:1, the layer texture's 512 x 256), pivot at its centre.

  blender -b --factory-startup -noaudio --python tools/blender_make_gun_panel.py -- assets/models/gun_panel.blend

Axes (Blender = engine model axes): the quad lies in the XY plane, its front faces +Z (the shooter,
in the attach), +Y is the texture's top, +X its right as seen from the front. UVs (Blender's,
origin bottom left): (0, 0) bottom left .. (1, 1) top right, so the engine's (u, 1 - v) puts the
image's first row at the top. One material, `gun_panel` (mapped per model in the asset files,
assets/models/mc2vr_gun_panel_*.toml).
Run once; the .blend is the committed source (edit it in Blender afterwards, keeping the above).
"""
import sys

try:
    import bpy
except ImportError:
    sys.exit("runs inside Blender: blender -b --python tools/blender_make_gun_panel.py -- <out.blend>")

W, H = 0.08, 0.04  # metres


def main():
    if "--" not in sys.argv or len(sys.argv) <= sys.argv.index("--") + 1:
        sys.exit("usage: blender -b --factory-startup --python blender_make_gun_panel.py -- <out.blend>")
    out = sys.argv[sys.argv.index("--") + 1]
    bpy.ops.wm.read_factory_settings(use_empty=True)
    verts = [(-W / 2, -H / 2, 0.0), (W / 2, -H / 2, 0.0), (W / 2, H / 2, 0.0), (-W / 2, H / 2, 0.0)]
    mesh = bpy.data.meshes.new("gun_panel")
    mesh.from_pydata(verts, [], [(0, 1, 2, 3)])  # counter-clockwise seen from +Z: the front faces +Z
    mesh.update()
    uv = mesh.uv_layers.new(name="UVMap")
    for loop in mesh.loops:
        x, y, _ = verts[loop.vertex_index]
        uv.data[loop.index].uv = (0.0 if x < 0 else 1.0, 0.0 if y < 0 else 1.0)
    mesh.materials.append(bpy.data.materials.new("gun_panel"))
    obj = bpy.data.objects.new("gun_panel", mesh)
    bpy.context.scene.collection.objects.link(obj)
    bpy.ops.wm.save_as_mainfile(filepath=out)
    print(f"wrote {out}")


try:
    main()
except SystemExit:
    raise
except Exception as e:      # Blender's --python keeps running after an exception: make it fatal
    import traceback
    traceback.print_exc()
    sys.exit(f"blender_make_gun_panel.py: {e}")
