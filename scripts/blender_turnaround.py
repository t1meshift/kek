"""Texture a low-poly model from a turnaround sheet. Runs inside Blender.

A turnaround sheet is three views of the model side by side, each the same
width: front, side (seen from the model's left, Blender +X), back. Everything
on it is drawn to one scale, `scale` pixels per metre, with the model's z = 0
on row `base_row` of each view (rows counted from the top). Pixels are palette
colours; the projection samples the nearest pixel, so they stay exact.

Two functions, called through the Blender MCP or a background Blender:

    import runpy
    tt = runpy.run_path("<kek>/scripts/blender_turnaround.py")
    tt["make_template"]("head", "/abs/art/head_template.png", width=384, height=128,
                        scale=320, base_row=120)
    tt["project"]("head", "/abs/art/head_turnaround.png", "/abs/art/head_atlas.png",
                  size=64, scale=320, base_row=120, uv_layer="atlas")

make_template draws the model's silhouette in each view (grey, with the outline
darker) at exactly the sheet's scale and positions: paint the sheet over it,
by hand or from a generated image laid on top, and the projection lines up.

project fills a size x size atlas: for every texel it finds the triangle that
covers it in UV space, the point on the model, and the view that triangle
faces (front or back by the sign of its normal's y, side when x dominates,
the crown from front or back), and takes that view's pixel. Texels outside
every island copy their neighbours for two pixels, so seams do not sample the
background, and a point that rounds to a background pixel just outside a
silhouette takes the nearest painted one. Both sides of the model use the one
side view, so the model has to be symmetric where it matters. Returns how
many texels are covered.

A view shows only one colour where two surfaces overlap in it: in the side
view, a neck and the edge of the shoulders behind it, an arm and the torso.
Paint such places so that both surfaces can take the colour there, or keep
the two apart by height, as a neck's skin starting above the shoulder line.

The model's UVs (`uv_layer`) are the atlas layout: unwrap and pack first, and
check the unwrap with a checker texture in game_model_view before projecting.
"""

import bpy


def _triangles(obj, uv_layer):
    mesh = obj.data
    mesh.calc_loop_triangles()
    if uv_layer not in mesh.uv_layers:
        raise ValueError("%s has no UV layer %r; it has %s" % (obj.name, uv_layer, list(mesh.uv_layers.keys())))
    uvl = mesh.uv_layers[uv_layer].data
    world = obj.matrix_world
    out = []
    for t in mesh.loop_triangles:
        uvs = [tuple(uvl[l].uv) for l in t.loops]
        pos = [world @ mesh.vertices[v].co for v in t.vertices]
        normal = (world.to_3x3() @ t.normal).normalized()
        out.append((uvs, pos, normal))
    return out


def _objects(names):
    """One object name or several: a character's parts project into one atlas."""
    if isinstance(names, str):
        names = [names]
    missing = [n for n in names if n not in bpy.data.objects]
    if missing:
        raise ValueError("no such objects: %s" % missing)
    return [bpy.data.objects[n] for n in names]


def _view_of(n):
    # Tops and bottoms (a crown, a sole) are seen in no view square on; they
    # take the front or the back, whichever they lean towards.
    if abs(n.z) > 0.7:
        return "back" if n.y > 0 else "front"
    if abs(n.y) >= abs(n.x):
        return "front" if n.y < 0 else "back"
    return "side"


def _sheet_xy(view, p, view_w, scale, base_row):
    """Pixel (x, row from top) of a point in a view of the sheet."""
    row = base_row - p.z * scale
    if view == "front":   # seen from -Y: model's left (+X) on the right
        return view_w * 0.5 + p.x * scale, row
    if view == "side":    # seen from +X: model's front (-Y) on the left
        return view_w * 1.5 + p.y * scale, row
    return view_w * 2.5 - p.x * scale, row   # back, seen from +Y


def _load_rgb(path):
    img = bpy.data.images.load(path, check_existing=False)
    w, h = img.size
    px = list(img.pixels)
    bpy.data.images.remove(img)
    rows = []
    for y in range(h):            # Blender's rows start at the bottom
        src = (h - 1 - y) * w * 4
        rows.append([(round(px[src + i * 4] * 255), round(px[src + i * 4 + 1] * 255),
                      round(px[src + i * 4 + 2] * 255)) for i in range(w)])
    return rows, w, h


def _save_rgb(path, rows, w, h):
    img = bpy.data.images.new("kek_turnaround_out", w, h, alpha=False)
    flat = []
    for y in range(h):
        for r, g, b in rows[h - 1 - y]:
            flat.extend((r / 255.0, g / 255.0, b / 255.0, 1.0))
    img.pixels = flat
    img.filepath_raw = path
    img.file_format = "PNG"
    img.save()
    bpy.data.images.remove(img)


def _fill_triangle(rows, w, h, pts, colour):
    (x1, y1), (x2, y2), (x3, y3) = pts
    lo_x, hi_x = max(int(min(x1, x2, x3)), 0), min(int(max(x1, x2, x3)) + 1, w - 1)
    lo_y, hi_y = max(int(min(y1, y2, y3)), 0), min(int(max(y1, y2, y3)) + 1, h - 1)
    den = (y2 - y3) * (x1 - x3) + (x3 - x2) * (y1 - y3)
    if abs(den) < 1e-9:
        return
    for y in range(lo_y, hi_y + 1):
        for x in range(lo_x, hi_x + 1):
            px, py = x + 0.5, y + 0.5
            a = ((y2 - y3) * (px - x3) + (x3 - x2) * (py - y3)) / den
            b = ((y3 - y1) * (px - x3) + (x1 - x3) * (py - y3)) / den
            if a >= 0 and b >= 0 and a + b <= 1:
                rows[y][x] = colour


def make_template(obj_name, out_png, width=384, height=128, scale=320.0, base_row=120.0,
                  fill=(170, 170, 170), edge=(85, 85, 85), background=(0, 0, 0)):
    """Silhouettes of the model in the sheet's three views, for painting over.

    obj_name is one object or a list of them, posed as they will be projected."""
    view_w = width / 3.0
    rows = [[background] * width for _ in range(height)]
    for obj in _objects(obj_name):
        mesh = obj.data
        mesh.calc_loop_triangles()
        world = obj.matrix_world
        for view in ("front", "side", "back"):
            for t in mesh.loop_triangles:
                pts = [_sheet_xy(view, world @ mesh.vertices[v].co, view_w, scale, base_row) for v in t.vertices]
                _fill_triangle(rows, width, height, pts, fill)
    # Outline: a filled pixel next to an empty one.
    out = [r[:] for r in rows]
    for y in range(height):
        for x in range(width):
            if rows[y][x] == fill:
                for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1)):
                    xx, yy = x + dx, y + dy
                    if not (0 <= xx < width and 0 <= yy < height) or rows[yy][xx] != fill:
                        out[y][x] = edge
                        break
    # The base line and each view's centre, faint, as alignment guides.
    for x in range(width):
        if out[int(base_row)][x] == background:
            out[int(base_row)][x] = edge
    for c in (view_w * 0.5, view_w * 1.5, view_w * 2.5):
        for y in range(height):
            if out[y][int(c)] == background:
                out[y][int(c)] = edge
    _save_rgb(out_png, out, width, height)
    return {"template": out_png, "width": width, "height": height}


def project(obj_name, sheet_png, out_png, size=64, scale=320.0, base_row=120.0, uv_layer="atlas",
            bleed=2, background=(0, 0, 0)):
    """Bake the turnaround sheet into a size x size atlas along the model's UVs.

    obj_name is one object or a list of parts sharing the atlas; their UVs
    must not overlap."""
    sheet, sw, sh = _load_rgb(sheet_png)
    view_w = sw / 3.0
    tris = []
    for obj in _objects(obj_name):
        for uvs, pos, normal in _triangles(obj, uv_layer):
            tris.append((uvs, pos, _view_of(normal)))

    def sample(view, p):
        x, y = _sheet_xy(view, p, view_w, scale, base_row)
        x = min(max(int(x), 0), sw - 1)
        y = min(max(int(y), 0), sh - 1)
        if sheet[y][x] != background:
            return sheet[y][x]
        # A point on the silhouette's edge can round to a pixel just outside
        # it: take the nearest painted pixel within two.
        for r in (1, 2):
            for dy in range(-r, r + 1):
                for dx in range(-r, r + 1):
                    xx, yy = x + dx, y + dy
                    if 0 <= xx < sw and 0 <= yy < sh and sheet[yy][xx] != background:
                        return sheet[yy][xx]
        return sheet[y][x]

    atlas = [[None] * size for _ in range(size)]   # row 0 = the atlas's top
    covered = 0
    for ty in range(size):
        v = 1.0 - (ty + 0.5) / size
        for tx in range(size):
            u = (tx + 0.5) / size
            for uvs, pos, view in tris:
                (x1, y1), (x2, y2), (x3, y3) = uvs
                den = (y2 - y3) * (x1 - x3) + (x3 - x2) * (y1 - y3)
                if abs(den) < 1e-12:
                    continue
                a = ((y2 - y3) * (u - x3) + (x3 - x2) * (v - y3)) / den
                b = ((y3 - y1) * (u - x3) + (x1 - x3) * (v - y3)) / den
                c = 1.0 - a - b
                if a >= -1e-6 and b >= -1e-6 and c >= -1e-6:
                    p = pos[0] * a + pos[1] * b + pos[2] * c
                    atlas[ty][tx] = sample(view, p)
                    covered += 1
                    break
    for _ in range(bleed):
        nxt = [r[:] for r in atlas]
        for y in range(size):
            for x in range(size):
                if atlas[y][x] is None:
                    for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1)):
                        xx, yy = x + dx, y + dy
                        if 0 <= xx < size and 0 <= yy < size and atlas[yy][xx] is not None:
                            nxt[y][x] = atlas[yy][xx]
                            break
        atlas = nxt
    rows = [[c or (0, 0, 0) for c in r] for r in atlas]
    _save_rgb(out_png, rows, size, size)
    return {"atlas": out_png, "covered_texels": covered, "of": size * size}
