#!/usr/bin/env python3
"""Stand-in trees in Poly Haven's layout, only to test the converter and renderer without network."""
import json, sys
from pathlib import Path
import numpy as np
from PIL import Image, ImageDraw

out = Path(sys.argv[1])
rnd = np.random.default_rng(3)


def cylinder(radius, height, sides=64, rings=200):
    a, y = np.meshgrid(np.linspace(0, 2 * np.pi, sides + 1), np.linspace(0, height, rings + 1))
    r = radius * (1 - 0.8 * y / height)
    pos = np.stack([r * np.cos(a), y, r * np.sin(a)], -1).reshape(-1, 3)
    uv = np.stack([a / np.pi, y], -1).reshape(-1, 2)
    i = np.arange((sides + 1) * (rings + 1)).reshape(rings + 1, sides + 1)[:-1, :-1].ravel()
    tri = np.concatenate([np.stack([i, i + sides + 1, i + 1], 1), np.stack([i + 1, i + sides + 1, i + sides + 2], 1)])
    return pos, uv, tri


def cards(count, centre, spread, size):
    c = rnd.normal(0, 1, (count, 3))
    c = c / np.linalg.norm(c, axis=1, keepdims=True) * rnd.random((count, 1)) ** 0.4 * spread + centre
    right = rnd.normal(0, 1, (count, 3))
    right /= np.linalg.norm(right, axis=1, keepdims=True)
    up = np.cross(right, rnd.normal(0, 1, (count, 3)))
    up /= np.linalg.norm(up, axis=1, keepdims=True)
    corners = [(-1, -1), (1, -1), (-1, 1), (1, 1)]
    pos = np.stack([c + size * (x * right + y * up) for x, y in corners], 1).reshape(-1, 3)
    uv = np.tile([(0, 1), (1, 1), (0, 0), (1, 0)], (count, 1))
    b = np.arange(count)[:, None] * 4
    return pos, uv, np.concatenate([b + [0, 1, 2], b + [2, 1, 3]])


def write(asset, height, parts):
    d = out / asset
    (d / "textures").mkdir(parents=True, exist_ok=True)
    blob, views, accessors, prims, materials, images, include = b"", [], [], [], [], [], {}
    files = {}
    for m, (prefix, colour, (pos, uv, tri), leaf) in enumerate(parts):
        attr = {}
        for key, arr, typ, comp in (("POSITION", pos.astype(np.float32), "VEC3", 5126),
                                    ("TEXCOORD_0", uv.astype(np.float32), "VEC2", 5126),
                                    ("indices", tri.astype(np.uint32).ravel(), "SCALAR", 5125)):
            views.append({"buffer": 0, "byteOffset": len(blob), "byteLength": arr.nbytes})
            accessors.append({"bufferView": len(views) - 1, "componentType": comp, "count": len(arr), "type": typ})
            blob += arr.tobytes()
            attr[key] = len(accessors) - 1
        prims.append({"attributes": {k: attr[k] for k in ("POSITION", "TEXCOORD_0")}, "indices": attr["indices"],
                      "material": m})
        rel = {k: f"textures/{asset}_{prefix}_{k}_2k.jpg" for k in ("diff", "nor_gl", "arm")}
        noise = Image.effect_noise((256, 256), 50).resize((2048, 2048))
        Image.merge("RGB", [noise.point(lambda v, c=c: max(0, min(255, v - 128 + c))) for c in colour]).save(d / rel["diff"])
        Image.new("RGB", (2048, 2048), (128, 128, 255)).save(d / rel["nor_gl"])
        Image.new("RGB", (2048, 2048), (230, 210, 0)).save(d / rel["arm"])
        include.update({r: {"url": f"{asset}/{r}"} for r in rel.values()})
        images.append({"uri": rel["diff"]})
        materials.append({"pbrMetallicRoughness": {"baseColorTexture": {"index": m}}})
        if leaf:
            mask = Image.new("L", (2048, 2048), 0)
            draw = ImageDraw.Draw(mask)
            for _ in range(160):
                x, y = rnd.integers(100, 1800, 2)
                draw.ellipse([x, y, x + 200, y + 90], fill=255)
            mask.save(d / f"{prefix}_alpha.png")
            files[f"{prefix}_alpha"] = {"2k": {"png": {"url": f"{asset}/{prefix}_alpha.png"}}}
    (d / "model.bin").write_bytes(blob)
    include["model.bin"] = {"url": f"{asset}/model.bin"}
    gltf = {"asset": {"version": "2.0"}, "scene": 0, "scenes": [{"nodes": [0]}], "nodes": [{"mesh": 0}],
            "meshes": [{"primitives": prims}], "materials": materials, "images": images,
            "textures": [{"source": i} for i in range(len(images))], "buffers": [{"uri": "model.bin"}],
            "bufferViews": views, "accessors": accessors}
    (d / "model.gltf").write_text(json.dumps(gltf))
    files["gltf"] = {"2k": {"gltf": {"url": f"{asset}/model.gltf", "include": include}}}
    (d / "files.json").write_text(json.dumps(files))


bark, green = (100, 80, 60), (80, 125, 45)
write("jacaranda_tree", 10, [("trunk", bark, cylinder(0.4, 6), False),
                             ("leaves", green, cards(30000, (0, 7.5, 0), 3.6, 0.12), True)])
write("fir_sapling_medium", 11, [("branches", bark, cylinder(0.25, 11), False),
                                 ("twigs", (45, 90, 45), cards(30000, (0, 6.5, 0), 2.6, 0.12), True)])
write("fir_sapling", 4, [("branches", bark, cylinder(0.08, 4), False),
                         ("twigs", (60, 105, 45), cards(6000, (0, 2.8, 0), 1.1, 0.07), True)])
