#!/usr/bin/env python3
"""Draw Tablestone's effect icons (original artwork) and write them as LVGL 8 alpha-8 images.

usage: python tools/make_icons.py      -> src/fonts/icons.c
Icons are drawn 4x large in white on transparent, then shrunk for smooth edges.
"""
import math, os
from PIL import Image, ImageDraw

S = 40            # final size (px)
DIE = 64          # dice for the roller: drawn bigger, scaled down on screen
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


def yugioh():
    im, d = canvas()
    d.polygon([(80, 6), (154, 146), (6, 146)], fill=255)          # pyramid
    for y in (62, 104):                                            # stepped bands
        d.rectangle([0, y, 160, y + 7], fill=0)
    d.polygon([(80, 82), (100, 126), (60, 126)], fill=0)           # doorway
    return im


def riftbound():
    im, d = canvas()
    d.polygon([(80, 4), (140, 80), (80, 156), (20, 80)], fill=255)   # crystal
    d.polygon([(84, 4), (70, 52), (94, 84), (64, 120), (80, 156), (74, 156), (54, 120), (82, 84), (58, 52), (76, 4)],
              fill=0)                                                # the rift through it
    return im


def fab():
    im, d = canvas()
    d.ellipse([22, 56, 138, 156], fill=255)                          # blood drop
    d.polygon([(80, 2), (26, 96), (134, 96)], fill=255)
    d.polygon([(80, 30), (90, 46), (90, 118), (70, 118), (70, 46)], fill=0)   # sword blade
    d.rectangle([50, 112, 110, 122], fill=0)                         # guard
    d.rectangle([75, 122, 85, 146], fill=0)                          # grip
    return im


def swu():
    im, d = canvas()
    d.ellipse([36, 36, 124, 124], fill=255)                          # planet
    ring = Image.new("L", (B, B), 0)
    rd = ImageDraw.Draw(ring)
    rd.ellipse([2, 62, 158, 98], outline=255, width=12)
    ring = ring.rotate(-22, resample=Image.BICUBIC, center=(80, 80))
    gap = Image.new("L", (B, B), 0)                                  # dark edge where the ring crosses the planet
    gd = ImageDraw.Draw(gap)
    gd.ellipse([-6, 54, 166, 106], outline=255, width=28)
    gap = gap.rotate(-22, resample=Image.BICUBIC, center=(80, 80))
    px, gp, rp = im.load(), gap.load(), ring.load()
    for y in range(B):
        for x in range(B):
            if gp[x, y] > 128 and y > 80 - (x - 80) * 0.4 - 4 and px[x, y]:
                px[x, y] = 0
            if rp[x, y] > px[x, y] and not (y < 80 - (x - 80) * 0.4 and (x - 80) ** 2 + (y - 80) ** 2 < 46 ** 2):
                px[x, y] = rp[x, y]
    return im


def sorcery():
    im, d = canvas()
    d.ellipse([10, 14, 142, 146], fill=255)                          # crescent moon
    d.ellipse([44, 2, 166, 124], fill=0)
    pts = []
    for i in range(10):                                              # star in its hollow
        a = -math.pi / 2 + i * math.pi / 5
        r = 30 if i % 2 == 0 else 12
        pts.append((112 + r * math.cos(a), 98 + r * math.sin(a)))
    d.polygon(pts, fill=255)
    return im


def palworld():
    im, d = canvas()
    d.ellipse([38, 76, 122, 150], fill=255)                          # pad
    for (x, y, r) in ((26, 68, 17), (58, 34, 18), (102, 34, 18), (134, 68, 17)):   # toes
        d.ellipse([x - r, y - r - 4, x + r, y + r + 4], fill=255)
    return im


def onepiece():
    im, d = canvas()
    d.ellipse([4, 92, 156, 138], fill=255)                           # brim
    d.chord([36, 30, 124, 138], 180, 360, fill=255)                  # crown of the hat
    d.rectangle([36, 82, 124, 96], fill=0)                           # band
    d.rectangle([36, 84, 124, 94], fill=0)
    return im


def custom():
    im, d = canvas()
    hexa = [(80 + 74 * math.cos(math.radians(a)), 80 + 74 * math.sin(math.radians(a))) for a in range(-90, 270, 60)]
    d.polygon(hexa, fill=255)                                        # a die (d20 outline)
    tri = [(80, 34), (122, 106), (38, 106)]
    d.polygon(tri, fill=0)
    d.polygon([(80, 48), (110, 100), (50, 100)], fill=255)
    for (a, b) in (((80, 6), (80, 34)), ((144, 117), (122, 106)), ((16, 117), (38, 106))):
        d.line([a, b], fill=0, width=8)
    return im


# ---- dice for the roller: a solid face (number goes on top) with darker facet edges
EDGE = 150   # facet lines: partly see-through, so they read as darker than the die


def poly(n, r, rot=-90, cx=80, cy=80):
    return [(cx + r * math.cos(math.radians(rot + i * 360 / n)), cy + r * math.sin(math.radians(rot + i * 360 / n)))
            for i in range(n)]


def die_d4():
    im, d = canvas()
    t = poly(3, 84, cy=96)
    d.polygon(t, fill=255)
    for p in t: d.line([p, (80, 96)], fill=EDGE, width=5)
    return im


def die_d6():
    im, d = canvas()
    d.rounded_rectangle([10, 10, 150, 150], radius=26, fill=255)
    d.rounded_rectangle([24, 24, 136, 136], radius=16, outline=EDGE, width=5)
    return im


def die_d8():
    im, d = canvas()
    q = [(80, 2), (150, 80), (80, 158), (10, 80)]
    d.polygon(q, fill=255)
    d.line([(10, 80), (150, 80)], fill=EDGE, width=5)
    return im


def die_d10():
    im, d = canvas()
    k = [(80, 2), (150, 70), (80, 158), (10, 70)]
    d.polygon(k, fill=255)
    d.line([(10, 70), (80, 104), (150, 70)], fill=EDGE, width=5)
    d.line([(80, 104), (80, 158)], fill=EDGE, width=5)
    return im


def die_d12():
    im, d = canvas()
    outer = poly(5, 80)
    d.polygon(outer, fill=255)
    inner = poly(5, 42)
    d.polygon(inner, outline=EDGE, width=5)
    for p, o in zip(inner, outer):
        d.line([p, o], fill=EDGE, width=5)
    return im


def die_d20():
    im, d = canvas()
    h = poly(6, 80)
    d.polygon(h, fill=255)
    t = poly(3, 50, rot=-90, cy=88)
    d.polygon(t, outline=EDGE, width=5)
    for a, b in ((t[0], h[0]), (t[0], h[1]), (t[0], h[5]), (t[1], h[1]), (t[1], h[2]), (t[1], h[3]),
                 (t[2], h[3]), (t[2], h[4]), (t[2], h[5])):
        d.line([a, b], fill=EDGE, width=5)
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


ICONS = [("ico_pointer", pointer), ("logo_magic", magic), ("logo_lorcana", lorcana), ("logo_yugioh", yugioh), ("logo_rift", riftbound), ("logo_fab", fab), ("logo_swu", swu),
         ("logo_sorcery", sorcery), ("logo_pal", palworld), ("logo_onepiece", onepiece), ("logo_custom", custom),
         ("die_d4", die_d4), ("die_d6", die_d6), ("die_d8", die_d8), ("die_d10", die_d10), ("die_d12", die_d12),
         ("die_d20", die_d20), ("ico_cmd", shield), ("ico_crown", crown), ("ico_infect", poison), ("ico_energy", energy), ("ico_exp", experience), ("ico_rad", radiation), ("ico_toxic", flask), ("ico_lifelink", lifelink),
         ("ico_double", double_strike), ("ico_lose", lose), ("ico_drain", drain), ("ico_damage", damage)]


LOGO_DIR = os.path.join(os.path.dirname(__file__), "..", "art", "logos")


def from_file(path):
    """A picture you supplied (art/logos/<icon name>.png): its shape becomes the icon, centred in the square.
    Transparent PNGs use their alpha; otherwise whatever stands out from the background corner colour."""
    im = Image.open(path)
    if im.mode in ("RGBA", "LA") or "transparency" in im.info:
        m = im.convert("RGBA").getchannel("A")
    else:
        g = im.convert("L")
        bg = g.getpixel((0, 0))
        m = g.point(lambda v: min(255, abs(v - bg) * 3))
    box = m.point(lambda v: 255 if v > 24 else 0).getbbox()
    if box: m = m.crop(box)
    side = max(m.size)
    sq = Image.new("L", (side, side), 0)
    sq.paste(m, ((side - m.width) // 2, (side - m.height) // 2))
    return sq.resize((B, B), Image.LANCZOS)


def main():
    out = os.path.join(os.path.dirname(__file__), "..", "src", "fonts", "icons.c")
    with open(out, "w", newline="\n") as f:
        f.write("// Generated by tools/make_icons.py - original artwork, alpha-8 (recolour with img_recolor); dice are white + alpha so they can spin.\n")
        f.write('#include <lvgl.h>\n\n')
        for name, fn in ICONS:
            own = os.path.join(LOGO_DIR, name + ".png")
            im = (from_file(own) if os.path.exists(own) else fn())
            sz = DIE if name.startswith("die_") else S
            im = im.resize((sz, sz), Image.LANCZOS)
            px = list(im.getdata())
            # The dice spin and scale, which LVGL only does for colour images: white RGB565 + alpha.
            spin = name.startswith("die_")
            data = [b for v in px for b in (0xFF, 0xFF, v)] if spin else px
            cf = "LV_IMG_CF_TRUE_COLOR_ALPHA" if spin else "LV_IMG_CF_ALPHA_8BIT"
            f.write(f"static const uint8_t {name}_map[] = {{\n")
            for i in range(0, len(data), 20):
                f.write("  " + ", ".join(f"0x{v:02X}" for v in data[i:i + 20]) + ",\n")
            f.write("};\n")
            f.write(f"const lv_img_dsc_t {name} = {{{{{cf}, 0, 0, {sz}, {sz}}}, {len(data)}, {name}_map}};\n\n")
            im.resize((S * 3, S * 3), Image.NEAREST).save(os.path.join(os.environ.get("ICON_PREVIEW", "."), name + ".png")) \
                if os.environ.get("ICON_PREVIEW") else None
    print("wrote", os.path.abspath(out))


if __name__ == "__main__":
    main()
