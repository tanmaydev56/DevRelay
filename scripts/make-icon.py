"""Draws assets/devrelay.ico. Needs Pillow; only run it to change the icon."""
from pathlib import Path
from PIL import Image, ImageDraw

S = 1024
a, b = (72, 160, 255), (24, 70, 214)
img = Image.new("RGBA", (S, S))
px = img.load()
for y in range(S):
    for x in range(S):
        t = (x + y) / (2 * S)
        px[x, y] = tuple(round(a[i] + (b[i] - a[i]) * t) for i in range(3)) + (255,)
mask = Image.new("L", (S, S))
ImageDraw.Draw(mask).rounded_rectangle((40, 40, S - 40, S - 40), 280, fill=255)
img.putalpha(mask)
d = ImageDraw.Draw(img)
for cx in (0.27, 0.51):
    pts = [(S * cx, S * 0.31), (S * (cx + 0.19), S * 0.5), (S * cx, S * 0.69)]
    d.line(pts, fill=(255, 255, 255, 255), width=104, joint="curve")
    for p in (pts[0], pts[2]):
        d.ellipse((p[0] - 52, p[1] - 52, p[0] + 52, p[1] + 52), fill=(255, 255, 255, 255))
out = Path(__file__).resolve().parent.parent / "assets" / "devrelay.ico"
img.save(out, sizes=[(n, n) for n in (16, 20, 24, 32, 40, 48, 64, 128, 256)])
