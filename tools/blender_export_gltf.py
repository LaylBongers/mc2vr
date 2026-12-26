"""Step A of the asset pipeline (docs/mod_assets.md): export a .blend's scene to a .glb with
Blender's built-in glTF exporter. Run by the build:

  blender -b --factory-startup <file.blend> --python tools/blender_export_gltf.py -- <out.glb>

Standard glTF (+Y up: glTF (x, y, z) = Blender (x, z, -y)); the asset packager (src/assets/gltf.cpp) undoes it. Only
geometry, normals, UVs and material names matter; options this Blender doesn't know are skipped, so
the script survives exporter option renames.
"""
import sys

try:
    import bpy
except ImportError:
    sys.exit("blender_export_gltf.py runs inside Blender: blender -b <file.blend> --python "
             "tools/blender_export_gltf.py -- <out.glb>")

OPTIONS = dict(export_format="GLB", export_yup=True, export_apply=True, export_normals=True,
               export_texcoords=True, export_tangents=False, export_materials="EXPORT",
               export_cameras=False, export_lights=False, export_animations=False,
               export_skins=False, export_morph=False, export_extras=False, use_selection=False)


def main():
    if "--" not in sys.argv or len(sys.argv) <= sys.argv.index("--") + 1:
        sys.exit("usage: blender -b <file.blend> --python blender_export_gltf.py -- <out.glb>")
    out = sys.argv[sys.argv.index("--") + 1]
    op = bpy.ops.export_scene.gltf
    known = {p.identifier for p in op.get_rna_type().properties}
    kw = {k: v for k, v in OPTIONS.items() if k in known}
    if op(filepath=out, **kw) != {"FINISHED"}:
        sys.exit(f"glTF export of {bpy.data.filepath} failed")
    print(f"exported {bpy.data.filepath} -> {out}")


try:
    main()
except SystemExit:
    raise
except Exception as e:      # Blender's --python keeps running after an exception: make it fatal
    print(f"error: {e}", file=sys.stderr)
    sys.exit(1)
