"""Generate the launcher and game icons.

Run from the repository root:
    python tools/make_icons.py

The icons are drawn at 4x and downsampled for clean edges, then exported as
multi-size .ico files used by the Windows resource scripts.
"""
import math
import os
from PIL import Image, ImageDraw

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, "resources", "icons")
S = 1024  # supersampled canvas
FINAL = 256
ICO_SIZES = [(16, 16), (24, 24), (32, 32), (48, 48), (64, 64), (128, 128), (256, 256)]


def rounded(draw, box, radius, fill=None, outline=None, width=1):
    draw.rounded_rectangle(box, radius=radius, fill=fill, outline=outline, width=width)


def launcher_icon():
    img = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)

    # Outer dark panel with a gold rim.
    rounded(d, (36, 36, S - 36, S - 36), 196, fill=(13, 19, 32, 255),
            outline=(212, 175, 55, 255), width=22)
    rounded(d, (92, 92, S - 92, S - 92), 150, outline=(38, 58, 92, 255), width=8)

    # Circuit-chip corner accents.
    gold = (212, 175, 55, 255)
    for x, y in ((150, 150), (S - 150 - 64, 150), (150, S - 150 - 64),
                 (S - 150 - 64, S - 150 - 64)):
        rounded(d, (x, y, x + 64, y + 64), 14, fill=(24, 38, 60, 255),
                outline=gold, width=6)

    # Play triangle with a soft shadow and a thin gold keyline.
    tri = [(392, 300), (392, 724), (744, 512)]
    d.polygon([(x + 26, y + 26) for x, y in tri], fill=(0, 0, 0, 120))
    d.polygon(tri, fill=(242, 246, 255, 255), outline=(212, 175, 55, 255))

    # Small "recompile" bars below the play symbol.
    for i in range(3):
        x = 404 + i * 74
        rounded(d, (x, 800, x + 52, 832), 10, fill=gold)

    return img.resize((FINAL, FINAL), Image.LANCZOS)


def game_icon():
    img = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)

    # Dark crimson panel.
    rounded(d, (36, 36, S - 36, S - 36), 196, fill=(22, 8, 10, 255),
            outline=(160, 32, 38, 255), width=22)
    d.ellipse((140, 140, S - 140, S - 140), fill=(38, 11, 14, 255),
              outline=(120, 22, 28, 255), width=12)

    # Four-point shuriken.
    cx = cy = S / 2
    outer = 330
    inner = 92
    pts = []
    for k in range(8):
        angle = -math.pi / 2 + k * math.pi / 4
        r = outer if k % 2 == 0 else inner
        pts.append((cx + r * math.cos(angle), cy + r * math.sin(angle)))
    d.polygon([(x + 18, y + 18) for x, y in pts], fill=(0, 0, 0, 130))
    d.polygon(pts, fill=(202, 208, 218, 255), outline=(92, 98, 110, 255))

    # Blade highlights.
    d.polygon([(cx, cy - outer + 18), (cx + 34, cy - 40), (cx + 8, cy - 40)],
              fill=(238, 242, 248, 255))
    d.polygon([(cx + outer - 18, cy), (cx + 40, cy - 34), (cx + 40, cy - 8)],
              fill=(232, 236, 244, 255))

    # Center hole.
    d.ellipse((cx - 40, cy - 40, cx + 40, cy + 40), fill=(24, 8, 10, 255),
              outline=(92, 98, 110, 255), width=10)

    return img.resize((FINAL, FINAL), Image.LANCZOS)


def save(name, image):
    os.makedirs(OUT, exist_ok=True)
    png = os.path.join(OUT, name + ".png")
    ico = os.path.join(OUT, name + ".ico")
    image.save(png)
    image.save(ico, format="ICO", sizes=ICO_SIZES)
    print("wrote", png, ico)


def main():
    save("launcher", launcher_icon())
    save("game", game_icon())


if __name__ == "__main__":
    main()
