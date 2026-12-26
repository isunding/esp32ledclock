"""Render the TM1637 (DIP20 / SOP20) pinout diagram from the datasheet pin table.

Usage: python tools/draw_pinout.py [out.png]
"""
import os
import sys

from PIL import Image, ImageDraw, ImageFont

OUT = sys.argv[1] if len(sys.argv) > 1 else os.path.join(
    os.path.dirname(os.path.abspath(__file__)), "..", "docs", "TM1637_pinout.png")

S = 2  # supersample factor
W, H = 1500, 1360
FONT_CN = r"C:\Windows\Fonts\msyh.ttc"
FONT_CN_B = r"C:\Windows\Fonts\msyhbd.ttc"
FONT_MONO = r"C:\Windows\Fonts\consola.ttf"

LEFT = [
    (1, "GND", "gnd"),
    (2, "SEG1/KS1", "seg"),
    (3, "SEG2/KS2", "seg"),
    (4, "SEG3/KS3", "seg"),
    (5, "SEG4/KS4", "seg"),
    (6, "SEG5/KS5", "seg"),
    (7, "SEG6/KS6", "seg"),
    (8, "SEG7/KS7", "seg"),
    (9, "SEG8/KS8", "seg"),
    (10, "GRID6", "grid"),
]
RIGHT = [
    (20, "K2", "key"),
    (19, "K1", "key"),
    (18, "CLK", "clk"),
    (17, "DIO", "dio"),
    (16, "VDD", "vdd"),
    (15, "GRID1", "grid"),
    (14, "GRID2", "grid"),
    (13, "GRID3", "grid"),
    (12, "GRID4", "grid"),
    (11, "GRID5", "grid"),
]

COLORS = {
    "gnd": (30, 30, 30),
    "vdd": (204, 51, 51),
    "dio": (21, 101, 192),
    "clk": (0, 131, 143),
    "seg": (46, 125, 50),
    "grid": (198, 120, 24),
    "key": (120, 120, 120),
}

img = Image.new("RGB", (W * S, H * S), (255, 255, 255))
d = ImageDraw.Draw(img)


def f(path, size):
    return ImageFont.truetype(path, size * S)


f_title = f(FONT_CN_B, 46)
f_sub = f(FONT_CN, 24)
f_pin = f(FONT_MONO, 28)
f_label = f(FONT_MONO, 30)
f_cn = f(FONT_CN, 24)
f_note = f(FONT_CN, 25)

title = "TM1637 引脚图（DIP20 / SOP20 通用 · 顶视图）"
tw = d.textlength(title, font=f_title)
d.text(((W * S - tw) / 2, 28 * S), title, font=f_title, fill=(20, 20, 20))

# Chip body
bx0, bx1 = 560, 940
by0, by1 = 150, 1020
pin_y0, pitch = 190, 84
stub_len = 90

d.rounded_rectangle([bx0 * S, by0 * S, bx1 * S, by1 * S], radius=18 * S,
                    fill=(248, 249, 251), outline=(40, 40, 40), width=3 * S)
# notch (pin 1 side, top centre)
r = 30
d.pieslice([((bx0 + bx1) / 2 - r) * S, (by0 - r) * S,
            ((bx0 + bx1) / 2 + r) * S, (by0 + r) * S], 0, 180,
           fill=(255, 255, 255), outline=(40, 40, 40), width=3 * S)
# pin-1 dot
d.ellipse([(bx0 + 16) * S, (by0 + 16) * S, (bx0 + 32) * S, (by0 + 32) * S],
          fill=(40, 40, 40))

for i, (num, name, kind) in enumerate(LEFT):
    y = pin_y0 + i * pitch
    c = COLORS[kind]
    d.line([(bx0 - stub_len) * S, y * S, bx0 * S, y * S], fill=c, width=8 * S)
    d.ellipse([(bx0 - stub_len - 10) * S, (y - 10) * S,
               (bx0 - stub_len + 10) * S, (y + 10) * S], fill=c)
    d.text(((bx0 - stub_len - 6) * S, (y - 58) * S), str(num),
           font=f_pin, fill=(60, 60, 60), anchor="ra")
    d.text(((bx0 + 44) * S, y * S), name, font=f_label, fill=c, anchor="lm")

for i, (num, name, kind) in enumerate(RIGHT):
    y = pin_y0 + i * pitch
    c = COLORS[kind]
    d.line([bx1 * S, y * S, (bx1 + stub_len) * S, y * S], fill=c, width=8 * S)
    d.ellipse([(bx1 + stub_len - 10) * S, (y - 10) * S,
               (bx1 + stub_len + 10) * S, (y + 10) * S], fill=c)
    d.text(((bx1 + stub_len + 6) * S, (y - 58) * S), str(num),
           font=f_pin, fill=(60, 60, 60), anchor="la")
    d.text(((bx1 - 44) * S, y * S), name, font=f_label, fill=c, anchor="rm")

# Side captions
cap_l = "1–10 脚（左侧）"
cap_r = "20–11 脚（右侧）"
d.text(((bx0 - stub_len) * S, 104 * S), cap_l, font=f_sub, fill=(90, 90, 90), anchor="la")
d.text(((bx1 + stub_len) * S, 104 * S), cap_r, font=f_sub, fill=(90, 90, 90), anchor="ra")

# Notes
notes = [
    ("电源：16 脚 VDD = 5V±10%（4.5–5.5V），1 脚 GND 接地。工作电压低于 4.5V 时芯片可能不应答。", (204, 51, 51)),
    ("通信：18 脚 CLK、17 脚 DIO，两线串行；模块上 DIO/CLK 各有 10k 上拉到 VCC。", (21, 101, 192)),
    ("位输出（P 管开漏）：15–10 脚 GRID1–GRID6；段输出（N 管开漏）：2–9 脚 SEG1/KS1–SEG8/KS8。", (46, 125, 50)),
    ("按键输入：19 脚 K1、20 脚 K2（与段输出复用，组成 8×2 键扫矩阵）。", (120, 120, 120)),
    ("写显示命令：0x40（自动地址加一）→ 0xC0（起始地址）→ 4 字节数据 → 0x88|亮度（0–7）。", (20, 20, 20)),
]
ny = 1066
for text, col in notes:
    d.text((60 * S, ny * S), text, font=f_note, fill=col, anchor="la")
    ny += 38

img = img.resize((W, H), Image.LANCZOS)
os.makedirs(os.path.dirname(os.path.abspath(OUT)), exist_ok=True)
img.save(OUT)
print("saved", os.path.abspath(OUT), img.size)