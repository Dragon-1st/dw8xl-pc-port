"""Draws the project icon (launcher/dw8xl.ico, launcher/dw8xl.png): two crossed spears on a red
badge. An original design, under the project's license. Needs Pillow; run once when changing it.

SPDX-License-Identifier: GPL-2.0-or-later
"""
import math
from pathlib import Path
from PIL import Image, ImageDraw, ImageFilter

S = 1024                         # drawn large, then scaled down (antialiasing)
RED, DARK, GOLD, LIGHT = (150, 22, 28), (70, 8, 12), (226, 178, 72), (250, 222, 150)
OUT = Path(__file__).resolve().parent.parent / 'launcher'


def spear(draw, angle, color, edge):
    """A spear through the centre at `angle` degrees: shaft, leaf blade at the top, tassel ring."""
    c = S / 2
    ux, uy = math.cos(math.radians(angle)), -math.sin(math.radians(angle))
    px, py = -uy, ux                      # perpendicular
    def at(t, w=0):                       # point t along the spear (-1..1), w across it
        return (c + ux * t * S * 0.42 + px * w * S, c + uy * t * S * 0.42 + py * w * S)
    shaft = [at(-0.95, 0.018), at(0.55, 0.018), at(0.55, -0.018), at(-0.95, -0.018)]
    draw.polygon(shaft, fill=color, outline=edge)
    blade = [at(0.52, 0.0), at(0.62, 0.065), at(1.0, 0.0), at(0.62, -0.065)]
    draw.polygon(blade, fill=LIGHT, outline=edge)
    guard = [at(0.50, 0.075), at(0.55, 0.075), at(0.55, -0.075), at(0.50, -0.075)]
    draw.polygon(guard, fill=color, outline=edge)
    butt = [at(-0.95, 0.03), at(-0.88, 0.03), at(-0.88, -0.03), at(-0.95, -0.03)]
    draw.polygon(butt, fill=color, outline=edge)


def main():
    img = Image.new('RGBA', (S, S), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    d.ellipse((24, 24, S - 24, S - 24), fill=DARK)
    d.ellipse((60, 60, S - 60, S - 60), fill=RED, outline=GOLD, width=28)
    d.ellipse((150, 150, S - 150, S - 150), outline=(190, 60, 50), width=10)
    shadow = Image.new('RGBA', (S, S), (0, 0, 0, 0))
    sd = ImageDraw.Draw(shadow)
    for a in (45, 135):
        spear(sd, a, (0, 0, 0, 150), (0, 0, 0, 150))
    img.alpha_composite(shadow.filter(ImageFilter.GaussianBlur(14)), (10, 14))
    for a in (45, 135):
        spear(d, a, GOLD, DARK)
    OUT.mkdir(exist_ok=True)
    img.resize((256, 256), Image.LANCZOS).save(OUT / 'dw8xl.png')
    img.save(OUT / 'dw8xl.ico', sizes=[(16, 16), (24, 24), (32, 32), (48, 48), (64, 64), (128, 128), (256, 256)])
    print('wrote', OUT / 'dw8xl.ico', OUT / 'dw8xl.png')


if __name__ == '__main__':
    main()
