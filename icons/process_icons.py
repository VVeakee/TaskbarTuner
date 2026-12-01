import os, glob, io, struct
import numpy as np
from PIL import Image, ImageFilter, ImageEnhance

SRC = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(SRC, "out")
os.makedirs(OUT, exist_ok=True)


def white_to_alpha(im):
    """Flood-fill from the border on near-white pixels, everything reached becomes transparent."""
    im = im.convert("RGBA")
    a = np.asarray(im).astype(np.int16)
    r, g, b = a[..., 0], a[..., 1], a[..., 2]
    near_white = (r > 236) & (g > 236) & (b > 236)

    # connected component from border, done by iterative propagation (cheap, no scipy)
    reach = np.zeros_like(near_white)
    reach[0, :] = near_white[0, :]
    reach[-1, :] = near_white[-1, :]
    reach[:, 0] = near_white[:, 0]
    reach[:, -1] = near_white[:, -1]
    while True:
        new = reach.copy()
        new[1:, :] |= reach[:-1, :]
        new[:-1, :] |= reach[1:, :]
        new[:, 1:] |= reach[:, :-1]
        new[:, :-1] |= reach[:, 1:]
        new &= near_white
        if np.array_equal(new, reach):
            break
        reach = new

    alpha = np.where(reach, 0, 255).astype(np.uint8)
    out = im.copy()
    out.putalpha(Image.fromarray(alpha))
    return out


def checker_to_alpha(im):
    """The model drew a fake transparency checkerboard. Kill it: flood-fill from the border
    across near-neutral bright pixels (both checker shades + the pale glow)."""
    im = im.convert("RGBA")
    a = np.asarray(im).astype(np.int16)
    r, g, b = a[..., 0], a[..., 1], a[..., 2]
    mx = np.maximum(np.maximum(r, g), b)
    mn = np.minimum(np.minimum(r, g), b)
    neutral = (mn > 206) & ((mx - mn) < 46)

    reach = np.zeros_like(neutral)
    reach[0, :] = neutral[0, :]
    reach[-1, :] = neutral[-1, :]
    reach[:, 0] = neutral[:, 0]
    reach[:, -1] = neutral[:, -1]
    while True:
        new = reach.copy()
        new[1:, :] |= reach[:-1, :]
        new[:-1, :] |= reach[1:, :]
        new[:, 1:] |= reach[:, :-1]
        new[:, :-1] |= reach[:, 1:]
        new &= neutral
        if np.array_equal(new, reach):
            break
        reach = new

    alpha = np.where(reach, 0, 255).astype(np.uint8)
    out = im.copy()
    out.putalpha(Image.fromarray(alpha))
    return out


def dehalo(im, strength=0.45):
    """Erode the alpha edge a bit so the white fringe from the source doesn't survive."""
    r, g, b, al = im.split()
    al = al.filter(ImageFilter.GaussianBlur(0.6))
    arr = np.asarray(al).astype(np.float32) / 255.0
    arr = np.clip((arr - strength) / (1.0 - strength), 0, 1)
    al = Image.fromarray((arr * 255).astype(np.uint8))
    im = Image.merge("RGBA", (r, g, b, al))
    return im


def square_fit(im, canvas=1024, fill=0.86):
    """Crop to the visible bbox, scale to `fill` of the canvas, center it."""
    bbox = im.split()[3].getbbox()
    if not bbox:
        return im.resize((canvas, canvas), Image.LANCZOS)
    im = im.crop(bbox)
    w, h = im.size
    target = int(canvas * fill)
    scale = min(target / w, target / h)
    im = im.resize((max(1, round(w * scale)), max(1, round(h * scale))), Image.LANCZOS)
    layer = Image.new("RGBA", (canvas, canvas), (0, 0, 0, 0))
    layer.paste(im, ((canvas - im.width) // 2, (canvas - im.height) // 2), im)
    return layer


def kill_watermark(im, box):
    """Zero the alpha in a rectangle (that area is pure transparent bg with a baked-in stamp)."""
    w, h = im.size
    x0, y0, x1, y1 = [int(v * s) for v, s in zip(box, (w, h, w, h))]
    arr = np.asarray(im).copy()
    arr[y0:y1, x0:x1, 3] = 0
    return Image.fromarray(arr)


jobs = [
    ("A_jelly", "Kawaii_cartoon_app_icon__a_cut_2026-12-01T19-33-36.png", "white", None),
    ("B_cat", "Kawaii_cartoon_app_icon__a_chu_2026-12-01T19-33-53.png", "white", None),
    ("C_knob", "raw2/Keep_this_exact_cute_round_gla_2026-12-01T19-38-09.png", "white", None),
]

ICO_SIZES = [16, 20, 24, 32, 40, 48, 64, 96, 128, 256]


def sharpen_small(im, size):
    """小尺寸专用：卡通图形元素多，直接缩会糊成色块。
    只锐化 RGB、不动 alpha（否则边缘会出振铃毛刺），再轻微提饱和/对比。"""
    r, g, b, a = im.split()
    rgb = Image.merge("RGB", (r, g, b))
    rgb = rgb.filter(ImageFilter.UnsharpMask(radius=0.9, percent=140, threshold=0))
    rgb = ImageEnhance.Color(rgb).enhance(1.14)
    rgb = ImageEnhance.Contrast(rgb).enhance(1.05)
    r, g, b = rgb.split()
    return Image.merge("RGBA", (r, g, b, a))


def write_ico(path, im, sizes=ICO_SIZES, simple=()):
    """手写 ICO：每档单独缩放，小尺寸走 sharpen_small。
    Pillow 自带的 save(format='ICO') 只能从一张主图统一缩放，做不到这个。
    simple 里的尺寸改用 simple_icon.draw_simple 手绘简化帧（贴纸风直接缩会糊）。"""
    from simple_icon import draw_simple

    frames = []
    for s in sizes:
        if s in simple:
            f = draw_simple(s)
        else:
            f = im.resize((s, s), Image.LANCZOS)
            if s <= 32:
                f = sharpen_small(f, s)
        buf = io.BytesIO()
        f.save(buf, format="PNG", optimize=True)
        frames.append((s, buf.getvalue()))

    header = struct.pack("<HHH", 0, 1, len(frames))
    offset = 6 + 16 * len(frames)
    entries, blobs = b"", b""
    for s, data in frames:
        dim = 0 if s >= 256 else s          # 256 在字段里写 0
        entries += struct.pack("<BBBBHHII", dim, dim, 0, 0, 1, 32, len(data), offset)
        offset += len(data)
        blobs += data

    with open(path, "wb") as fp:
        fp.write(header + entries + blobs)

for name, fn, key, wm in jobs:
    im = Image.open(os.path.join(SRC, fn))
    if key == "white":
        im = white_to_alpha(im)
        im = dehalo(im)
    elif key == "checker":
        im = checker_to_alpha(im)
        im = dehalo(im, strength=0.62)
    else:
        im = im.convert("RGBA")
    if wm:
        im = kill_watermark(im, wm)
    im = square_fit(im)
    png = os.path.join(OUT, f"{name}.png")
    im.save(png)
    write_ico(os.path.join(OUT, f"{name}.ico"), im,
              simple=(16, 20) if name == "A_jelly" else ())
    print(f"{name}: {im.size} -> {png}")
