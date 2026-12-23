# SPDX-License-Identifier: AGPL-3.0-only
# Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
# Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
"""Synthetic test assets for the material import paths (the Materials tab round, 2026-11-09).

Writes into the folder given as argv[1]:
  sg_scalar.gltf     a cube with KHR_materials_pbrSpecularGlossiness, factors only: a gold metal
                     (black diffuse, gold specular, gloss 0.8) and a red plastic (red diffuse, 4%
                     grey specular, gloss 0.5) on two primitives
  sg_textured.gltf   the same cube with a diffuse map (red/blue checker) and a spec/gloss map
                     (left half: gold specular, alpha 0.9; right half: 4% grey, alpha 0.3) — the
                     per-texel bake path
  mr_cube.gltf       the metallic-roughness equivalent of sg_scalar (the reference the conversion
                     must match: a gold metal + a red plastic)
  pbr_cube.obj/.mtl  an OBJ whose MTL uses the PBR extension (Pr / Pm) on one material and the
                     classic Ks / Ns on another, plus a map_Pm on a third
  tex_red.png        a flat red color map, tex_mask.png a black / white checker cutout, and
  tex_rough.png      a left-to-right roughness ramp — the Materials tab's texture slots
                     (tools/ikscripts/materials/textures.txt)
  overlay_dots.png   THE OVERLAYS' images (tools/ikscripts/materials/overlays.txt): dark blue discs
  overlay_mask.png   on transparency, a white makeup mask (diagonal bands in its alpha), and an
  overlay_bump.png   opaque height and an opaque normal map of domes — each a pattern over the
  overlay_normal.png whole UV square, so it shows on any zone of any figure. The normal map is
  overlay_normal_dx.png  OpenGL-style (green up the image); the _dx one is the same DirectX-style
  wall.obj           a flat wall facing the viewer, finely cut: what a normal map's convention and
                     a displacement are checked on (render/normal_convention.txt)
  ext_cube.gltf      the KHR material extensions (emissive strength, ior, specular, clearcoat,
                     sheen, iridescence, anisotropy, transmission + volume, texture transform)
                     on two materials — the wider material's import (materials/ext_cube.txt)
  showcase.gltf      THE VIEWPORT'S MATERIALS (2026-11-10): a row of six spheres on the floor —
                     Glass (transmission, a green volume tint), Velvet (sheen), Brushed (an
                     anisotropic metal), Iridescent (a thin film over a metal), CarPaint (a clear coat over
                     a red metallic) and Chalk (a rough diffuse, its Oren-Nayar roughness set
                     by the script) — what materials/showcase.txt looks at
  packed_cube.gltf   THE TEXTURE STORE (tools/ikscripts/materials/store.txt): a cube whose
  packed_mr.png      "Packed" material has a base color image INSIDE the file (a data URI) and a
                     metallic-roughness image BESIDE it (packed_mr.png: roughness, a left-to-right
                     ramp, in its green; metalness, the top half, in its blue) — the two kinds
                     of map a saved material cannot simply name a file for
  relocated.psm      two saved materials written by hand: one whose two maps are named at paths
  broken.psm         that do not exist while files of those names lie beside it (found by name),
                     and one that names a file that is nowhere
  materials.mtlx     MATERIALX documents (tools/ikscripts/materials/materialx.txt): three
  moved.mtlx         materials in one file — Painted (a tiled color image, roughness and
  broken.mtlx        metalness from the green and blue of packed_mr.png, a normal map through a
  inverted.mtlx      normalmap node, a coat), Glass (values only) and Speckled (its roughness a
  mtlx_pack/         procedural noise: nothing to carry, and said); a document whose image is
                     named at a path that does not exist while a file of that name lies beside
                     it; one that is not XML; one whose roughness is an image through an
                     `invert` node (a glossiness map: to be read inverted); and a folder with a
                     document that names its image through a fileprefix, the way published
                     material packs do
  preset_library/    SHADER PRESETS (tools/ikscripts/materials/shaderpreset.txt): a small content
                     library in the native figure format's layout — "Shader Presets/Test" with
                     a compressed whole surface (Painted Metal), a specular / glossiness one
                     with a glossiness map (Glossy Plastic), two partial presets (Tile 4x4,
                     Weave Normal), one whose map is nowhere, one of another shader and a
                     material preset that names no surface — and their maps under
                     "Runtime/Textures/Test Maps"
                     — and MATERIAL PRESETS (tools/ikscripts/materials/materialpreset.txt) in
                     "Material Presets/Test": a compressed look of three named surfaces (two
                     of the showcase's zones and one of no zone), a partial one (a tiling), one
                     whose map is nowhere, one of another renderer's settings alone, and a
                     hierarchical one of two nodes
Every buffer is a base64 data URI, every image a PNG data URI but packed_mr.png — one file each.
"""
import base64, json, math, struct, sys, zlib, os

out = sys.argv[1]
os.makedirs(out, exist_ok=True)

def png(width, height, rgba_rows):
    def chunk(tag, data):
        c = struct.pack('>I', len(data)) + tag + data
        return c + struct.pack('>I', zlib.crc32(tag + data) & 0xffffffff)
    raw = b''.join(b'\x00' + bytes(row) for row in rgba_rows)
    return (b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', width, height, 8, 6, 0, 0, 0)) +
            chunk(b'IDAT', zlib.compress(raw)) + chunk(b'IEND', b''))

def data_uri(mime, data):
    return f"data:{mime};base64," + base64.b64encode(data).decode('ascii')

# A unit cube: 24 vertices (4 per face, flat normals, one UV square per face), 12 triangles; split
# into two primitives (faces 0-2 and 3-5) so two materials show.
faces = [((0,0,1),(1,0,0),(0,1,0)), ((0,0,-1),(-1,0,0),(0,1,0)), ((1,0,0),(0,0,-1),(0,1,0)),
         ((-1,0,0),(0,0,1),(0,1,0)), ((0,1,0),(1,0,0),(0,0,-1)), ((0,-1,0),(1,0,0),(0,0,1))]
positions, normals, uvs, indices = [], [], [], []
for f, (n, u, v) in enumerate(faces):
    base = len(positions)
    for (su, sv), uv in zip([(-1,-1),(1,-1),(1,1),(-1,1)], [(0,1),(1,1),(1,0),(0,0)]):
        p = [0.5*n[i] + 0.5*su*u[i] + 0.5*sv*v[i] for i in range(3)]
        positions.append(p); normals.append(n); uvs.append(uv)
    indices += [base, base+1, base+2, base, base+2, base+3]

def accessor_blob():
    pos = b''.join(struct.pack('<fff', *p) for p in positions)
    nrm = b''.join(struct.pack('<fff', *n) for n in normals)
    uv = b''.join(struct.pack('<ff', *t) for t in uvs)
    idx = b''.join(struct.pack('<H', i) for i in indices)
    return pos, nrm, uv, idx

def gltf(materials, extension_used=None, images=None, textures=None, name='cube'):
    pos, nrm, uv, idx = accessor_blob()
    blob = pos + nrm + uv + idx
    views = [
        {"buffer": 0, "byteOffset": 0, "byteLength": len(pos)},
        {"buffer": 0, "byteOffset": len(pos), "byteLength": len(nrm)},
        {"buffer": 0, "byteOffset": len(pos)+len(nrm), "byteLength": len(uv)},
        {"buffer": 0, "byteOffset": len(pos)+len(nrm)+len(uv), "byteLength": len(idx)},
    ]
    mins = [min(p[i] for p in positions) for i in range(3)]
    maxs = [max(p[i] for p in positions) for i in range(3)]
    accessors = [
        {"bufferView": 0, "componentType": 5126, "count": len(positions), "type": "VEC3", "min": mins, "max": maxs},
        {"bufferView": 1, "componentType": 5126, "count": len(normals), "type": "VEC3"},
        {"bufferView": 2, "componentType": 5126, "count": len(uvs), "type": "VEC2"},
        {"bufferView": 3, "componentType": 5123, "count": 18, "type": "SCALAR", "byteOffset": 0},
        {"bufferView": 3, "componentType": 5123, "count": 18, "type": "SCALAR", "byteOffset": 36},
    ]
    doc = {
        "asset": {"version": "2.0", "generator": "PoseStudio material test"},
        "scene": 0, "scenes": [{"nodes": [0]}],
        "nodes": [{"mesh": 0, "name": name}],
        "meshes": [{"primitives": [
            {"attributes": {"POSITION": 0, "NORMAL": 1, "TEXCOORD_0": 2}, "indices": 3, "material": 0},
            {"attributes": {"POSITION": 0, "NORMAL": 1, "TEXCOORD_0": 2}, "indices": 4, "material": 1},
        ]}],
        "materials": materials,
        "buffers": [{"byteLength": len(blob), "uri": data_uri("application/octet-stream", blob)}],
        "bufferViews": views, "accessors": accessors,
    }
    if extension_used:
        doc["extensionsUsed"] = [extension_used]
    if images:
        doc["images"] = images
        doc["samplers"] = [{}]
        doc["textures"] = textures
    return doc

gold_spec = [1.0, 0.766, 0.336]
# sg_scalar: a gold metal (black diffuse, gold specular, glossy) + a red plastic (red diffuse, 4% spec, gloss 0.5)
sg_scalar = gltf([
    {"name": "Gold", "extensions": {"KHR_materials_pbrSpecularGlossiness": {
        "diffuseFactor": [0, 0, 0, 1], "specularFactor": gold_spec, "glossinessFactor": 0.8}}},
    {"name": "RedPlastic", "extensions": {"KHR_materials_pbrSpecularGlossiness": {
        "diffuseFactor": [0.8, 0.05, 0.05, 1], "specularFactor": [0.04, 0.04, 0.04], "glossinessFactor": 0.5}}},
], "KHR_materials_pbrSpecularGlossiness")
json.dump(sg_scalar, open(os.path.join(out, "sg_scalar.gltf"), "w"), indent=1)

# mr_cube: the metallic-roughness reference of the same two materials
mr = gltf([
    {"name": "Gold", "pbrMetallicRoughness": {"baseColorFactor": gold_spec + [1], "metallicFactor": 1.0, "roughnessFactor": 0.2}},
    {"name": "RedPlastic", "pbrMetallicRoughness": {"baseColorFactor": [0.8, 0.05, 0.05, 1], "metallicFactor": 0.0, "roughnessFactor": 0.5}},
])
json.dump(mr, open(os.path.join(out, "mr_cube.gltf"), "w"), indent=1)

# sg_textured: a 64x64 diffuse checker (red / blue) and a spec/gloss map: left half gold spec with
# gloss 0.9 (a metal), right half 4% grey with gloss 0.3 (a rough dielectric).
W = 64
def srgb8(c):  # linear -> sRGB byte
    c = max(0.0, min(1.0, c))
    e = c * 12.92 if c <= 0.0031308 else 1.055 * c ** (1/2.4) - 0.055
    return int(round(e * 255))
diffuse_rows, sg_rows = [], []
for y in range(W):
    drow, srow = [], []
    for x in range(W):
        checker = ((x // 16) + (y // 16)) % 2 == 0
        drow += [srgb8(0.8), srgb8(0.05), srgb8(0.05), 255] if checker else [srgb8(0.05), srgb8(0.05), srgb8(0.8), 255]
        if x < W // 2:
            srow += [srgb8(gold_spec[0]), srgb8(gold_spec[1]), srgb8(gold_spec[2]), int(0.9 * 255)]
        else:
            srow += [srgb8(0.04), srgb8(0.04), srgb8(0.04), int(0.3 * 255)]
    diffuse_rows.append(drow); sg_rows.append(srow)
images = [{"uri": data_uri("image/png", png(W, W, diffuse_rows)), "name": "diffuse"},
          {"uri": data_uri("image/png", png(W, W, sg_rows)), "name": "specgloss"}]
textures = [{"source": 0, "sampler": 0}, {"source": 1, "sampler": 0}]
sg_textured = gltf([
    {"name": "Mapped", "extensions": {"KHR_materials_pbrSpecularGlossiness": {
        "diffuseFactor": [1, 1, 1, 1], "diffuseTexture": {"index": 0},
        "specularFactor": [1, 1, 1], "glossinessFactor": 1.0, "specularGlossinessTexture": {"index": 1}}}},
    {"name": "Plain", "extensions": {"KHR_materials_pbrSpecularGlossiness": {
        "diffuseFactor": [0.2, 0.6, 0.2, 1], "specularFactor": [0.04, 0.04, 0.04], "glossinessFactor": 0.6}}},
], "KHR_materials_pbrSpecularGlossiness", images, textures)
json.dump(sg_textured, open(os.path.join(out, "sg_textured.gltf"), "w"), indent=1)

# pbr_cube.obj + .mtl: three materials over the six faces.
metal_png = png(8, 8, [[v for x in range(8) for v in ([255, 255, 255, 255] if x < 4 else [0, 0, 0, 255])] for _ in range(8)])
open(os.path.join(out, "metal_mask.png"), "wb").write(metal_png)
mtl = """# PBR extension + classic channels
newmtl PbrGold
Kd 1.000 0.766 0.336
Pr 0.25
Pm 1.0

newmtl ClassicPlastic
Kd 0.100 0.300 0.900
Ks 0.500 0.500 0.500
Ns 250

newmtl MappedMetal
Kd 0.8 0.8 0.8
Pm 1.0
map_Pm metal_mask.png
Pr 0.4
"""
open(os.path.join(out, "pbr_cube.mtl"), "w").write(mtl)
obj = ["mtllib pbr_cube.mtl"]
for p in positions:
    obj.append("v %.4f %.4f %.4f" % tuple(p))
for t in uvs:
    obj.append("vt %.4f %.4f" % (t[0], 1.0 - t[1]))
for n in normals:
    obj.append("vn %.1f %.1f %.1f" % tuple(n))
mats = ["PbrGold", "PbrGold", "ClassicPlastic", "ClassicPlastic", "MappedMetal", "MappedMetal"]
for f in range(6):
    obj.append("usemtl " + mats[f])
    i = f * 6
    for tri in (indices[i:i+3], indices[i+3:i+6]):
        obj.append("f " + " ".join(f"{k+1}/{k+1}/{k+1}" for k in tri))
open(os.path.join(out, "pbr_cube.obj"), "w").write("\n".join(obj) + "\n")

# --- Loose textures for the Materials tab's texture slots (tools/ikscripts/materials/textures.txt):
# a flat red color map, a black / white checker cutout, and a left-to-right roughness ramp.
size = 32
red_rows = [[200, 40, 40, 255] * size for _ in range(size)]
checker_rows = [sum(([255, 255, 255, 255] if ((x // 8) + (y // 8)) % 2 == 0 else [0, 0, 0, 255] for x in range(size)), [])
                for y in range(size)]
ramp_rows = [sum(([int(255 * x / (size - 1))] * 3 + [255] for x in range(size)), []) for _ in range(size)]
open(os.path.join(out, "tex_red.png"), "wb").write(png(size, size, red_rows))
open(os.path.join(out, "tex_mask.png"), "wb").write(png(size, size, checker_rows))
open(os.path.join(out, "tex_rough.png"), "wb").write(png(size, size, ramp_rows))

# --- Overlays (tools/ikscripts/materials/overlays.txt): images layered over a zone's maps. Each is
# a pattern over the WHOLE UV square, so it shows on any zone of any figure whatever its layout,
# and 512 square — smaller than a figure's maps, so the size mapping is exercised too.
#   overlay_dots.png    a transparent image with dark blue discs on a grid (the "ink")
#   overlay_mask.png    a WHITE image whose alpha is diagonal bands (a makeup mask: takes a tint)
#   overlay_bump.png    an opaque mid-grey height with a raised dome per grid cell
#   overlay_normal.png  an opaque flat normal map with the same domes as normals — OpenGL-style
#                       (green = up the image), as a normal map is taken to be; and
#   overlay_normal_dx.png  the same domes DirectX-style (green = down): the Flip Normal test's
osize, period, radius = 512, 64, 18.0
def disc(x, y, offset):
    """Distance from (x, y) to the nearest grid cell centre (the grid shifted by `offset`), in texels."""
    dx = ((x - offset) % period) - period / 2
    dy = ((y - offset) % period) - period / 2
    return math.hypot(dx, dy), dx, dy
dots, mask, bump, normal, normal_dx = [], [], [], [], []
for y in range(osize):
    drow, mrow, brow, nrow, xrow = [], [], [], [], []
    for x in range(osize):
        d, _, _ = disc(x, y, 0)
        a = max(0.0, min(1.0, radius - d))                      # a one-texel feathered edge
        drow += [20, 40, 160, int(255 * a + 0.5)]
        band = ((x + y) % 96) / 96.0                            # diagonal bands, a third of them painted
        ma = max(0.0, min(1.0, (0.33 - abs(band - 0.5)) * 24.0))
        mrow += [255, 255, 255, int(255 * ma + 0.5)]
        d2, dx, dy = disc(x, y, period // 2)                    # the relief sits BETWEEN the dots
        t = min(1.0, d2 / (radius * 1.2))
        dome = math.sqrt(max(0.0, 1.0 - t * t))                 # a hemisphere's height, 0 at its edge
        h = 128 + int(127 * dome) if t < 1.0 else 128
        brow += [h, h, h, 255]
        if t < 1.0:
            nx, ny = dx / (radius * 1.2), dy / (radius * 1.2)   # the hemisphere's normal (y DOWN the image)
            nz = math.sqrt(max(0.0, 1.0 - nx * nx - ny * ny))
            # DirectX: green is the lean DOWN the image (+ny); OpenGL: up it — the same byte turned over.
            xrow += [int(127.5 + 127.5 * nx), int(127.5 + 127.5 * ny), int(127.5 + 127.5 * nz), 255]
            nrow += [xrow[-4], 255 - xrow[-3], xrow[-2], 255]
        else:
            xrow += [128, 128, 255, 255]
            nrow += [128, 127, 255, 255]  # (255 - 128: the flat texel turned over with the rest)
    dots.append(drow); mask.append(mrow); bump.append(brow); normal.append(nrow); normal_dx.append(xrow)
open(os.path.join(out, "overlay_dots.png"), "wb").write(png(osize, osize, dots))
open(os.path.join(out, "overlay_mask.png"), "wb").write(png(osize, osize, mask))
open(os.path.join(out, "overlay_bump.png"), "wb").write(png(osize, osize, bump))
open(os.path.join(out, "overlay_normal.png"), "wb").write(png(osize, osize, normal))
open(os.path.join(out, "overlay_normal_dx.png"), "wb").write(png(osize, osize, normal_dx))

# wall.obj: a vertical square a metre on a side, facing +z, standing 20 cm over the floor, 64 x 64
# quads; u runs to the viewer's right and v up the wall, so an image shows on it upright. What a
# normal map's CONVENTION is checked on (tools/ikscripts/render/normal_convention.txt): lit from
# above, a dome reads as a dome or as a dent, and nothing about a flat wall is ambiguous.
wall_cells = 64
with open(os.path.join(out, "wall.obj"), "w") as f:
    f.write("o Wall\n")
    for j in range(wall_cells + 1):
        for i in range(wall_cells + 1):
            f.write("v %.6f %.6f 0.0\n" % (i / wall_cells - 0.5, j / wall_cells + 0.2))
    for j in range(wall_cells + 1):
        for i in range(wall_cells + 1):
            f.write("vt %.6f %.6f\n" % (i / wall_cells, j / wall_cells))
    f.write("vn 0 0 1\n")
    for j in range(wall_cells):
        for i in range(wall_cells):
            a = j * (wall_cells + 1) + i + 1
            b, c, d = a + 1, a + wall_cells + 2, a + wall_cells + 1
            f.write("f %d/%d/1 %d/%d/1 %d/%d/1 %d/%d/1\n" % (a, a, b, b, c, c, d, d))

# ext_cube: the KHR material extensions the glTF reader fills the wider material from — a glowing,
# coated, sheened, iridescent, anisotropic dielectric with a specular tint (Glow), and a tinted
# glass whose base map carries a KHR_texture_transform (Glass).
ext = gltf([
    {"name": "Glow", "pbrMetallicRoughness": {"baseColorFactor": [0.9, 0.9, 0.9, 1], "metallicFactor": 0.0, "roughnessFactor": 0.4},
     "emissiveFactor": [1.0, 0.5, 0.25],
     "extensions": {
         "KHR_materials_emissive_strength": {"emissiveStrength": 4.0},
         "KHR_materials_ior": {"ior": 1.33},
         "KHR_materials_specular": {"specularFactor": 0.5, "specularColorFactor": [1.0, 0.8, 0.6]},
         "KHR_materials_clearcoat": {"clearcoatFactor": 0.8, "clearcoatRoughnessFactor": 0.1},
         "KHR_materials_sheen": {"sheenColorFactor": [0.5, 0.5, 0.5], "sheenRoughnessFactor": 0.3},
         "KHR_materials_iridescence": {"iridescenceFactor": 0.7, "iridescenceIor": 1.3, "iridescenceThicknessMaximum": 400.0},
         "KHR_materials_anisotropy": {"anisotropyStrength": 0.5, "anisotropyRotation": 1.5707963}}},
    {"name": "Glass", "pbrMetallicRoughness": {"baseColorFactor": [1, 1, 1, 1], "metallicFactor": 0.0, "roughnessFactor": 0.05,
                                              "baseColorTexture": {"index": 0, "extensions": {"KHR_texture_transform": {"scale": [2.0, 3.0], "offset": [0.25, 0.5]}}}},
     "extensions": {
         "KHR_materials_transmission": {"transmissionFactor": 0.6},
         "KHR_materials_volume": {"thicknessFactor": 0.1, "attenuationColor": [0.2, 0.9, 0.3], "attenuationDistance": 0.5}}},
], None, images=[{"uri": data_uri("image/png", png(size, size, checker_rows))}], textures=[{"sampler": 0, "source": 0}])
ext["extensionsUsed"] = ["KHR_materials_emissive_strength", "KHR_materials_ior", "KHR_materials_specular", "KHR_materials_clearcoat",
                        "KHR_materials_sheen", "KHR_materials_iridescence", "KHR_materials_anisotropy", "KHR_materials_transmission",
                        "KHR_materials_volume", "KHR_texture_transform"]
json.dump(ext, open(os.path.join(out, "ext_cube.gltf"), "w"), indent=1)
# showcase.gltf: six UV spheres in a row on the floor, one material each — the viewport's
# rendering of the PBR layers (materials/showcase.txt shoots them with each layer on and off).
def sphere(cx, cy, cz, r, segments=48, rings=24):
    pos, nrm, uv, idx = [], [], [], []
    for j in range(rings + 1):
        v = j / rings
        theta = v * math.pi
        for i in range(segments + 1):
            u = i / segments
            phi = u * 2.0 * math.pi
            n = (math.sin(theta) * math.cos(phi), math.cos(theta), math.sin(theta) * math.sin(phi))
            pos.append((cx + r * n[0], cy + r * n[1], cz + r * n[2])); nrm.append(n); uv.append((u, v))
    for j in range(rings):
        for i in range(segments):
            a = j * (segments + 1) + i
            b = a + segments + 1
            idx += [a, a + 1, b, a + 1, b + 1, b]  # counter-clockwise seen from outside
    return pos, nrm, uv, idx

showcase_materials = [
    {"name": "Glass", "pbrMetallicRoughness": {"baseColorFactor": [1, 1, 1, 1], "metallicFactor": 0.0, "roughnessFactor": 0.02},
     "extensions": {"KHR_materials_transmission": {"transmissionFactor": 1.0}, "KHR_materials_ior": {"ior": 1.5},
                    "KHR_materials_volume": {"thicknessFactor": 0.5, "attenuationColor": [0.6, 0.9, 0.7], "attenuationDistance": 0.5}}},
    {"name": "Velvet", "pbrMetallicRoughness": {"baseColorFactor": [0.45, 0.03, 0.08, 1], "metallicFactor": 0.0, "roughnessFactor": 0.9},
     "extensions": {"KHR_materials_sheen": {"sheenColorFactor": [0.9, 0.5, 0.6], "sheenRoughnessFactor": 0.5}}},
    {"name": "Brushed", "pbrMetallicRoughness": {"baseColorFactor": [0.95, 0.93, 0.88, 1], "metallicFactor": 1.0, "roughnessFactor": 0.35},
     "extensions": {"KHR_materials_anisotropy": {"anisotropyStrength": 0.9, "anisotropyRotation": 0.0}}},
    {"name": "Iridescent", "pbrMetallicRoughness": {"baseColorFactor": [0.85, 0.85, 0.85, 1], "metallicFactor": 1.0, "roughnessFactor": 0.2},
     "extensions": {"KHR_materials_iridescence": {"iridescenceFactor": 1.0, "iridescenceIor": 1.3, "iridescenceThicknessMaximum": 400.0}}},
    {"name": "CarPaint", "pbrMetallicRoughness": {"baseColorFactor": [0.55, 0.02, 0.03, 1], "metallicFactor": 0.7, "roughnessFactor": 0.45},
     "extensions": {"KHR_materials_clearcoat": {"clearcoatFactor": 1.0, "clearcoatRoughnessFactor": 0.03}}},
    {"name": "Chalk", "pbrMetallicRoughness": {"baseColorFactor": [0.85, 0.82, 0.75, 1], "metallicFactor": 0.0, "roughnessFactor": 1.0}},
]
sc_pos, sc_nrm, sc_uv, sc_idx, sc_prims = [], [], [], [], []
for i, mat in enumerate(showcase_materials):
    p_, n_, u_, i_ = sphere((i - 2.5) * 1.1, 0.5, 0.0, 0.5)
    base = len(sc_pos)
    sc_prims.append((base, len(p_), len(sc_idx), len(i_)))
    sc_pos += p_; sc_nrm += n_; sc_uv += u_; sc_idx += [base + k for k in i_]
pos_b = b"".join(struct.pack("<fff", *q) for q in sc_pos)
nrm_b = b"".join(struct.pack("<fff", *q) for q in sc_nrm)
uv_b = b"".join(struct.pack("<ff", *q) for q in sc_uv)
idx_b = b"".join(struct.pack("<H", k) for k in sc_idx)
blob = pos_b + nrm_b + uv_b + idx_b
views = [{"buffer": 0, "byteOffset": 0, "byteLength": len(pos_b)},
         {"buffer": 0, "byteOffset": len(pos_b), "byteLength": len(nrm_b)},
         {"buffer": 0, "byteOffset": len(pos_b) + len(nrm_b), "byteLength": len(uv_b)},
         {"buffer": 0, "byteOffset": len(pos_b) + len(nrm_b) + len(uv_b), "byteLength": len(idx_b)}]
mins = [min(q[k] for q in sc_pos) for k in range(3)]
maxs = [max(q[k] for q in sc_pos) for k in range(3)]
accessors = [{"bufferView": 0, "componentType": 5126, "count": len(sc_pos), "type": "VEC3", "min": mins, "max": maxs},
             {"bufferView": 1, "componentType": 5126, "count": len(sc_nrm), "type": "VEC3"},
             {"bufferView": 2, "componentType": 5126, "count": len(sc_uv), "type": "VEC2"}]
prims = []
for m, (vbase, vcount, ibase, icount) in enumerate(sc_prims):
    accessors.append({"bufferView": 3, "componentType": 5123, "count": icount, "type": "SCALAR", "byteOffset": ibase * 2})
    prims.append({"attributes": {"POSITION": 0, "NORMAL": 1, "TEXCOORD_0": 2}, "indices": len(accessors) - 1, "material": m})
showcase = {
    "asset": {"version": "2.0", "generator": "PoseStudio material test"},
    "scene": 0, "scenes": [{"nodes": [0]}], "nodes": [{"mesh": 0, "name": "showcase"}],
    "meshes": [{"primitives": prims}], "materials": showcase_materials,
    "buffers": [{"byteLength": len(blob), "uri": data_uri("application/octet-stream", blob)}],
    "bufferViews": views, "accessors": accessors,
    "extensionsUsed": ["KHR_materials_transmission", "KHR_materials_ior", "KHR_materials_volume", "KHR_materials_sheen",
                       "KHR_materials_anisotropy", "KHR_materials_iridescence", "KHR_materials_clearcoat"],
}
json.dump(showcase, open(os.path.join(out, "showcase.gltf"), "w"), indent=1)

# packed_cube: a base color image inside the file, a packed metallic-roughness image beside it.
packed_rows = []
for y in range(W):
    row = []
    for x in range(W):
        row += [0, int(round(255 * x / (W - 1))), 255 if y < W // 2 else 0, 255]
    packed_rows.append(row)
open(os.path.join(out, "packed_mr.png"), "wb").write(png(W, W, packed_rows))
packed = gltf([
    {"name": "Packed", "pbrMetallicRoughness": {"baseColorFactor": [1, 1, 1, 1], "baseColorTexture": {"index": 0},
                                                "metallicFactor": 1.0, "roughnessFactor": 1.0, "metallicRoughnessTexture": {"index": 1}}},
    {"name": "Plain", "pbrMetallicRoughness": {"baseColorFactor": [0.2, 0.6, 0.2, 1], "metallicFactor": 0.0, "roughnessFactor": 0.6}},
], None, images=[{"uri": data_uri("image/png", png(W, W, diffuse_rows)), "name": "diffuse"}, {"uri": "packed_mr.png", "name": "packed"}],
    textures=[{"source": 0, "sampler": 0}, {"source": 1, "sampler": 0}], name='packed')
json.dump(packed, open(os.path.join(out, "packed_cube.gltf"), "w"), indent=1)

# Two saved materials whose maps are not where they say (the load's search: assets/assetstore.h).
def psm(name, textures):
    return {"format": "posestudio.material", "version": 1, "name": name,
            "material": {"roughness": 0.4, "textures": [{"slot": s, "source": p} for s, p in textures]}}
json.dump(psm("relocated", [("basecolor", "C:/nowhere/else/tex_red.png"), ("roughness", "gone/TEX_ROUGH.PNG")]),
          open(os.path.join(out, "relocated.psm"), "w"), indent=2)
json.dump(psm("broken", [("basecolor", "nowhere/absent_map.png")]), open(os.path.join(out, "broken.psm"), "w"), indent=2)

# MaterialX documents: the reader's in-app test.
open(os.path.join(out, "materials.mtlx"), "w").write("""<?xml version="1.0"?>
<materialx version="1.38" colorspace="lin_rec709">
  <nodegraph name="NG_painted">
    <tiledimage name="color" type="color3">
      <input name="file" type="filename" value="tex_red.png" colorspace="srgb_texture" />
      <input name="uvtiling" type="vector2" value="2.0, 2.0" />
    </tiledimage>
    <image name="packed" type="color3">
      <input name="file" type="filename" value="packed_mr.png" />
    </image>
    <extract name="rough" type="float">
      <input name="in" type="color3" nodename="packed" />
      <input name="index" type="integer" value="1" />
    </extract>
    <separate3 name="split" type="multioutput">
      <input name="in" type="color3" nodename="packed" />
    </separate3>
    <image name="nrm" type="vector3">
      <input name="file" type="filename" value="overlay_normal.png" />
    </image>
    <normalmap name="nmap" type="vector3">
      <input name="in" type="vector3" nodename="nrm" />
      <input name="scale" type="float" value="0.75" />
    </normalmap>
    <output name="out_color" type="color3" nodename="color" />
    <output name="out_rough" type="float" nodename="rough" />
    <output name="out_metal" type="float" nodename="split" output="outb" />
    <output name="out_normal" type="vector3" nodename="nmap" />
  </nodegraph>
  <standard_surface name="SR_painted" type="surfaceshader">
    <input name="base" type="float" value="1" />
    <input name="base_color" type="color3" nodegraph="NG_painted" output="out_color" />
    <input name="specular_roughness" type="float" nodegraph="NG_painted" output="out_rough" />
    <input name="metalness" type="float" nodegraph="NG_painted" output="out_metal" />
    <input name="normal" type="vector3" nodegraph="NG_painted" output="out_normal" />
    <input name="coat" type="float" value="0.5" />
    <input name="coat_roughness" type="float" value="0.1" />
  </standard_surface>
  <surfacematerial name="Painted" type="material">
    <input name="surfaceshader" type="surfaceshader" nodename="SR_painted" />
  </surfacematerial>

  <standard_surface name="SR_glass" type="surfaceshader">
    <input name="base" type="float" value="0" />
    <input name="specular_roughness" type="float" value="0.05" />
    <input name="specular_IOR" type="float" value="1.45" />
    <input name="transmission" type="float" value="1" />
    <input name="transmission_color" type="color3" value="0.6, 0.9, 0.7" />
  </standard_surface>
  <surfacematerial name="Glass" type="material">
    <input name="surfaceshader" type="surfaceshader" nodename="SR_glass" />
  </surfacematerial>

  <noise2d name="speckle" type="float" />
  <standard_surface name="SR_speckled" type="surfaceshader">
    <input name="base" type="float" value="1" />
    <input name="base_color" type="color3" value="0.2, 0.5, 0.8" />
    <input name="specular_roughness" type="float" nodename="speckle" />
    <input name="metalness" type="float" value="1" />
  </standard_surface>
  <surfacematerial name="Speckled" type="material">
    <input name="surfaceshader" type="surfaceshader" nodename="SR_speckled" />
  </surfacematerial>
</materialx>
""")
open(os.path.join(out, "moved.mtlx"), "w").write("""<?xml version="1.0"?>
<materialx version="1.38" fileprefix="../../../Images/">
  <image name="color" type="color3"><input name="file" type="filename" value="tex_red.png" /></image>
  <standard_surface name="Moved" type="surfaceshader">
    <input name="base" type="float" value="1" />
    <input name="base_color" type="color3" nodename="color" />
    <input name="specular_roughness" type="float" value="0.3" />
  </standard_surface>
</materialx>
""")
open(os.path.join(out, "broken.mtlx"), "w").write("<materialx version=\"1.38\"><standard_surface name=\"A\">")
# A glossiness map as the roughness: an image the document INVERTS (the slot's source is to say "read inverted").
open(os.path.join(out, "inverted.mtlx"), "w").write("""<?xml version="1.0"?>
<materialx version="1.38" colorspace="lin_rec709">
  <image name="gloss" type="float"><input name="file" type="filename" value="tex_rough.png" /></image>
  <invert name="rough" type="float"><input name="in" type="float" nodename="gloss" /></invert>
  <standard_surface name="Inverted" type="surfaceshader">
    <input name="base" type="float" value="1" />
    <input name="base_color" type="color3" value="0.5, 0.5, 0.5" />
    <input name="specular_roughness" type="float" nodename="rough" />
  </standard_surface>
</materialx>
""")
pack = os.path.join(out, "mtlx_pack")
os.makedirs(os.path.join(pack, "textures"), exist_ok=True)
open(os.path.join(pack, "textures", "pack_color.png"), "wb").write(open(os.path.join(out, "tex_mask.png"), "rb").read())
open(os.path.join(pack, "pack.mtlx"), "w").write("""<?xml version="1.0"?>
<materialx version="1.38" colorspace="lin_rec709" fileprefix="textures/">
  <nodegraph name="NG">
    <image name="color" type="color3"><input name="file" type="filename" value="pack_color.png" colorspace="srgb_texture" /></image>
    <output name="out" type="color3" nodename="color" />
  </nodegraph>
  <open_pbr_surface name="SR" type="surfaceshader">
    <input name="base_color" type="color3" nodegraph="NG" output="out" />
    <input name="specular_roughness" type="float" value="0.45" />
    <input name="coat_weight" type="float" value="0.8" />
  </open_pbr_surface>
  <surfacematerial name="Packed_Material" type="material">
    <input name="surfaceshader" type="surfaceshader" nodename="SR" />
  </surfacematerial>
</materialx>
""")
print("wrote", out)

# SHADER PRESETS (scene/shaderpresetfile.h; tools/ikscripts/materials/shaderpreset.txt): a small
# content library in the native figure format's own layout — presets under "Shader Presets",
# their maps under "Runtime/Textures", named by root-relative, percent-encoded URIs — written
# here, so the test needs no vendor content. A preset is the format's JSON document: the shader's
# definition in material_library, the preset's values as single-key tracks on "the selection's
# materials".
import gzip
import shutil

library = os.path.join(out, "preset_library")
textures = os.path.join(library, "Runtime", "Textures", "Test Maps")
presets = os.path.join(library, "Shader Presets", "Test")
os.makedirs(textures, exist_ok=True)
os.makedirs(presets, exist_ok=True)
for source, name in (("tex_red.png", "color.png"), ("tex_rough.png", "gloss.png"), ("overlay_normal.png", "weave normal.png")):
    shutil.copyfile(os.path.join(out, source), os.path.join(textures, name))

SHADER_DEFAULTS = {
    "Base Mixing": 0, "Metallic Weight": 0.0, "Diffuse Weight": 1.0, "Diffuse Roughness": 0.0, "Glossy Weight": 0.0,
    "Glossy Layered Weight": 1.0, "Glossy Color": [1.0, 1.0, 1.0], "Glossy Specular": [0.2313726, 0.2313726, 0.2313726],
    "Glossy Reflectivity": 0.5, "Glossy Roughness": 0.5, "Glossiness": 1.0, "Glossy Anisotropy": 0.0,
    "Glossy Anisotropy Rotations": 0.0, "Roughness Squared": True, "Share Glossy Inputs": True, "Refraction Weight": 0.0,
    "Refraction Index": 1.5, "Refraction Color": [1.0, 1.0, 1.0], "Refraction Roughness": 0.0, "Abbe": 0.0, "Thin Walled": False,
    "Transmitted Color": [0.0, 0.0, 0.0], "Transmitted Measurement Distance": 0.1, "Translucency Weight": 0.0,
    "Translucency Color": [1.0, 1.0, 1.0], "SSS Amount": 0.0, "Backscattering Weight": 0.0, "Backscattering Color": [1.0, 1.0, 1.0],
    "Backscattering Roughness": 0.5, "Metallic Flakes Weight": 0.0, "Metallic Flakes Color": [1.0, 1.0, 1.0],
    "Metallic Flakes Size": 0.001, "Top Coat Weight": 0.0, "Top Coat Color": [1.0, 1.0, 1.0], "Top Coat Roughness": 0.0,
    "Top Coat Glossiness": 1.0, "Top Coat Layering Mode": 0, "Reflectivity": 0.5, "Top Coat IOR": 1.5, "Top Coat Bump": 1.0,
    "Base Thin Film": 0.0, "Bump Strength": 1.0, "Normal Map": 1.0, "Displacement Strength": 1.0, "Minimum Displacement": -0.1,
    "Maximum Displacement": 0.1, "Cutout Opacity": 1.0, "Emission Color": [0.0, 0.0, 0.0], "Emission Temperature": 6500.0,
    "Luminance": 1500.0, "Luminance Units": 0, "Horizontal Tiles": 1.0, "Vertical Tiles": 1.0, "Horizontal Offset": 0.0,
    "Vertical Offset": 0.0, "Tags": "", "Render Priority": 3,
}


def preset_track(setting, leaf, value):
    path = "diffuse" if setting == "diffuse" else "extra/studio_material_channels/channels/" + setting.replace(" ", "%20")
    return {"url": "name://@selection#materials:?" + path + "/" + leaf, "keys": [[0, value]]}


def shader_preset(values=None, images=None, whole=True, kind="preset_shader", standard=True):
    """A preset's document. `whole`: it names every setting of the shader (a surface); else only
    `values` and `images` (a part of one). `standard` False: a definition without a base mixing
    mode — another shader."""
    values, images = values or {}, images or {}
    settings = dict(SHADER_DEFAULTS)
    if not standard:
        del settings["Base Mixing"]
    channels = [{"channel": {"id": name, "type": "float", "value": value}} for name, value in settings.items()]
    definition = {"id": "sphere", "diffuse": {"channel": {"id": "diffuse", "type": "float_color", "value": [0.7529412] * 3}},
                  "extra": [{"type": "studio_material_channels", "channels": channels}]}
    tracks = []
    if whole:
        dialed = dict(settings, diffuse=[0.7529412] * 3)
        dialed.update(values)
        for name, value in dialed.items():
            tracks.append(preset_track(name, "value", value))
            tracks.append(preset_track(name, "image_file", images.get(name)))
    else:
        tracks += [preset_track(name, "value", value) for name, value in values.items()]
        tracks += [preset_track(name, "image_file", image) for name, image in images.items()]
    return json.dumps({"file_version": "0.6.0.0", "asset_info": {"id": "/Shader%20Presets/Test/preset.duf", "type": kind},
                       "material_library": [definition],
                       "scene": {"materials": [{"url": "#sphere"}], "animations": tracks}}, indent=1)


MAPS = "/Runtime/Textures/Test%20Maps/"
# A whole surface, stored COMPRESSED (as most presets are): a rough red metal with a normal map, tiled twice.
# (mtime=0: a gzip header carries the time it was written, and the assets of two runs should be
# the same bytes — a folder of them can then be compared with an earlier one.)
with gzip.GzipFile(os.path.join(presets, "Painted Metal.duf"), "wb", mtime=0) as f:
    f.write(shader_preset({"Metallic Weight": 1.0, "Glossy Roughness": 0.3, "Normal Map": 1.5, "Horizontal Tiles": 2.0, "Vertical Tiles": 2.0},
                          {"diffuse": MAPS + "color.png", "Normal Map": MAPS + "weave%20normal.png"}).encode("utf-8"))
# Specular / glossiness with a GLOSSINESS map (read inverted, as a roughness map) under a clear coat with an index.
open(os.path.join(presets, "Glossy Plastic.duf"), "w").write(
    shader_preset({"Base Mixing": 1, "diffuse": [0.2, 0.4, 0.8], "Top Coat Weight": 1.0, "Top Coat Layering Mode": 2, "Top Coat IOR": 1.6,
                   "Top Coat Glossiness": 0.9}, {"Glossiness": MAPS + "gloss.png"}))
# Two PARTIAL presets: a tiling, and a normal map with its strength.
open(os.path.join(presets, "Tile 4x4.duf"), "w").write(
    shader_preset({"Horizontal Tiles": 4.0, "Vertical Tiles": 4.0, "Horizontal Offset": 0.0, "Vertical Offset": 0.0}, whole=False))
open(os.path.join(presets, "Weave Normal.duf"), "w").write(
    shader_preset({"Normal Map": 0.5}, {"Normal Map": MAPS + "weave%20normal.png"}, whole=False))
# A surface whose color map is nowhere; a preset of another shader; a material preset whose
# tracks name no surface (the selection's materials, with no zone: refused by both readers).
open(os.path.join(presets, "Missing Map.duf"), "w").write(shader_preset({}, {"diffuse": MAPS + "nowhere%20at%20all.png"}))
open(os.path.join(presets, "Other Shader.duf"), "w").write(shader_preset(standard=False))
open(os.path.join(presets, "Named Surfaces.duf"), "w").write(shader_preset(kind="preset_material"))


# MATERIAL PRESETS (tools/ikscripts/materials/materialpreset.txt): an object's NAMED surfaces —
# here the six spheres' zones of showcase.gltf — each a definition of its own in the
# material_library (a whole surface) or tracks alone (a partial one), in "Material Presets/Test".
material_presets = os.path.join(library, "Material Presets", "Test")
os.makedirs(material_presets, exist_ok=True)


def definition(id_, values=None, images=None):
    """A shader definition of the standard shader: its settings, `values` over the defaults, and
    `images` (setting -> map) on their channels."""
    values, images = values or {}, images or {}
    settings = dict(SHADER_DEFAULTS)
    settings.update({k: v for k, v in values.items() if k != "diffuse"})
    channels = []
    for name, value in settings.items():
        channel = {"id": name, "type": "float", "value": value}
        if name in images:
            channel["image_file"] = images[name]
        channels.append({"channel": channel})
    diffuse = {"id": "diffuse", "type": "float_color", "value": values.get("diffuse", [0.7529412] * 3)}
    if "diffuse" in images:
        diffuse["image_file"] = images["diffuse"]
    return {"id": id_, "diffuse": {"channel": diffuse}, "extra": [{"type": "studio_material_channels", "channels": channels}]}


def surface_track(node, zone, setting, leaf, value):
    """A track on one named surface: `name://@selection#materials/<zone>:?…` for a plain preset
    (node None), `<node>#materials/<zone>:?…` for a hierarchical one."""
    path = "diffuse" if setting == "diffuse" else "extra/studio_material_channels/channels/" + setting.replace(" ", "%20")
    head = "name://@selection" if node is None else node
    return {"url": head + "#materials/" + zone.replace(" ", "%20") + ":?" + path + "/" + leaf, "keys": [[0, value]]}


def material_preset(surfaces, tracks=(), kind="preset_material", nodes=None):
    """A material preset: `surfaces` is a list of (zone, definition, node or None) — each zone's
    scene material assigning it its definition — and `tracks` the settings set on top."""
    library_, materials = [], []
    for zone, defn, node in surfaces:
        library_.append(defn)
        material = {"url": "#" + defn["id"], "groups": [zone]}
        if node is not None:
            material["geometry"] = "#" + node + "-geometry"
        materials.append(material)
    scene = {"materials": materials, "animations": list(tracks)}
    if nodes is not None:
        scene["nodes"] = nodes
    return json.dumps({"file_version": "0.6.0.0", "asset_info": {"id": "/Material%20Presets/Test/preset.duf", "type": kind},
                       "material_library": library_, "scene": scene}, indent=1)


# A whole look, stored COMPRESSED: Velvet a blue cloth, Chalk a white surface under the red color
# map tiled twice, and a third surface ("Lantern") that is no zone of the scene's.
with gzip.GzipFile(os.path.join(material_presets, "Showcase Look.duf"), "wb", mtime=0) as f:
    f.write(material_preset([
        ("Velvet", definition("velvet", {"diffuse": [0.2, 0.4, 0.8], "Glossy Roughness": 0.8}), None),
        ("Chalk", definition("chalk", {"Horizontal Tiles": 2.0, "Vertical Tiles": 2.0}, {"diffuse": MAPS + "color.png"}), None),
        ("Lantern", definition("lantern", {"diffuse": [0.9, 0.8, 0.1]}), None),
    ]).encode("utf-8"))
# A PARTIAL preset: Chalk's tiling alone (its map and color are left as they are).
open(os.path.join(material_presets, "Chalk Tiles.duf"), "w").write(material_preset([], [
    surface_track(None, "Chalk", "Horizontal Tiles", "value", 4.0), surface_track(None, "Chalk", "Vertical Tiles", "value", 4.0)]))
# A surface whose color map is nowhere: its slot is EMPTIED and the map counted.
open(os.path.join(material_presets, "Missing Map.duf"), "w").write(material_preset([], [
    surface_track(None, "Brushed", "diffuse", "image_file", MAPS + "nowhere%20at%20all.png")]))
# A preset of surfaces that set nothing a PoseStudio material reads (another renderer's settings).
open(os.path.join(material_presets, "Old Renderer.duf"), "w").write(material_preset([], [
    {"url": "name://@selection#materials/Glass:?extra/studio_material_channels/channels/Ambient%20Strength/value", "keys": [[0, 0.5]]}]))
# A HIERARCHICAL preset: its root (the object it was saved from) sets CarPaint green, a second
# node ("Gadget": something the object wore) sets Iridescent black and Chalk yellow — a node no
# object in the scene is named, which takes a target only where no earlier node took it.
hier_nodes = [
    {"id": "showcase", "url": "name://@selection:", "geometries": [{"id": "showcase-geometry"}]},
    {"id": "Gadget", "url": "name://@selection/Gadget:", "parent": "#showcase", "geometries": [{"id": "Gadget-geometry"}]},
]
open(os.path.join(material_presets, "Hierarchy.duf"), "w").write(material_preset([
    ("CarPaint", definition("carpaint", {"diffuse": [0.1, 0.7, 0.1], "Metallic Weight": 0.0}), "showcase"),
    ("Iridescent", definition("gadget_iridescent", {"diffuse": [0.02, 0.02, 0.02]}), "Gadget"),
    ("Chalk", definition("gadget_chalk", {"diffuse": [0.9, 0.85, 0.1]}), "Gadget"),
], kind="preset_hierarchical_material", nodes=hier_nodes))
