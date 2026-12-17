#!/usr/bin/env python3
"""Draw Tablestone's effect icons (original artwork) and write them as LVGL 8 alpha-8 images.

usage: python tools/make_icons.py      -> src/fonts/icons.c
Icons are drawn 4x large in white on transparent, then shrunk for smooth edges.
"""
import math, os
from PIL import Image, ImageDraw

S = 40            # final size (px)
K = 4             # supersampling
B = S * K


def canvas():
    im = Image.new("L", (B, B), 0)
    return im, ImageDraw.Draw(im)


def heart(d, cx, cy, r, fill=255):
    # two circles + a triangle
    d.ellipse([cx - 2 * r, cy - r, cx, cy + r], fill=fill)
    d.ellipse([cx, cy - r, cx + 2 * r, cy + r], fill=fill)
    d.polygon([(cx - 2 * r + 4, cy + r * 0.35), (cx + 2 * r - 4, cy + r * 0.35), (cx, cy + 2.3 * r)], fill=fill)


def crown():
    im, d = canvas()
    d.polygon([(20, 120), (20, 50), (50, 85), (80, 30), (110, 85), (140, 50), (140, 120)], fill=255)
    d.rectangle([20, 128, 140, 142], fill=255)
    for x in (20, 80, 140):
        d.ellipse([x - 11, (50 if x != 80 else 30) - 22, x + 11, (50 if x != 80 else 30)], fill=255)
    return im


def shield():
    im, d = canvas()
    d.polygon([(18, 14), (142, 14), (142, 78), (80, 152), (18, 78)], fill=255)
    pts = []
    for i in range(10):                              # star cut-out
        a = -math.pi / 2 + i * math.pi / 5
        r = 40 if i % 2 == 0 else 16
        pts.append((80 + r * math.cos(a), 70 + r * math.sin(a)))
    d.polygon(pts, fill=0)
    return im


def poison():
    im, d = canvas()
    d.ellipse([22, 34, 138, 138], fill=255)
    d.ellipse([40, 52, 120, 120], fill=0)
    d.polygon([(76, 4), (88, 4), (86, 156), (78, 156)], fill=255)   # the slash through the ring
    d.polygon([(74, 20), (90, 20), (88, 140), (76, 140)], fill=255)
    return im


def energy():
    im, d = canvas()
    d.polygon([(18, 10), (142, 10), (148, 66), (80, 154), (12, 66)], fill=255)
    d.polygon([(70, 24), (112, 24), (90, 72), (118, 72), (66, 140), (78, 88), (48, 88)], fill=0)   # bolt
    return im


def experience():
    im, d = canvas()
    d.polygon([(10, 22), (150, 22), (146, 90), (80, 152), (14, 90)], fill=255)
    d.rectangle([72, 22, 88, 152], fill=0)           # split down the middle
    d.ellipse([52, 8, 108, 64], fill=0)
    d.ellipse([62, 18, 98, 54], fill=255)            # the cup at the top
    d.rectangle([62, 18, 98, 34], fill=0)
    d.rectangle([76, 46, 84, 140], fill=255)         # stem
    return im


def radiation():
    im, d = canvas()
    for a in (-90, 30, 150):
        d.pieslice([6, 6, 154, 154], a - 30, a + 30, fill=255)
    d.ellipse([52, 52, 108, 108], fill=0)
    d.ellipse([64, 64, 96, 96], fill=255)
    return im


def magic():
    im, d = canvas()
    pts = [(16, 100), (22, 44), (36, 84), (50, 24), (64, 80), (80, 2), (96, 80), (110, 24), (124, 84), (138, 44), (144, 100)]
    for t in range(1, 10):                           # concave sweep down to the point
        a = t / 10
        pts.append((80 + 64 * (1 - a) ** 2.2, 100 + 58 * a))
    pts.append((80, 158))
    for t in range(9, 0, -1):
        a = t / 10
        pts.append((80 - 64 * (1 - a) ** 2.2, 100 + 58 * a))
    d.polygon(pts, fill=255)
    return im


def lorcana():
    im, d = canvas()
    d.ellipse([6, 6, 154, 154], fill=255)
    d.ellipse([22, 22, 138, 138], fill=0)
    for a in (35, 125, 215, 305):                     # sweeping gaps in the ring
        r = math.radians(a)
        cx, cy = 80 + 70 * math.cos(r), 80 + 70 * math.sin(r)
        d.ellipse([cx - 9, cy - 9, cx + 9, cy + 9], fill=0)
    star = []
    for i in range(8):                               # long four-point star
        ang = -math.pi / 2 + i * math.pi / 4
        rr = (70 if i % 4 == 0 else 52) if i % 2 == 0 else 16
        star.append((80 + rr * math.cos(ang), 80 + rr * math.sin(ang)))
    d.polygon(star, fill=255)
    return im


def pointer():
    im, d = canvas()
    d.polygon([(42, 0), (118, 0), (80, 46)], fill=255)   # top part of the image, pointing down
    return im


def droplet():
    im, d = canvas()
    d.ellipse([30, 60, 130, 152], fill=255)
    d.polygon([(80, 6), (34, 92), (126, 92)], fill=255)
    d.ellipse([58, 86, 102, 130], fill=0)            # hollow core
    d.ellipse([68, 96, 92, 120], fill=255)
    return im


def flask():
    im, d = canvas()
    d.rectangle([62, 10, 98, 60], fill=255)
    d.rectangle([52, 6, 108, 20], fill=255)
    d.polygon([(62, 56), (98, 56), (146, 140), (14, 140)], fill=255)
    d.rounded_rectangle([14, 126, 146, 152], radius=12, fill=255)
    for (x, y, r) in ((60, 118, 10), (92, 104, 7), (104, 128, 8)):   # bubbles
        d.ellipse([x - r, y - r, x + r, y + r], fill=0)
    return im


def lifelink():
    im, d = canvas()
    heart(d, 80, 58, 36)
    d.rectangle([72, 52, 88, 118], fill=0)            # plus
    d.rectangle([47, 77, 113, 93], fill=0)
    return im


def sword(d, x, top, bottom):
    d.polygon([(x, top), (x - 12, top + 22), (x - 12, bottom - 40), (x + 12, bottom - 40), (x + 12, top + 22)], fill=255)
    d.rectangle([x - 30, bottom - 42, x + 30, bottom - 30], fill=255)    # guard
    d.rectangle([x - 7, bottom - 30, x + 7, bottom - 8], fill=255)       # grip
    d.ellipse([x - 12, bottom - 14, x + 12, bottom + 8], fill=255)       # pommel


def double_strike():
    im, d = canvas()
    sword(d, 48, 8, 146)
    sword(d, 112, 8, 146)
    return im


def lose():
    im, d = canvas()
    heart(d, 80, 58, 36)
    d.rectangle([46, 77, 114, 93], fill=0)            # minus
    return im


def drain():
    im, d = canvas()
    heart(d, 54, 40, 26)                             # life leaves the target...
    d.rectangle([60, 104, 124, 120], fill=255)       # ...and flows to the attacker
    d.polygon([(118, 86), (154, 112), (118, 138)], fill=255)
    d.rectangle([44, 72, 60, 120], fill=255)
    return im


def damage():
    im, d = canvas()
    pts = []
    for i in range(16):                              # starburst
        a = -math.pi / 2 + i * math.pi / 8
        r = 74 if i % 2 == 0 else 34
        pts.append((80 + r * math.cos(a), 80 + r * math.sin(a)))
    d.polygon(pts, fill=255)
    return im


ICONS = [("ico_pointer", pointer), ("logo_magic", magic), ("logo_lorcana", lorcana), ("ico_cmd", shield), ("ico_crown", crown), ("ico_infect", poison), ("ico_energy", energy), ("ico_exp", experience), ("ico_rad", radiation), ("ico_toxic", flask), ("ico_lifelink", lifelink),
         ("ico_double", double_strike), ("ico_lose", lose), ("ico_drain", drain), ("ico_damage", damage)]


def main():
    out = os.path.join(os.path.dirname(__file__), "..", "src", "fonts", "icons.c")
    with open(out, "w", newline="\n") as f:
        f.write("// Generated by tools/make_icons.py - original artwork, alpha-8 (recolour with img_recolor).\n")
        f.write('#include <lvgl.h>\n\n')
        for name, fn in ICONS:
            im = fn().resize((S, S), Image.LANCZOS)
            px = list(im.getdata())
            f.write(f"static const uint8_t {name}_map[] = {{\n")
            for i in range(0, len(px), 20):
                f.write("  " + ", ".join(f"0x{v:02X}" for v in px[i:i + 20]) + ",\n")
            f.write("};\n")
            f.write(f"const lv_img_dsc_t {name} = {{{{LV_IMG_CF_ALPHA_8BIT, 0, 0, {S}, {S}}}, {S * S}, {name}_map}};\n\n")
            im.resize((S * 3, S * 3), Image.NEAREST).save(os.path.join(os.environ.get("ICON_PREVIEW", "."), name + ".png")) \
                if os.environ.get("ICON_PREVIEW") else None
    print("wrote", os.path.abspath(out))


if __name__ == "__main__":
    main()
