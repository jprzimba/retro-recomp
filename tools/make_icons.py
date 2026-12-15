"""Generate the launcher and game icons.

Run from the repository root:
    python tools/make_icons.py

There are exactly two icons: the launcher icon and the generic game icon
(a retro gamepad, used for every game window and for the standalone game
executable). The icons are drawn at 4x and downsampled for clean edges,
then exported as multi-size .ico files used by the Windows resource
scripts.
"""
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
    """Generic retro game icon: a gamepad on the launcher's dark/gold panel.

    One icon for every game (no per-game artwork): shoulder buttons, a
    small screen with a pixel heart, a cross-shaped D-pad, four coloured
    action buttons, and select/start pills.
    """
    img = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)

    # Outer dark panel with a gold rim (same family as the launcher icon).
    rounded(d, (36, 36, S - 36, S - 36), 196, fill=(13, 19, 32, 255),
            outline=(212, 175, 55, 255), width=22)
    rounded(d, (92, 92, S - 92, S - 92), 150, outline=(38, 58, 92, 255), width=8)

    body = (42, 56, 84, 255)
    rim = (126, 150, 196, 255)
    dark = (16, 20, 30, 255)

    # Soft shadow under the pad.
    rounded(d, (194, 356, 874, 726), 150, fill=(0, 0, 0, 120))

    # Shoulder buttons peeking above the body.
    rounded(d, (236, 292, 398, 352), 26, fill=(24, 32, 50, 255),
            outline=rim, width=8)
    rounded(d, (626, 292, 788, 352), 26, fill=(24, 32, 50, 255),
            outline=rim, width=8)

    # Grips angling down from the lower corners (drawn before the body so
    # the seam is covered; only the tips stay visible).
    d.polygon([(212, 520), (340, 520), (306, 748), (192, 692)], fill=body)
    d.polygon([(812, 520), (684, 520), (718, 748), (832, 692)], fill=body)

    # Pad body.
    rounded(d, (172, 330, 852, 700), 150, fill=body, outline=rim, width=10)

    # Screen with a pixel heart.
    rounded(d, (382, 382, 642, 472), 28, fill=(8, 20, 28, 255),
            outline=(70, 110, 140, 255), width=6)
    heart = [
        "XX.XX",
        "XXXXX",
        "XXXXX",
        ".XXX.",
        "..X..",
    ]
    cell = 13
    hx = S // 2 - 5 * cell // 2
    hy = 427 - 5 * cell // 2
    for row, line in enumerate(heart):
        for col, ch in enumerate(line):
            if ch == "X":
                d.rectangle((hx + col * cell, hy + row * cell,
                             hx + (col + 1) * cell - 2, hy + (row + 1) * cell - 2),
                            fill=(255, 92, 110, 255))

    # D-pad: a plus sign with a gold pivot.
    cx, cy = 292, 545
    d.rectangle((cx - 42, cy - 92, cx + 42, cy + 92), fill=dark)
    d.rectangle((cx - 92, cy - 42, cx + 92, cy + 42), fill=dark)
    d.rectangle((cx - 42, cy - 92, cx + 42, cy + 92),
                outline=(200, 210, 225, 255), width=6)
    d.rectangle((cx - 92, cy - 42, cx + 92, cy + 42),
                outline=(200, 210, 225, 255), width=6)
    d.ellipse((cx - 18, cy - 18, cx + 18, cy + 18), fill=(212, 175, 55, 255))

    # Four action buttons in a diamond (top/right/bottom/left).
    bx, by = 690, 545
    buttons = [
        ((bx, by - 96), (245, 197, 66, 255)),    # gold
        ((bx + 96, by), (235, 70, 60, 255)),     # red
        ((bx, by + 96), (70, 200, 110, 255)),    # green
        ((bx - 96, by), (70, 140, 255, 255)),    # blue
    ]
    for (x, y), color in buttons:
        r = 54
        d.ellipse((x - r, y - r, x + r, y + r), fill=color, outline=dark, width=8)
        d.ellipse((x - 24, y - 30, x - 4, y - 10), fill=(255, 255, 255, 255))

    # Select / start pills.
    rounded(d, (430, 632, 495, 662), 15, fill=(200, 210, 225, 255))
    rounded(d, (529, 632, 594, 662), 15, fill=(200, 210, 225, 255))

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
