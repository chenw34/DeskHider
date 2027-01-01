"""Generate assets/icon.ico for DeskHider (multi-size, 32bpp BGRA, no third-party deps)."""
import math
import os
import struct

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, "assets", "icon.ico")
SIZES = [16, 24, 32, 48]

TOP = (76, 111, 255)     # #4C6FFF
BOTTOM = (123, 77, 255)  # #7B4DFF
WHITE = (255, 255, 255)


def clamp(x, a=0.0, b=1.0):
    return a if x < a else b if x > b else x


def sdf_round_box(px, py, cx, cy, hw, hh, r):
    dx = abs(px - cx) - (hw - r)
    dy = abs(py - cy) - (hh - r)
    ox = max(dx, 0.0)
    oy = max(dy, 0.0)
    return math.hypot(ox, oy) + min(max(dx, dy), 0.0) - r


def seg_dist(px, py, ax, ay, bx, by):
    vx, vy = bx - ax, by - ay
    wx, wy = px - ax, py - ay
    t = clamp((wx * vx + wy * vy) / (vx * vx + vy * vy))
    return math.hypot(wx - t * vx, wy - t * vy)


def sample(u, v):
    """u, v in 0..1. Returns (r, g, b, a) floats 0..255 / alpha 0..1."""
    # background: rounded square with small margin
    bg = sdf_round_box(u, v, 0.5, 0.5, 0.47, 0.47, 0.22)
    if bg > 0.0:
        return 0.0, 0.0, 0.0, 0.0
    t = clamp(v)
    r = TOP[0] + (BOTTOM[0] - TOP[0]) * t
    g = TOP[1] + (BOTTOM[1] - TOP[1]) * t
    b = TOP[2] + (BOTTOM[2] - TOP[2]) * t

    # glyph: monitor outline + stand + base (design coordinates on a 32 grid)
    gx, gy = u * 32.0, v * 32.0
    sw = 2.0
    d_screen = abs(sdf_round_box(gx, gy, 16.0, 14.0, 9.5, 6.5, 1.6)) - sw * 0.5
    d_neck = seg_dist(gx, gy, 16.0, 20.5, 16.0, 24.2) - sw * 0.5
    d_base = seg_dist(gx, gy, 10.5, 25.0, 21.5, 25.0) - sw * 0.5 + 0.15
    d = min(d_screen, d_neck, d_base)
    if d <= 0.0:
        cov = 1.0 if d < -0.15 else clamp(0.5 - d / 0.3)
        r = r + (WHITE[0] - r) * cov
        g = g + (WHITE[1] - g) * cov
        b = b + (WHITE[2] - b) * cov
    return r, g, b, 1.0


def render(size):
    ss = 4
    rows = []
    for y in range(size):
        row = bytearray()
        for x in range(size):
            ar = ag = ab = aa = 0.0
            for sy in range(ss):
                for sx in range(ss):
                    u = (x + (sx + 0.5) / ss) / size
                    v = (y + (sy + 0.5) / ss) / size
                    r, g, b, a = sample(u, v)
                    ar += r * a
                    ag += g * a
                    ab += b * a
                    aa += a
            n = ss * ss
            if aa > 0:
                r, g, b = ar / aa, ag / aa, ab / aa
            else:
                r = g = b = 0.0
            alpha = aa / n
            row += bytes((int(round(b)), int(round(g)), int(round(r)), int(round(alpha * 255))))
        rows.append(bytes(row))
    return rows


def make_image(size):
    rows = render(size)  # top-down
    hdr = struct.pack("<IIIHHIIIIII", 40, size, size * 2, 1, 32, 0,
                      size * size * 4, 0, 0, 0, 0)
    pixels = b"".join(reversed(rows))  # bottom-up
    mask_stride = ((size + 31) // 32) * 4
    mask = bytes(mask_stride * size)
    return hdr + pixels + mask


def main():
    images = [(s, make_image(s)) for s in SIZES]
    out = bytearray()
    out += struct.pack("<HHH", 0, 1, len(images))
    offset = 6 + 16 * len(images)
    for size, data in images:
        out += struct.pack("<BBBBHHII", size if size < 256 else 0, size if size < 256 else 0,
                           0, 0, 1, 32, len(data), offset)
        offset += len(data)
    for _, data in images:
        out += data
    os.makedirs(os.path.dirname(OUT), exist_ok=True)
    with open(OUT, "wb") as f:
        f.write(out)
    print("wrote", OUT, len(out), "bytes")


if __name__ == "__main__":
    main()
