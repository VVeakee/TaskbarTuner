"""为 16/20px 手绘简化帧 —— 贴纸风直接缩放会糊成一团色块。
形状只保留三件事：圆头轮廓、两只眼睛、横跨的玻璃条。"""
import os
from PIL import Image, ImageDraw

OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "out")

S = 512                      # 超采样画布，最后缩到 16/20
STROKE = (59, 46, 99, 255)   # 深紫描边
EYE = (22, 16, 42, 255)


def grad_fill(size, y0=96, y1=336):
    """渐变只作用于主体可见区间，否则紫的一端全被描边吃掉，缩到 16px 就是一片灰蓝。"""
    im = Image.new("RGBA", (size, size))
    d = ImageDraw.Draw(im)
    top, bot = (208, 162, 255), (146, 242, 220)
    for y in range(size):
        t = min(1.0, max(0.0, (y - y0) / (y1 - y0)))
        d.line([(0, y), (size, y)],
               fill=(int(top[0] + (bot[0] - top[0]) * t),
                     int(top[1] + (bot[1] - top[1]) * t),
                     int(top[2] + (bot[2] - top[2]) * t), 255))
    return im


def draw_simple(size):
    im = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)

    # --- 主体轮廓：圆头 + 圆角底（描边加粗，缩到 16px 才留得住） ---
    d.ellipse([32, 44, 480, 426], fill=STROKE)
    d.rounded_rectangle([32, 205, 480, 470], radius=128, fill=STROKE)

    body_mask = Image.new("L", (S, S), 0)
    md = ImageDraw.Draw(body_mask)
    md.ellipse([84, 96, 428, 374], fill=255)
    md.rounded_rectangle([84, 205, 428, 420], radius=96, fill=255)

    body = grad_fill(S)
    body.putalpha(body_mask)
    im.alpha_composite(body)

    # --- 眼睛（大一点，缩到 16px 还剩 2px 深色） ---
    for cx in (190, 322):
        d.ellipse([cx - 42, 156, cx + 42, 266], fill=EYE)
        d.ellipse([cx - 24, 170, cx - 4, 194], fill=(255, 255, 255, 255))

    # --- 玻璃条：横跨整幅，略带透明感 ---
    d.rounded_rectangle([6, 330, 506, 436], radius=54, fill=STROKE)
    d.rounded_rectangle([28, 348, 484, 418], radius=36, fill=(222, 244, 255, 255))
    d.rounded_rectangle([28, 348, 484, 370], radius=22, fill=(248, 253, 255, 255))

    out = im.resize((size, size), Image.LANCZOS)
    return out


if __name__ == "__main__":
    strip = Image.new("RGBA", (16 + 20 + 32 + 3 * 30, 40), (245, 246, 250, 255))
    x = 6
    for s in (16, 20, 32):
        f = draw_simple(s)
        strip.alpha_composite(f, (x, 4))
        x += s + 30
    strip = strip.resize((strip.width * 10, strip.height * 10), 0)
    strip.save(os.path.join(OUT, "simple-frames.png"))
    print("saved simple-frames.png")
