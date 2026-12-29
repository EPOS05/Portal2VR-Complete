#!/usr/bin/env python3
# Portal VR Complete. Copyright (C) 2026 EPOS05
# SPDX-License-Identifier: GPL-3.0-only
"""Draws the launcher's two backgrounds (original art, nothing taken from the games):

    python tools/make_backgrounds.py

Writes launcher/assets/backgrounds/portal1.jpg (a clean test chamber) and portal2.jpg (a broken one).
To use your own pictures instead, put portal1.png / portal2.png in that folder; they win over these."""
import math
import random
from pathlib import Path

from PIL import Image, ImageChops, ImageDraw, ImageFilter

OUT = Path(__file__).resolve().parent.parent / "launcher" / "assets" / "backgrounds"
W, H, SS = 1600, 1000, 2                    # picture size, and how much finer it is drawn
VP, F = (1100, 430), 900.0                  # where the room runs to, and the lens
LEFT, RIGHT, TOP, FLOOR, BACK, CELL = -9.0, 4.5, -4.5, 4.5, 16.5, 1.5


def project(p):
    x, y, z = p
    return (VP[0] + F * x / z) * SS, (VP[1] + F * y / z) * SS


def shade(base, fog, lamp, p, tone):
    near = max(0.0, 1.0 - math.dist(p, lamp) / 15.0) ** 1.6
    haze = min(1.0, max(0.0, (p[2] - 3.0) / 22.0))
    out = []
    for i in range(3):
        v = base[i] * (0.22 + 0.85 * near) * tone
        out.append(int(max(0, min(255, v + (fog[i] - v) * haze))))
    return tuple(out)


def panels():
    """Every square of the room as (which side, four corners)."""
    def steps(a, b):
        n = int(round((b - a) / CELL))
        return [a + i * CELL for i in range(n)]

    for x in steps(LEFT, RIGHT):
        for z in steps(1.5, BACK):
            for side, y in (("floor", FLOOR), ("ceiling", TOP)):
                yield side, [(x, y, z), (x + CELL, y, z), (x + CELL, y, z + CELL), (x, y, z + CELL)]
    for y in steps(TOP, FLOOR):
        for z in steps(1.5, BACK):
            for side, x in (("left", LEFT), ("right", RIGHT)):
                yield side, [(x, y, z), (x, y, z + CELL), (x, y + CELL, z + CELL), (x, y + CELL, z)]
        for x in steps(LEFT, RIGHT):
            yield "back", [(x, y, BACK), (x + CELL, y, BACK), (x + CELL, y + CELL, BACK), (x, y + CELL, BACK)]


def centre(corners):
    return tuple(sum(c[i] for c in corners) / len(corners) for i in range(3))


def glow(picture, box, colour, blur, strength=1.0):
    layer = Image.new("RGB", picture.size, (0, 0, 0))
    ImageDraw.Draw(layer).ellipse(box, fill=tuple(int(v * strength) for v in colour))
    return ImageChops.screen(picture, layer.filter(ImageFilter.GaussianBlur(blur)))


def around(p, rx, ry):
    x, y = project(p)
    return (x - rx * SS, y - ry * SS, x + rx * SS, y + ry * SS)


def chamber(seed, broken):
    rng = random.Random(seed)
    base = (112, 132, 152) if broken else (150, 162, 172)
    fog = (20, 30, 42) if broken else (58, 72, 88)
    lamp = (2.0, -4.0, 11.0)
    img = Image.new("RGB", (W * SS, H * SS), (8, 11, 15))
    draw = ImageDraw.Draw(img)
    loose = []
    for side, corners in sorted(panels(), key=lambda s: -centre(s[1])[2]):
        if broken and rng.random() < (0.16 if side in ("floor", "ceiling") else 0.07):
            if rng.random() < 0.7:
                loose.append((side, corners))           # hangs or lies askew; its hole stays dark
            continue
        tone = {"floor": 1.08, "ceiling": 0.8, "back": 1.0, "left": 0.82, "right": 1.0}[side]
        tone *= rng.uniform(0.9, 1.06)
        flat = [project(c) for c in corners]
        draw.polygon(flat, fill=shade(base, fog, lamp, centre(corners), tone))
        draw.line(flat + flat[:1], fill=(9, 12, 16), width=3 * SS)

    for side, corners in loose:
        mid = centre(corners)
        turn, tip = rng.uniform(-0.5, 0.5), rng.uniform(-0.6, 0.6)
        inward = {"floor": (0, -1, 0), "ceiling": (0, 1, 0), "left": (1, 0, 0), "right": (-1, 0, 0),
                  "back": (0, 0, -1)}[side]
        moved = []
        for c in corners:
            dx, dy, dz = (c[i] - mid[i] for i in range(3))
            dx, dz = dx * math.cos(turn) - dz * math.sin(turn), dx * math.sin(turn) + dz * math.cos(turn)
            lift = 0.25 + abs(tip * (dx + dz)) * 0.5
            moved.append((mid[0] + dx + inward[0] * lift, mid[1] + dy + inward[1] * lift,
                          max(1.0, mid[2] + dz + inward[2] * lift)))
        flat = [project(c) for c in moved]
        draw.polygon(flat, fill=shade(base, fog, lamp, mid, rng.uniform(0.85, 1.25)))
        draw.line(flat[:2], fill=(108, 128, 146), width=SS)

    if broken:
        for _ in range(16):                             # loose cables from the ceiling
            x, z = rng.uniform(-6, 4), rng.uniform(6, 15)
            x2, z2 = x + rng.uniform(-2.5, 2.5), z + rng.uniform(-1, 1)
            sag = rng.uniform(1.5, 5.0)
            path = [project((x + (x2 - x) * t, TOP + sag * 4 * t * (1 - t), z + (z2 - z) * t))
                    for t in (i / 24 for i in range(25))]
            draw.line(path, fill=(7, 9, 12), width=int(70 * SS / z), joint="curve")
    img = glow(img, around(lamp, 170, 90), (170, 200, 225), 70 * SS, 0.8 if broken else 0.65)
    img = img.resize((W, H), Image.Resampling.LANCZOS)

    # darker towards the left and the corners, so the logo, panel and small print stand out
    mask = Image.new("L", (W // 8, H // 8))
    px = mask.load()
    for j in range(mask.height):
        for i in range(mask.width):
            u, v = i / (mask.width - 1), j / (mask.height - 1)
            dim = 0.45 * max(0.0, 1 - u / 0.6) + 0.5 * max(0.0, math.hypot(u - 0.6, v - 0.45) - 0.35)
            dim += 0.45 * max(0.0, (v - 0.8) / 0.2)
            px[i, j] = int(255 * min(0.8, dim))
    return Image.composite(Image.new("RGB", (W, H), (7, 10, 14)), img, mask.resize((W, H), Image.Resampling.BICUBIC))


if __name__ == "__main__":
    OUT.mkdir(parents=True, exist_ok=True)
    for name, seed, broken in (("portal1", 3, False), ("portal2", 11, True)):
        chamber(seed, broken).save(OUT / f"{name}.jpg", quality=88)
        print(OUT / f"{name}.jpg")
