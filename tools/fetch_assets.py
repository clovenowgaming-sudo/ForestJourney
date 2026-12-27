#!/usr/bin/env python3
"""Download CC0 textures from ambientCG and pack them into ASTC and ETC2 .fjt files.

Runs in GitHub Actions before the Gradle build. Requires: pillow, etcpak, astc-encoder-py.
  python tools/fetch_assets.py [--zip-dir DIR] [--out DIR]
"""
import argparse, io, math, os, random, struct, sys, time, urllib.request, zipfile
from pathlib import Path

from PIL import Image, ImageFilter, ImageStat
import etcpak
import astc_encoder as astc

SIZE = 2048
# game material -> ambientCG asset ID (all CC0, https://ambientcg.com/a/<ID>)
ASSETS = {"forest": "Ground037", "path": "Ground048", "rock": "Rock030", "leaf": "LeafSet024", "grass": "Grass004"}


def fetch(asset, zip_dir):
    name = f"{asset}_2K-JPG.zip"
    if zip_dir and (Path(zip_dir) / name).exists():
        return zipfile.ZipFile(Path(zip_dir) / name)
    url = f"https://ambientcg.com/get?file={name}"
    for attempt in range(5):
        try:
            req = urllib.request.Request(url, headers={"User-Agent": "ForestJourney-build/1.0"})
            with urllib.request.urlopen(req, timeout=180) as r:
                return zipfile.ZipFile(io.BytesIO(r.read()))
        except Exception as e:  # network errors and truncated zips are retried
            print(f"  attempt {attempt + 1} failed: {e}", file=sys.stderr)
            time.sleep(3 * 2 ** attempt)
    sys.exit(f"Could not download {url}")


def pick(z, suffix, mode, default=None):
    """One map from the archive. Never invents or upscales: the source must be at least 2048 px."""
    for n in z.namelist():
        stem = n.rsplit(".", 1)[0]
        if stem.endswith("_" + suffix) and n.lower().endswith((".jpg", ".png")):
            img = Image.open(io.BytesIO(z.read(n)))
            if max(img.size) < SIZE:
                sys.exit(f"{n} is only {img.size}, a real {SIZE} px source is required")
            print(f"    {n}: {img.width}x{img.height}")
            return img.convert(mode).resize((SIZE, SIZE), Image.LANCZOS)
    if default is None:
        sys.exit(f"{suffix} map missing in archive: {z.namelist()}")
    print(f"    {suffix} map not provided by this asset, using a flat value")
    return Image.new(mode, (SIZE, SIZE), default)


def find_leaves(mask):
    """Bounding boxes of separate leaves in an atlas (flood fill on a small copy)."""
    n = 256
    px = mask.resize((n, n)).load()
    seen, boxes = set(), []
    for y in range(n):
        for x in range(n):
            if px[x, y] < 128 or (x, y) in seen:
                continue
            stack, box = [(x, y)], [x, y, x, y]
            seen.add((x, y))
            while stack:
                cx, cy = stack.pop()
                box = [min(box[0], cx), min(box[1], cy), max(box[2], cx), max(box[3], cy)]
                for q in ((cx + 1, cy), (cx - 1, cy), (cx, cy + 1), (cx, cy - 1)):
                    if 0 <= q[0] < n and 0 <= q[1] < n and q not in seen and px[q] >= 128:
                        seen.add(q)
                        stack.append(q)
            if box[2] - box[0] > 6 and box[3] - box[1] > 6:
                k = SIZE // n
                boxes.append((box[0] * k, box[1] * k, (box[2] + 1) * k, (box[3] + 1) * k))
    return boxes


def leaf_cluster(z):
    """Compose a round twig cluster from the individual leaves of the atlas."""
    color = pick(z, "Color", "RGB")
    alpha = pick(z, "Opacity", "L")
    normal = pick(z, "NormalGL", "RGB")
    rough = pick(z, "Roughness", "L")
    boxes = find_leaves(alpha) or [(0, 0, SIZE, SIZE)]
    mean = ImageStat.Stat(color, alpha).mean
    canvas = Image.new("RGB", (SIZE, SIZE), tuple(int(v) for v in mean))
    cmask = Image.new("L", (SIZE, SIZE), 0)
    cnorm = Image.new("RGB", (SIZE, SIZE), (128, 128, 255))
    crough = Image.new("L", (SIZE, SIZE), 190)
    rnd = random.Random(7)
    for i in range(130):
        box = rnd.choice(boxes)
        w, h = box[2] - box[0], box[3] - box[1]
        k = SIZE * rnd.uniform(0.12, 0.2) / max(w, h)
        size = (max(4, int(w * k)), max(4, int(h * k)))
        angle = rnd.uniform(0, 360)

        def part(img, fill, size=size, angle=angle, box=box):
            return img.crop(box).resize(size, Image.LANCZOS).rotate(angle, Image.BICUBIC, expand=True, fillcolor=fill)

        a = part(alpha, 0)
        r, t = math.sqrt(rnd.random()) * SIZE * 0.39, rnd.uniform(0, 2 * math.pi)
        pos = (int(SIZE / 2 + r * math.cos(t) - a.width / 2), int(SIZE / 2 + r * math.sin(t) - a.height / 2))
        shade = 0.6 + 0.55 * i / 130  # lower layers are darker
        canvas.paste(part(color, (0, 0, 0)).point(lambda v: min(255, int(v * shade))), pos, a)
        cnorm.paste(part(normal, (128, 128, 255)), pos, a)
        crough.paste(part(rough, 190), pos, a)
        cmask.paste(255, pos, a)
    ao = cmask.filter(ImageFilter.GaussianBlur(24)).point(lambda v: 90 + v * 165 // 255)
    nx, ny, _ = cnorm.split()
    return Image.merge("RGBA", [*canvas.split(), cmask]), Image.merge("RGBA", [nx, ny, crough, ao])


def material(z):
    color = pick(z, "Color", "RGB")
    nx, ny, _ = pick(z, "NormalGL", "RGB").split()
    rough = pick(z, "Roughness", "L")
    ao = pick(z, "AmbientOcclusion", "L", 255)
    color = color.convert("RGBA")
    return color, Image.merge("RGBA", [nx, ny, rough, ao])


def mips(img):
    out = [img]
    while img.width > 1:
        # Resize channels separately: alpha here is data, not coverage.
        half = (img.width // 2, img.height // 2)
        img = Image.merge("RGBA", [c.resize(half, Image.BOX) for c in img.split()])
        out.append(img)
    return out


def astc_blocks(img, block, srgb):
    profile = astc.ASTCProfile.LDR_SRGB if srgb else astc.ASTCProfile.LDR
    config = astc.ASTCConfig(profile, block, block, 1, 60.0)
    context = astc.ASTCContext(config, threads=os.cpu_count() or 2)
    image = astc.ASTCImage(astc.ASTCType.U8, img.width, img.height, 1, img.tobytes())
    return context.compress(image, astc.ASTCSwizzle.from_str("RGBA"))


def etc2_blocks(img, has_alpha):
    w, h = max(4, img.width), max(4, img.height)
    if (w, h) != img.size:
        img = img.resize((w, h), Image.NEAREST)
    encode = etcpak.compress_etc2_rgba if has_alpha else etcpak.compress_etc2_rgb
    return encode(img.tobytes(), w, h)  # input byte order is RGBA


def write_fjt(path, gl_format, levels):
    offset = 16 + 8 * len(levels)
    table, body = [], []
    for data in levels:
        table.append(struct.pack("<II", offset, len(data)))
        body.append(data)
        offset += len(data)
    path.write_bytes(b"FJT1" + struct.pack("<III", gl_format, SIZE, len(levels)) + b"".join(table) + b"".join(body))
    print(f"  {path.name}: {offset / 1e6:.1f} MB")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--zip-dir", help="use already downloaded zips from this folder")
    ap.add_argument("--out", default=str(Path(__file__).resolve().parents[1] / "app/src/main/assets/tex"))
    args = ap.parse_args()
    out = Path(args.out)
    out.mkdir(parents=True, exist_ok=True)
    for name, asset in ASSETS.items():
        print(f"{name}: {asset}")
        z = fetch(asset, args.zip_dir)
        albedo, nra = leaf_cluster(z) if name == "leaf" else material(z)
        al, nl = mips(albedo), mips(nra)
        leaf = name == "leaf"
        # GL internal formats: ASTC 6x6 sRGB, ASTC 5x5 linear, ETC2 sRGB / sRGB+A / RGBA
        write_fjt(out / f"{name}_a.astc.fjt", 0x93D4, [astc_blocks(m, 6, True) for m in al])
        write_fjt(out / f"{name}_n.astc.fjt", 0x93B2, [astc_blocks(m, 5, False) for m in nl])
        write_fjt(out / f"{name}_a.etc2.fjt", 0x9279 if leaf else 0x9275, [etc2_blocks(m, leaf) for m in al])
        write_fjt(out / f"{name}_n.etc2.fjt", 0x9278, [etc2_blocks(m, True) for m in nl])


if __name__ == "__main__":
    main()
