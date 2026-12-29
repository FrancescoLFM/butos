#!/usr/bin/env python3
"""Draws the wallpaper, butos.png, as an SVG on standard output.

It was turned into a PNG once, on macOS (any program that knows SVG will do):
    wallpaper.py ../../../../book/public/mascot.png > w.svg
    sips -s format png w.svg --out butos.png
icon-*.png are book/public/icon.png, smaller.
"""
import base64
import math
import random
import sys

W, H = 1920, 1200
random.seed(7)


def hill(y, height, waves, color):
    points = []
    for x in range(0, W + 41, 40):
        points.append((x, y - height * sum(a * math.sin(x * f / W * math.tau + p) for a, f, p in waves)))
    d = "M0 %d L" % H + " L".join("%d %d" % p for p in points) + " L%d %d Z" % (W, H)
    return '<path d="%s" fill="%s"/>' % (d, color), points


def height_at(points, x):
    i = min(int(x // 40), len(points) - 2)
    t = (x - points[i][0]) / 40
    return points[i][1] * (1 - t) + points[i + 1][1] * t


def tree(x, y, h, color):
    """A fir, of three tiers"""
    w = h * 0.42
    d = ""
    for k, (top, bottom, half) in enumerate(((0, 0.45, 0.5), (0.22, 0.72, 0.75), (0.46, 1, 1))):
        d += "M%.1f %.1f L%.1f %.1f L%.1f %.1f Z " % (x, y - h * (1 - top), x + w * half / 2, y - h * (1 - bottom),
                                                    x - w * half / 2, y - h * (1 - bottom))
    return '<path d="%s" fill="%s"/>' % (d, color)


def main():
    with open(sys.argv[1], "rb") as f:
        mascot = base64.b64encode(f.read()).decode()
    out = ['<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 %d %d" width="%d" height="%d">' % (W, H, W, H),
           '<defs><linearGradient id="sky" x1="0" y1="0" x2="0" y2="1">'
           '<stop offset="0" stop-color="#17100d"/><stop offset="0.55" stop-color="#3a2419"/>'
           '<stop offset="0.8" stop-color="#7a4424"/></linearGradient>'
           '<radialGradient id="glow"><stop offset="0" stop-color="#f5d9ac" stop-opacity="0.32"/>'
           '<stop offset="1" stop-color="#f5d9ac" stop-opacity="0"/></radialGradient></defs>',
           '<rect x="0" y="0" width="%d" height="%d" fill="url(#sky)"/>' % (W, H)]
    for _ in range(170):
        out.append('<circle cx="%d" cy="%d" r="%.1f" fill="#f5d9ac" opacity="%.2f"/>' % (
            random.randrange(W), random.randrange(650), random.uniform(0.8, 1.9), random.uniform(0.25, 0.8)))
    out.append('<circle cx="1330" cy="330" r="330" fill="url(#glow)"/><circle cx="1330" cy="330" r="82" fill="#f5d9ac"/>')
    layers = (
        (790, 50, ((1, 1.3, 0.4), (0.5, 3.1, 2)), "#5a3420", 90, (34, 60)),
        (890, 46, ((1, 0.9, 2.4), (0.4, 2.7, 0)), "#40261a", 60, (60, 110)),
        (1010, 40, ((1, 1.1, 5), (0.3, 3.3, 1)), "#291a13", 26, (120, 210)),
    )
    for n, (y, height, waves, color, trees, sizes) in enumerate(layers):
        path, points = hill(y, height, waves, color)
        for x in sorted(random.randrange(W) for _ in range(trees)):
            if n == 2 and 700 < x < 1220:
                continue            # room for the mascot
            out.append(tree(x, height_at(points, x) + 6, random.randrange(*sizes), color))
        out.append(path)
    # The snow it sits on
    path, _ = hill(1075, 16, ((1, 1, -1.57), (0.3, 3, 1)), "#c4a27a")
    out.append(path)
    out.append('<ellipse cx="960" cy="1076" rx="185" ry="15" fill="#5a3420" opacity="0.45"/>')
    out.append('<image x="807" y="640" width="306" height="442" href="data:image/png;base64,%s"/>' % mascot)
    out.append("</svg>")
    print("\n".join(out))


if __name__ == "__main__":
    main()
