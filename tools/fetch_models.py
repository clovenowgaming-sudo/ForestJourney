#!/usr/bin/env python3
"""Download CC0 scanned tree models from Poly Haven, simplify them for phones and pack their 2K textures.

Output: assets/models/tree{0,1,2}.fjm (broadleaf, pine, sapling) and assets/tex/tree*.fjt
Requires: numpy, scipy, meshoptimizer, pillow, etcpak, astc-encoder-py.
  python tools/fetch_models.py [--local-dir DIR] [--out ASSETS_DIR]
"""
import argparse, hashlib, io, json, struct, sys, time, urllib.request
from pathlib import Path

import numpy as np
import meshoptimizer
from PIL import Image
from scipy.sparse import coo_matrix
from scipy.sparse.csgraph import connected_components

from fetch_assets import SIZE, mips, astc_blocks, etc2_blocks, write_fjt

# slot -> (Poly Haven asset, height in metres in the game)
TREES = [("jacaranda_tree", 10.5), ("fir_sapling_medium", 11.0), ("fir_sapling", 4.2)]
# (total triangle budget, foliage share, largest allowed leaf card enlargement)
LODS = [(9000, 0.7, 2.0), (1800, 0.7, 3.5)]
# Foliage lying below this fraction of the tree height is ground litter in the scan, not crown.
LITTER_HEIGHT = 0.08


def download(url, local, md5=None):
    if local:
        return (local / url).read_bytes()
    for attempt in range(5):
        try:
            req = urllib.request.Request(url, headers={"User-Agent": "ForestJourney-build/1.0"})
            with urllib.request.urlopen(req, timeout=600) as r:
                data = r.read()
            if md5 and hashlib.md5(data).hexdigest() != md5:
                raise IOError("checksum mismatch")
            return data
        except Exception as e:
            print(f"  attempt {attempt + 1} failed: {e}", file=sys.stderr)
            time.sleep(3 * 2 ** attempt)
    sys.exit(f"Could not download {url}")


def node_matrix(n):
    if "matrix" in n:
        return np.array(n["matrix"], float).reshape(4, 4).T
    x, y, z, w = n.get("rotation", [0, 0, 0, 1])
    r = np.array([[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
                  [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
                  [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]])
    m = np.eye(4)
    m[:3, :3] = r * np.array(n.get("scale", [1, 1, 1]))
    m[:3, 3] = n.get("translation", [0, 0, 0])
    return m


def accessor(g, blob, index):
    a = g["accessors"][index]
    view = g["bufferViews"][a["bufferView"]]
    dtype = {5121: np.uint8, 5123: np.uint16, 5125: np.uint32, 5126: np.float32}[a["componentType"]]
    n = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4}[a["type"]]
    item = np.dtype(dtype).itemsize * n
    stride = view.get("byteStride", item)
    start = view.get("byteOffset", 0) + a.get("byteOffset", 0)
    count = a["count"]
    raw = np.frombuffer(blob, np.uint8, stride * (count - 1) + item, start)
    if stride != item:
        raw = np.lib.stride_tricks.sliding_window_view(raw, item)[::stride]
    return raw.reshape(count, item).copy().view(dtype).reshape(count, n)


def primitives(g, blob):
    """All triangle primitives in world space, grouped by scene node."""
    out = []

    def visit(i, parent):
        node = g["nodes"][i]
        m = parent @ node_matrix(node)
        if "mesh" in node:
            prims = []
            for p in g["meshes"][node["mesh"]]["primitives"]:
                if p.get("mode", 4) != 4:
                    continue
                pos = accessor(g, blob, p["attributes"]["POSITION"]).astype(float)
                pos = pos @ m[:3, :3].T + m[:3, 3]
                uv = accessor(g, blob, p["attributes"]["TEXCOORD_0"]).astype(float)
                idx = (accessor(g, blob, p["indices"]).ravel() if "indices" in p else np.arange(len(pos)))
                prims.append((p["material"], pos, uv, idx.astype(np.int64).reshape(-1, 3)))
            if prims:
                out.append(prims)
        for c in node.get("children", []):
            visit(c, m)

    for root in g["scenes"][g.get("scene", 0)]["nodes"]:
        visit(root, np.eye(4))
    return out


def pick_one_tree(nodes):
    """Some files hold several trees side by side; keep the biggest group of overlapping nodes."""
    groups = []  # [lo, hi, nodes]
    for n in nodes:
        pts = np.concatenate([p[1] for p in n])
        lo, hi, members = pts.min(0)[[0, 2]], pts.max(0)[[0, 2]], [n]
        merged = True
        while merged:
            merged = False
            for g in groups:
                inter = np.prod(np.clip(np.minimum(hi, g[1]) - np.maximum(lo, g[0]), 0, None))
                if inter > 0.3 * min(np.prod(hi - lo), np.prod(g[1] - g[0])):
                    lo, hi, members = np.minimum(lo, g[0]), np.maximum(hi, g[1]), members + g[2]
                    groups.remove(g)
                    merged = True
                    break
        groups.append([lo, hi, members])
    best = max(groups, key=lambda g: sum(len(p[3]) for n in g[2] for p in n))
    print(f"  {len(groups)} tree variant(s) in file")
    return [p for n in best[2] for p in n]


def normals_of(pos, tri):
    face = np.cross(pos[tri[:, 1]] - pos[tri[:, 0]], pos[tri[:, 2]] - pos[tri[:, 0]])
    n = np.zeros_like(pos)
    for k in range(3):
        np.add.at(n, tri[:, k], face)
    return n / np.maximum(np.linalg.norm(n, axis=1, keepdims=True), 1e-12)


def simplify_bark(pos, uv, tri, target):
    key = np.round(np.concatenate([pos, uv], 1), 5)
    _, first, inv = np.unique(key, axis=0, return_index=True, return_inverse=True)
    pos, uv, tri = pos[first], uv[first], inv.ravel()[tri]
    idx = tri.ravel().astype(np.uint32)
    p32 = pos.astype(np.float32)
    if len(tri) > target:
        dst = np.zeros(len(idx), np.uint32)
        n = meshoptimizer.simplify(dst, idx, p32, target_index_count=target * 3, target_error=1.0)
        if n > target * 4:  # many disconnected twigs: the topology-preserving pass gets stuck
            n = meshoptimizer.simplify_sloppy(dst, idx, p32, target_index_count=target * 3, target_error=1.0)
        idx = dst[:n].copy()
    tri = idx.reshape(-1, 3).astype(np.int64)
    used, tri = np.unique(tri, return_inverse=True)
    tri = tri.reshape(-1, 3)
    return pos[used], uv[used], normals_of(pos[used], tri), tri


def leaf_cards(pos, uv, tri):
    """One textured quad per connected piece of foliage, fitted so the texture keeps its place."""
    _, weld = np.unique(np.round(pos, 5), axis=0, return_inverse=True)
    w = weld.ravel()[tri]
    n = int(w.max()) + 1
    rows, cols = np.concatenate([w[:, 0], w[:, 1]]), np.concatenate([w[:, 1], w[:, 2]])
    count, label = connected_components(coo_matrix((np.ones(len(rows)), (rows, cols)), (n, n)), directed=False)
    comp = label[weld.ravel()]
    size = np.maximum(np.bincount(comp, minlength=count), 1)[:, None]

    def mean(a):
        return np.stack([np.bincount(comp, a[:, k], count) for k in range(a.shape[1])], 1) / size

    cp, cu = mean(pos), mean(uv)
    dp, du = pos - cp[comp], uv - cu[comp]
    S = np.stack([np.bincount(comp, du[:, i] * du[:, j], count) for i in range(2) for j in range(2)], 1).reshape(-1, 2, 2)
    T = np.stack([np.bincount(comp, dp[:, i] * du[:, j], count) for i in range(3) for j in range(2)], 1).reshape(-1, 3, 2)
    A = T @ np.linalg.inv(S + np.eye(2) * 1e-9)
    lo, hi = np.full((count, 2), np.inf), np.full((count, 2), -np.inf)
    np.minimum.at(lo, comp, uv)
    np.maximum.at(hi, comp, uv)
    cuv = np.stack([np.stack([(hi if k & 1 else lo)[:, 0], (hi if k & 2 else lo)[:, 1]], 1) for k in range(4)], 1)
    quads = cp[:, None, :] + np.einsum("nij,nkj->nki", A, cuv - cu[:, None, :])
    area = np.linalg.norm(np.cross(quads[:, 1] - quads[:, 0], quads[:, 2] - quads[:, 0]), axis=1)
    keep = area > 1e-8
    return quads[keep], cuv[keep], area[keep]


def thin_cards(cards, quads_wanted, cap, rnd):
    quads, cuv, area = cards
    if len(quads) > quads_wanted:
        sel = rnd.choice(len(quads), quads_wanted, replace=False)
        grow = min(cap, max(1.0, np.sqrt(area.sum() / area[sel].sum())))
        quads, cuv = quads[sel], cuv[sel]
        centre = quads.mean(1, keepdims=True)
        quads = centre + (quads - centre) * grow
    pos, uv = quads.reshape(-1, 3), cuv.reshape(-1, 2)
    base = np.arange(len(quads))[:, None] * 4
    tri = np.concatenate([base + [0, 1, 2], base + [2, 1, 3]])
    return pos, uv, tri


def green_blossoms(color):
    """Turn purple/pink blossoms (jacaranda) into leaf green, keeping the photo's detail."""
    hsv = np.array(color.convert("HSV")).astype(np.float32)
    h, s, v = hsv[..., 0], hsv[..., 1], hsv[..., 2]
    purple = (h >= 175) & (h <= 250) & (s > 25)  # PIL hue: 0..255 is one full turn
    h[purple], s[purple], v[purple] = 62, np.clip(s[purple], 90, 170), v[purple] * 0.7
    return Image.fromarray(hsv.astype(np.uint8), "HSV").convert("RGB")


def drop_long_triangles(pos, tri, limit):
    """The rough simplifier can bridge separate twigs with large shards; remove those."""
    edges = np.stack([np.linalg.norm(pos[tri[:, i]] - pos[tri[:, (i + 1) % 3]], axis=1) for i in range(3)])
    return tri[edges.max(0) <= limit]


def build_tree(slot, asset, height, local, out):
    print(f"tree{slot}: {asset}")
    files = json.loads(download(f"{asset}/files.json" if local else f"https://api.polyhaven.com/files/{asset}", local))
    main = files["gltf"]["2k"]["gltf"]
    g = json.loads(download(main["url"], local, main.get("md5")))
    include = main["include"]

    def get(rel):
        e = include[rel]
        return download(e["url"], local, e.get("md5"))

    blob = get(g["buffers"][0]["uri"])

    def prefix_of(material):  # "textures/fir_sapling_twigs_diff_2k.jpg" -> "twigs"
        tex = g["materials"][material]["pbrMetallicRoughness"]["baseColorTexture"]["index"]
        name = Path(g["images"][g["textures"][tex]["source"]]["uri"]).stem
        name = name.removesuffix("_2k").removesuffix("_diff")
        return name.removeprefix(asset + "_") if name != asset else ""

    merged = {}
    for material, pos, uv, tri in pick_one_tree(primitives(g, blob)):
        m = merged.setdefault(prefix_of(material), {"mat": material, "p": [], "u": [], "t": [], "n": 0})
        m["p"].append(pos)
        m["u"].append(uv)
        m["t"].append(tri + m["n"])
        m["n"] += len(pos)

    parts = []
    for prefix, m in merged.items():
        alpha_key = f"{prefix}_alpha" if prefix else "alpha"
        foliage = alpha_key in files or g["materials"][m["mat"]].get("alphaMode", "OPAQUE") != "OPAQUE"
        pos, uv, tri = np.concatenate(m["p"]), np.concatenate(m["u"]), np.concatenate(m["t"])
        print(f"  part '{prefix}': {len(tri)} triangles, {'foliage' if foliage else 'bark'}")
        parts.append({"prefix": prefix, "foliage": foliage, "pos": pos, "uv": uv, "tri": tri, "alpha": alpha_key})

    # Origin at the foot of the trunk, scaled to the in-game height.
    bark = np.concatenate([p["pos"] for p in parts if not p["foliage"]] or [p["pos"] for p in parts])
    every = np.concatenate([p["pos"] for p in parts])
    floor = every[:, 1].min()
    scale = height / (every[:, 1].max() - floor)
    foot = bark[bark[:, 1] <= bark[:, 1].min() + 0.03 * height / scale].mean(0)
    origin = np.array([foot[0], floor, foot[2]])
    for p in parts:
        p["pos"] = (p["pos"] - origin) * scale
    crown = np.array([0.0, height * 0.62, 0.0])
    bark_total = sum(len(p["tri"]) for p in parts if not p["foliage"])
    leaf_total = sum(len(p["tri"]) for p in parts if p["foliage"])
    for p in parts:
        if p["foliage"]:
            quads, cuv, area = leaf_cards(p["pos"], p["uv"], p["tri"])
            crown_only = quads[:, :, 1].mean(1) > LITTER_HEIGHT * height
            print(f"  part '{p['prefix']}': {int((~crown_only).sum())} ground litter cards removed")
            p["cards"] = quads[crown_only], cuv[crown_only], area[crown_only]

    rnd = np.random.default_rng(slot + 1)
    table, blobs = [], []
    for budget, share, cap in LODS:
        for p in parts:
            if p["foliage"]:
                wanted = max(50, int(budget * share * len(p["tri"]) / leaf_total / 2))
                pos, uv, tri = thin_cards(p["cards"], wanted, cap, rnd)
                out_dir = pos - crown
                out_dir /= np.maximum(np.linalg.norm(out_dir, axis=1, keepdims=True), 1e-9)
                nrm = out_dir * 0.85 + normals_of(pos, tri) * 0.15 + [0, 0.25, 0]
                nrm /= np.maximum(np.linalg.norm(nrm, axis=1, keepdims=True), 1e-9)
            else:
                wanted = max(100, int(budget * (1 - share) * len(p["tri"]) / bark_total))
                pos, uv, nrm, tri = simplify_bark(p["pos"], p["uv"], p["tri"], wanted)
                # Only where the trunk is its own part, so a trunk is never cut away.
                if p["prefix"] != "trunk" and any(q["prefix"] == "trunk" for q in parts):
                    tri = drop_long_triangles(pos, tri, 0.09 * height)
            wind = np.clip(pos[:, 1] / height, 0, 1) ** 2 * 0.3 + (0.1 if p["foliage"] else 0)
            mat = np.full(len(pos), 1.0 if p["foliage"] else 0.0)
            vertices = np.column_stack([pos, nrm, uv, wind, mat]).astype(np.float32)
            table.append(struct.pack("<II", len(vertices), tri.size))
            blobs.append(vertices.tobytes() + tri.astype(np.uint32).tobytes())
            print(f"    lod: '{p['prefix']}' {len(tri)} triangles")
    mask = sum(1 << k for k, p in enumerate(parts) if p["foliage"])
    (out / "models").mkdir(parents=True, exist_ok=True)
    (out / "models" / f"tree{slot}.fjm").write_bytes(
        b"FJM1" + struct.pack("<II", len(parts), mask) + b"".join(table) + b"".join(blobs))

    # Textures of each part, at the full 2048 px of the source.
    for k, p in enumerate(parts):
        stem = f"{asset}_{p['prefix']}" if p["prefix"] else asset

        def image(kind, mode, fill=None, data=None):
            if data is None:
                rel = next((r for r in include if Path(r).stem in (f"{stem}_{kind}_2k", f"{stem}_{kind}")), None)
                if rel is None:
                    if fill is None:
                        sys.exit(f"{asset}: {stem}_{kind} is missing")
                    return Image.new(mode, (SIZE, SIZE), fill)
                data = get(rel)
            img = Image.open(io.BytesIO(data))
            if max(img.size) < SIZE:
                sys.exit(f"{asset} {kind} is only {img.size}, a real {SIZE} px source is required")
            return img.convert(mode).resize((SIZE, SIZE), Image.LANCZOS)

        color = image("diff", "RGB")
        if p["foliage"]:
            color = green_blossoms(color)
            if p["alpha"] in files:
                e = files[p["alpha"]]["2k"]["png"]
                alpha = image("alpha", "L", data=download(e["url"], local, e.get("md5")))
            else:
                alpha = image("diff", "RGBA").getchannel("A")
            # Spread leaf colour into the transparent area so mipmaps get no dark fringes.
            a = np.asarray(alpha) > 127
            rgb = np.array(color)
            rgb[~a] = rgb[a].mean(0).astype(np.uint8) if a.any() else 0
            color = Image.fromarray(rgb)
        else:
            alpha = Image.new("L", (SIZE, SIZE), 255)
        albedo = Image.merge("RGBA", [*color.split(), alpha])
        nx, ny, _ = image("nor_gl", "RGB", (128, 128, 255)).split()
        ao, rough, _ = image("arm", "RGB", (255, 200, 0)).split()
        nra = Image.merge("RGBA", [nx, ny, rough, ao])
        name = f"tree{slot}p{k}"
        al, nl = mips(albedo), mips(nra)
        tex = out / "tex"
        tex.mkdir(parents=True, exist_ok=True)
        write_fjt(tex / f"{name}_a.astc.fjt", 0x93D4, [astc_blocks(m, 6, True) for m in al])
        write_fjt(tex / f"{name}_n.astc.fjt", 0x93B2, [astc_blocks(m, 5, False) for m in nl])
        write_fjt(tex / f"{name}_a.etc2.fjt", 0x9279 if p["foliage"] else 0x9275,
                  [etc2_blocks(m, p["foliage"]) for m in al])
        write_fjt(tex / f"{name}_n.etc2.fjt", 0x9278, [etc2_blocks(m, True) for m in nl])


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--local-dir", type=Path, help="read <asset>/files.json and files from this folder (tests)")
    ap.add_argument("--out", type=Path, default=Path(__file__).resolve().parents[1] / "app/src/main/assets")
    args = ap.parse_args()
    for slot, (asset, height) in enumerate(TREES):
        build_tree(slot, asset, height, args.local_dir, args.out)


if __name__ == "__main__":
    main()
