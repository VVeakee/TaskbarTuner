import os
from PIL import Image, ImageDraw, ImageFont

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "out")

FONT = "C:/Windows/Fonts/msyh.ttc"
f_title = ImageFont.truetype(FONT, 22)
f_body = ImageFont.truetype(FONT, 16)
f_small = ImageFont.truetype(FONT, 13)

items = [
    ("A_jelly", "A  果冻小精灵", "透明果冻抱着玻璃任务栏 —— 直接对应「透明 + 任务栏」"),
    ("B_cat", "B  任务栏猫", "圆猫坐在磨砂玻璃栏上 —— 最讨喜，小尺寸辨识度最高"),
    ("C_knob", "C  透明旋钮", "戴眼镜的透明球自己点赞 —— 「一键调好」的感觉"),
]

COL_W = 400
PAD = 44
CANVAS_W = PAD * 2 + COL_W * 3
TOP_H = 470
BOT_H = 500
CANVAS_H = TOP_H + BOT_H

canvas = Image.new("RGB", (CANVAS_W, CANVAS_H), (247, 248, 252))
d = ImageDraw.Draw(canvas)
d.rectangle([0, TOP_H, CANVAS_W, CANVAS_H], fill=(24, 26, 34))

BIG = 210
for i, (name, title, desc) in enumerate(items):
    cx = PAD + i * COL_W
    src = Image.open(os.path.join(OUT, name + ".png"))

    big = src.resize((BIG, BIG), Image.LANCZOS)
    d.text((cx + 6, 22), title, font=f_title, fill=(32, 34, 44))
    canvas.paste(big, (cx + (COL_W - BIG) // 2 - 20, 60), big)
    d.text((cx + 6, 292), desc, font=f_small, fill=(110, 112, 124))
    d.line([(cx + 6, 322), (cx + COL_W - 40, 322)], fill=(224, 226, 234), width=1)

    # real pixel sizes on the light strip
    x = cx + 6
    for s in (16, 24, 32, 48, 64):
        sm = src.resize((s, s), Image.LANCZOS)
        canvas.paste(sm, (x + (64 - s) // 2, 340 + (64 - s) // 2), sm)
        d.text((x + 4, 412), str(s), font=f_small, fill=(150, 152, 164))
        x += 68

    # dark strip
    big2 = src.resize((BIG, BIG), Image.LANCZOS)
    canvas.paste(big2, (cx + (COL_W - BIG) // 2 - 20, TOP_H + 34), big2)
    x = cx + 6
    for s in (16, 24, 32, 48, 64):
        sm = src.resize((s, s), Image.LANCZOS)
        canvas.paste(sm, (x + (64 - s) // 2, TOP_H + 296 + (64 - s) // 2), sm)
        d.text((x + 4, TOP_H + 372), str(s), font=f_small, fill=(120, 124, 138))
        x += 68

canvas.save(os.path.join(HERE, "icon-preview.png"))
print("preview ->", os.path.join(HERE, "icon-preview.png"))
