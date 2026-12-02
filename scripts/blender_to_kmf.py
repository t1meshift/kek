"""Export a kek model, static or animated, straight from Blender to KMF version 2.

Runs inside Blender. Headless, on a saved file:

    PATH=/usr/bin:/bin blender --background art/grunt.blend \\
        --python <kek>/scripts/blender_to_kmf.py -- assets/grunt.kmf [--collection kek_grunt]

or through the Blender MCP, on the open file:

    import runpy
    k = runpy.run_path("<kek>/scripts/blender_to_kmf.py")
    k["export"]("/abs/assets/grunt.kmf", collection="kek_grunt")

(A clean PATH because a pyenv or uv python3 found first on PATH can become
Blender's Python prefix, and then `struct` and `math` fail to import.)

What it takes, in the conventions of docs/animation.md:

- the collection `kek_<name>` (or --collection): every mesh object in it is a
  part, merged into one model; an armature in it is the rig;
- frame 0 is the rest pose; then one clip per Action with a `kek_fps` custom
  property (all Actions if none has one), sorted by name: the Action's name
  is the clip's, its frame range the clip's frames, `kek_fps` its rate
  (default the scene's) and `kek_loop` whether it loops (default true);
- pose markers in an Action are the clip's events, at frame - frame_start;
- empties named `tag_<name>` in the collection are the tags, at most 8: their
  world matrix on every frame, scale divided out. What hangs on one is
  modelled at the origin of its own file, with the empty's axes: on a tag
  whose empty is unrotated, Blender's -Y (kek's +Z) is the way it points;
- faces with a material named `pal_<N>` are palette index N; faces with a
  material whose Image Texture feeds it are textured from that one image,
  written next to the model as `<image name>.kif`. One image per model;
- `kek_floor = False` on the collection skips the floor check, for a model
  that does not stand, like one held on a tag.

It converts Blender's right-handed Z-up space to kek's left-handed Y-up one
(kek = -x, z, -y: the model's front, Blender's -Y, faces kek's +Z),
reverses the winding to match, flips V, and refuses texture pixels that are
not exactly palette colours. It warns when a frame goes below the origin, the
floor a model stands on. Errors are raised as KekExportError with a message
that says what to change.
"""

import struct
import sys
from pathlib import Path

import bpy

_HERE = Path(__file__).resolve().parent
if str(_HERE) not in sys.path:
    sys.path.insert(0, str(_HERE))
from bmp_to_kif import ENGINE_PALETTE_888, save_kif  # noqa: E402
from kek_palette import PaletteError, load_palette  # noqa: E402

KMDL_HEADER = struct.Struct("<4sHHHHHHHBx")
KMDL_ANIM = struct.Struct("<HHHH")
KMDL_VERTEX = struct.Struct("<fff")
KMDL_UV = struct.Struct("<ff")
KMDL_FACE_VERTEX = struct.Struct("<HHH")
KMDL_CLIP = struct.Struct("<16sHHfBxHHxx")
KMDL_EVENT = struct.Struct("<16sHxx")
KMDL_TAG = struct.Struct("<16s")
KMDL_TAG_FRAME = struct.Struct("<3f9f")
assert KMDL_HEADER.size == 20 and KMDL_ANIM.size == 8 and KMDL_CLIP.size == 32 and KMDL_EVENT.size == 20
assert KMDL_TAG.size == 16 and KMDL_TAG_FRAME.size == 48
TAGS_MAX = 8

FLAG_FACE_COLORS = 1
FLAG_TEXTURE = 2
CLIP_LOOP = 1
NONE = 0xFFFF
UNTEXTURED_FACE_COLOUR = 15
FLOOR_TOLERANCE = 0.005


class KekExportError(Exception):
    pass


def _palette_index(name):
    if not name.startswith("pal_"):
        return None
    digits = ""
    for ch in name[4:]:
        if not ch.isdigit():
            break
        digits += ch
    if not digits:
        return None
    n = int(digits)
    if n > 255:
        raise KekExportError("material %r names palette index %d, past 255" % (name, n))
    return n


def _material_image(mat):
    if mat is None or not mat.node_tree:
        return None
    for node in mat.node_tree.nodes:
        if node.type == "TEX_IMAGE" and node.image is not None:
            return node.image
    return None


def _name16(name, what):
    raw = name.encode("utf-8")
    if len(raw) > 15:
        raise KekExportError("%s name %r is longer than 15 bytes" % (what, name))
    return raw.ljust(16, b"\0")


def _find_collection(name):
    if name:
        coll = bpy.data.collections.get(name)
        if coll is None:
            raise KekExportError("no collection %r; collections: %s" % (name, [c.name for c in bpy.data.collections]))
        return coll
    found = [c for c in bpy.data.collections if c.name.startswith("kek_")]
    if len(found) != 1:
        raise KekExportError("say which collection with --collection; kek_ collections: %s" % [c.name for c in found])
    return found[0]


def _clip_actions():
    acts = [a for a in bpy.data.actions if "kek_fps" in a]
    if not acts:
        acts = list(bpy.data.actions)
    return sorted(acts, key=lambda a: a.name)


def _kek(v):
    """Blender (x, y, z), right-handed Z up, to kek's left-handed Y up."""
    return (-v.x, v.z, -v.y)


def _sample(parts, depsgraph):
    """Every part's vertices in kek space, in part order."""
    out = []
    for o in parts:
        ev = o.evaluated_get(depsgraph)
        me = ev.to_mesh()
        mw = ev.matrix_world
        out.extend(_kek(mw @ v.co) for v in me.vertices)
        ev.to_mesh_clear()
    return out


def _kek_tag(mw):
    """An empty's world matrix as a kek tag: position and a row-major rotation.

    Points go to kek by K = (-x, z, -y), a reflection; the empty's rotation R
    (its scale divided out) is in Blender's space, so in kek's it is
    K R K^T, which is a rotation again: a point p in the tag's own kek space
    is K R K^T p from the tag. A model built in Blender at the origin, axes as
    the empty's, and exported like any other lands on the tag that way."""
    loc, rot, _scale = mw.decompose()
    r = rot.to_matrix()           # orthonormal, scale gone
    k = ((-1, 0, 0), (0, 0, 1), (0, -1, 0))
    # K R K^T, entry (i, j) = sum over a, b of K[i][a] R[a][b] K[j][b].
    out = [sum(k[i][a] * r[a][b] * k[j][b] for a in range(3) for b in range(3)) for i in range(3) for j in range(3)]
    return _kek(loc), out


def _tag_objects(coll):
    tags = sorted((o for o in coll.all_objects if o.type == "EMPTY" and o.name.startswith("tag_")),
                  key=lambda o: o.name)
    if len(tags) > TAGS_MAX:
        raise KekExportError("collection %r has %d tag_ empties, %s; a model has at most %d"
                             % (coll.name, len(tags), [o.name for o in tags], TAGS_MAX))
    for o in tags:
        if not o.name[4:]:
            raise KekExportError("empty %r has no name after tag_" % o.name)
        _name16(o.name[4:], "tag")
    return tags


def _sample_tags(tags, depsgraph):
    return [_kek_tag(o.evaluated_get(depsgraph).matrix_world) for o in tags]


def _image_to_kif(image, path, palette=ENGINE_PALETTE_888):
    w, h = image.size
    if w & (w - 1) or h & (h - 1):
        raise KekExportError("texture %r is %dx%d; sides must be powers of two" % (image.name, w, h))
    lookup = {}
    for i, rgb in enumerate(palette):
        lookup.setdefault(rgb, i)
    px = list(image.pixels)
    out = bytearray(w * h)
    bad = 0
    for y in range(h):
        src_row = h - 1 - y            # Blender's rows start at the bottom
        for x in range(w):
            i = (src_row * w + x) * 4
            rgb = (round(px[i] * 255), round(px[i + 1] * 255), round(px[i + 2] * 255))
            idx = lookup.get(rgb)
            if idx is None:
                bad += 1
                idx = 0
            out[y * w + x] = idx
    if bad:
        raise KekExportError("texture %r has %d pixels that are not palette colours" % (image.name, bad))
    save_kif(Path(path), w, h, out)


def _resolve_palette(palette):
    if palette is None:
        return ENGINE_PALETTE_888
    if isinstance(palette, (str, Path)):
        try:
            return load_palette(palette)
        except (OSError, ValueError, PaletteError) as ex:
            raise KekExportError("cannot load palette %r: %s" % (str(palette), ex))
    pal = [tuple(int(c) for c in entry) for entry in palette]
    if len(pal) != 256:
        raise KekExportError("palette must have 256 entries, got %d" % len(pal))
    return pal


def export(out_path, collection=None, uv_layer=None, palette=None, report=print):
    """Writes out_path (.kmf) and, if textured, its .kif beside it. Returns a summary dict."""
    out_path = Path(out_path)
    pal888 = _resolve_palette(palette)
    scene = bpy.context.scene
    coll = _find_collection(collection)
    if coll.name not in scene.collection.children and coll not in scene.collection.children_recursive:
        scene.collection.children.link(coll)
    parts = [o for o in coll.all_objects if o.type == "MESH" and not o.get("kek_skip")]
    if not parts:
        raise KekExportError("collection %r has no mesh objects" % coll.name)
    rigs = [o for o in coll.all_objects if o.type == "ARMATURE"]
    rig = rigs[0] if rigs else None
    if len(rigs) > 1:
        raise KekExportError("collection %r has %d armatures; one rig per model" % (coll.name, len(rigs)))
    tags = _tag_objects(coll)
    # A held thing is centred on its grip, not stood on a floor.
    floor = bool(coll.get("kek_floor", True))

    saved_frame = scene.frame_current
    saved_action = rig.animation_data.action if rig and rig.animation_data else None
    saved_pose = rig.data.pose_position if rig else None
    warnings = []

    try:
        # Topology and frame 0 from the rest pose.
        if rig:
            rig.data.pose_position = "REST"
        bpy.context.view_layer.update()
        depsgraph = bpy.context.evaluated_depsgraph_get()

        uvs, uv_index = [], {}
        faces = []          # (v0, v1, v2, uv0, uv1, uv2, colour, textured)
        image = None
        base = 0
        counts = []
        for o in parts:
            ev = o.evaluated_get(depsgraph)
            me = ev.to_mesh()
            me.calc_loop_triangles()
            layer = me.uv_layers.get(uv_layer) if uv_layer else me.uv_layers.active
            for t in me.loop_triangles:
                mat = o.material_slots[t.material_index].material if o.material_slots else None
                pal = _palette_index(mat.name) if mat else None
                img = None if pal is not None else _material_image(mat)
                if img is not None:
                    if image is None:
                        image = img
                    elif img != image:
                        raise KekExportError("two textures, %r and %r: one image per model" % (image.name, img.name))
                    if layer is None:
                        raise KekExportError("%s has a texture but no UV layer" % o.name)
                    ids = []
                    for li in t.loops:
                        u, v = layer.data[li].uv
                        key = (round(u, 6), round(1.0 - v, 6))
                        if key not in uv_index:
                            uv_index[key] = len(uvs)
                            uvs.append(key)
                        ids.append(uv_index[key])
                    colour, textured = UNTEXTURED_FACE_COLOUR, True
                else:
                    ids = [NONE, NONE, NONE]
                    colour = pal if pal is not None else UNTEXTURED_FACE_COLOUR
                    if pal is None:
                        warnings.append("%s: a face with material %r, neither pal_<N> nor textured, drawn as %d"
                                        % (o.name, mat.name if mat else None, colour))
                    textured = False
                a, b, c = (base + i for i in t.vertices)
                # Reversed with the mirror into kek's handedness.
                faces.append((a, c, b, ids[0], ids[2], ids[1], colour, textured))
            counts.append(len(me.vertices))
            base += len(me.vertices)
            ev.to_mesh_clear()
        frames = [_sample(parts, depsgraph)]
        tag_frames = [_sample_tags(tags, depsgraph)]
        if rig:
            rig.data.pose_position = "POSE"

        clips, events = [], []
        if rig:
            if rig.animation_data is None:
                rig.animation_data_create()
            for act in _clip_actions():
                rig.animation_data.action = act
                if getattr(rig.animation_data, "action_slot", None) is None and getattr(act, "slots", None):
                    rig.animation_data.action_slot = act.slots[0]
                start, end = int(act.frame_range[0]), int(act.frame_range[1])
                first = len(frames)
                for f in range(start, end + 1):
                    scene.frame_set(f)
                    depsgraph = bpy.context.evaluated_depsgraph_get()
                    pose = _sample(parts, depsgraph)
                    tag_frames.append(_sample_tags(tags, depsgraph))
                    if len(pose) != len(frames[0]):
                        raise KekExportError("clip %r frame %d has %d vertices, the rest pose %d: "
                                             "parts must not change their geometry"
                                             % (act.name, f, len(pose), len(frames[0])))
                    low = min(p[1] for p in pose)
                    if floor and low < -FLOOR_TOLERANCE:
                        warnings.append("clip %r frame %d goes %.3f below the floor" % (act.name, f, -low))
                    frames.append(pose)
                marks = sorted(act.pose_markers, key=lambda m: m.frame)
                first_event = len(events)
                for m in marks:
                    rel = m.frame - start
                    if not 0 <= rel <= end - start:
                        raise KekExportError("marker %r in %r is outside its frames" % (m.name, act.name))
                    events.append((_name16(m.name, "event"), rel))
                fps = float(act.get("kek_fps", scene.render.fps / scene.render.fps_base))
                if not 0 < fps <= 1000:
                    raise KekExportError("clip %r has kek_fps %r; it must be in (0, 1000]" % (act.name, fps))
                loop = bool(act.get("kek_loop", True))
                clips.append((_name16(act.name, "clip"), first, end - start + 1, fps,
                              CLIP_LOOP if loop else 0, first_event, len(events) - first_event))
    finally:
        if rig:
            rig.data.pose_position = saved_pose
            if rig.animation_data:
                rig.animation_data.action = saved_action
        scene.frame_set(saved_frame)

    nverts = len(frames[0])
    for name, n in (("vertices", nverts), ("faces", len(faces)), ("UVs", len(uvs)), ("frames", len(frames))):
        if n > 0xFFFF:
            raise KekExportError("too many %s: %d, past 65535" % (name, n))
    if floor and min(p[1] for p in frames[0]) < -FLOOR_TOLERANCE:
        warnings.append("the rest pose goes below the floor: put the origin at the feet")

    tex_name = b""
    if image is not None:
        kif = out_path.with_name(image.name.rsplit(".", 1)[0] + ".kif")
        if len(kif.stem) > 8:
            # Plain DOS has 8.3 names and cuts a longer one at 8 when it is
            # opened: the file then has to be on the disk under that name.
            warnings.append("texture %s is not an 8.3 name; on DOS copy it as %s.KIF or rename the image"
                            % (kif.name, kif.stem[:8].upper()))
        _image_to_kif(image, kif, palette=pal888)
        tex_name = kif.name.encode("utf-8") + b"\0"
        if len(tex_name) > 255:
            raise KekExportError("texture name too long")
    flags = FLAG_FACE_COLORS | (FLAG_TEXTURE if image is not None else 0)

    blob = bytearray()
    blob += KMDL_HEADER.pack(b"KMDL", 2, flags, nverts, len(faces), 0, len(uvs), 0, len(tex_name))
    blob += KMDL_ANIM.pack(len(frames), len(clips), len(events), len(tags))
    blob += tex_name
    for p in frames[0]:
        blob += KMDL_VERTEX.pack(*p)
    for u, v in uvs:
        blob += KMDL_UV.pack(u, v)
    for a, b, c, ua, ub, uc, _colour, _tex in faces:
        for vi, ui in ((a, ua), (b, ub), (c, uc)):
            blob += KMDL_FACE_VERTEX.pack(vi, NONE, ui)
    blob += bytes(f[6] for f in faces)
    for frame in frames[1:]:
        for p in frame:
            blob += KMDL_VERTEX.pack(*p)
    for c in clips:
        blob += KMDL_CLIP.pack(*c)
    for name, frame in events:
        blob += KMDL_EVENT.pack(name, frame)
    for o in tags:
        blob += KMDL_TAG.pack(_name16(o.name[4:], "tag"))
    for frame in tag_frames:
        for position, rotation in frame:
            blob += KMDL_TAG_FRAME.pack(*position, *rotation)
    out_path.write_bytes(bytes(blob))

    summary = {
        "kmf": str(out_path), "bytes": len(blob), "parts": len(parts), "vertices": nverts,
        "triangles": len(faces), "textured_triangles": sum(1 for f in faces if f[7]),
        "uvs": len(uvs), "frames": len(frames), "texture": tex_name[:-1].decode() if tex_name else None,
        "clips": [(c[0].rstrip(b"\0").decode(), c[1], c[2], c[3], bool(c[4] & CLIP_LOOP)) for c in clips],
        "events": [(n.rstrip(b"\0").decode(), f) for n, f in events],
        "tags": [o.name[4:] for o in tags],
        "warnings": warnings,
    }
    for w in warnings:
        report("warning: " + w)
    return summary


def _main():
    argv = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []
    if not argv or argv[0].startswith("-"):
        print("usage: blender --background FILE.blend --python blender_to_kmf.py -- OUT.kmf "
              "[--collection NAME] [--uv LAYER] [--palette FILE]")
        sys.exit(2)
    out = argv[0]
    coll = argv[argv.index("--collection") + 1] if "--collection" in argv else None
    uv = argv[argv.index("--uv") + 1] if "--uv" in argv else None
    pal = argv[argv.index("--palette") + 1] if "--palette" in argv else None
    try:
        s = export(out, collection=coll, uv_layer=uv, palette=pal)
    except KekExportError as ex:
        print("error: %s" % ex)
        sys.exit(1)
    print("exported %s: %d triangles (%d textured), %d vertices, %d frames, %d clips, %d bytes"
          % (s["kmf"], s["triangles"], s["textured_triangles"], s["vertices"], s["frames"], len(s["clips"]), s["bytes"]))
    for c in s["clips"]:
        print("  clip %-15s frames %d..%d at %g fps%s" % (c[0], c[1], c[1] + c[2] - 1, c[3], ", loops" if c[4] else ""))
    for e in s["events"]:
        print("  event %-14s on clip frame %d" % e)
    for t in s["tags"]:
        print("  tag %s" % t)


if __name__ == "__main__":
    _main()
