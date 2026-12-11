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


def game_panel(draw, fill, rim, inner):
    rounded(draw, (36, 36, S - 36, S - 36), 196, fill=fill, outline=rim, width=22)
    draw.ellipse((140, 140, S - 140, S - 140), fill=inner, outline=rim, width=12)


def gold_ring(draw, cx, cy, radius, width):
    gold = (245, 197, 66, 255)
    draw.ellipse((cx + 22 - radius, cy + 26 - radius, cx + 22 + radius, cy + 26 + radius),
                 outline=(0, 0, 0, 120), width=width)
    draw.ellipse((cx - radius, cy - radius, cx + radius, cy + radius),
                 outline=gold, width=width)
    draw.arc((cx - radius, cy - radius, cx + radius, cy + radius), start=140, end=230,
             fill=(255, 232, 152, 255), width=max(8, width // 3))


def shinobi_icon():
    # Shinobi III keeps the original shuriken artwork (also the generic
    # fallback "game" icon used for unrecognised ROMs).
    return game_icon()


def sonic1_icon():
    img = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    game_panel(d, (10, 28, 72, 255), (56, 120, 220, 255), (16, 44, 96, 255))

    # A single golden ring.
    gold_ring(d, S / 2, S / 2, 270, 92)
    return img.resize((FINAL, FINAL), Image.LANCZOS)


def sonic2_icon():
    img = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    game_panel(d, (8, 52, 64, 255), (32, 180, 170, 255), (10, 38, 52, 255))

    # Twin overlapping rings.
    gold_ring(d, S / 2 - 82, S / 2, 200, 76)
    gold_ring(d, S / 2 + 82, S / 2, 200, 76)
    return img.resize((FINAL, FINAL), Image.LANCZOS)


def sonic3_icon():
    img = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    game_panel(d, (30, 18, 72, 255), (150, 110, 255, 255), (22, 12, 54, 255))

    # A radiant gold star.
    cx = cy = S / 2
    outer, inner_r = 300, 128
    pts = []
    for k in range(10):
        angle = -math.pi / 2 + k * math.pi / 5
        r = outer if k % 2 == 0 else inner_r
        pts.append((cx + r * math.cos(angle), cy + r * math.sin(angle)))
    d.polygon([(x + 22, y + 26) for x, y in pts], fill=(0, 0, 0, 120))
    d.polygon(pts, fill=(245, 197, 66, 255), outline=(200, 130, 30, 255))
    d.ellipse((cx - 34, cy - 34, cx + 34, cy + 34), fill=(200, 130, 30, 255))
    return img.resize((FINAL, FINAL), Image.LANCZOS)


def sonicknuckles_icon():
    img = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    inner = (40, 7, 10, 255)
    game_panel(d, (58, 10, 12, 255), (215, 64, 54, 255), inner)

    # A white crescent. The cut circle stays inside the inner disc, so
    # repainting it with the inner colour leaves a clean crescent.
    cx = cy = S / 2
    d.ellipse((cx - 265 + 22, cy - 265 + 26, cx + 265 + 22, cy + 265 + 26),
              fill=(0, 0, 0, 120))
    d.ellipse((cx - 265, cy - 265, cx + 265, cy + 265), fill=(240, 244, 255, 255))
    ox, oy, orr = cx + 115, cy - 55, 225
    d.ellipse((ox - orr, oy - orr, ox + orr, oy + orr), fill=inner)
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
    save("shinobi", shinobi_icon())
    save("sonic1", sonic1_icon())
    save("sonic2", sonic2_icon())
    save("sonic3", sonic3_icon())
    save("sonicknuckles", sonicknuckles_icon())


if __name__ == "__main__":
    main()
