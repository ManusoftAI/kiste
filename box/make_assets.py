# Generates the app icons of the box (dark tile,
# coloured sign) as LVGL C files (112x112 ARGB8888). Background/gradients of an earlier
# glass look (background(), c_rgb565) are still there but not generated any more.
#   uv run --with pillow python box/make_assets.py
import math
import random
import re
from pathlib import Path
from PIL import Image, ImageDraw, ImageFilter

COMP = Path(__file__).resolve().parent / "firmware" / "components"
GLASS = COMP / "box_glass" / "assets"
N = 112
S = N * 4                      # draw 4x, then make smaller (smooth edges)

ORANGE = ((0xFF, 0x5A, 0x36), (0xFF, 0x5A, 0x36))
GREEN = ((0x30, 0xD1, 0x58), (0x30, 0xD1, 0x58))
BLUE = ((0x64, 0xD2, 0xFF), (0x64, 0xD2, 0xFF))


def lerp(a, b, t):
    return tuple(int(a[i] + (b[i] - a[i]) * t) for i in range(3))


def gradient(size, c0, c1, diagonal=True):
    w, h = size
    img = Image.new("RGB", size)
    px = img.load()
    for y in range(h):
        for x in range(w):
            t = (x + y) / (w + h - 2) if diagonal else y / (h - 1)
            px[x, y] = lerp(c0, c1, t)
    return img


# ------------------------------------------------------------------ Symbole

def glass_tile():
    """Flat dark tile."""
    tile = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    ImageDraw.Draw(tile).rounded_rectangle([0, 0, S - 1, S - 1], radius=S * 0.24, fill=(0x1C, 0x1C, 0x1E, 255))
    return tile


def glyph_layer(draw_fn, colors):
    """Draw the sign as a mask and fill it with the first colour."""
    m = Image.new("L", (S, S), 0)
    draw_fn(ImageDraw.Draw(m))
    out = Image.new("RGBA", (S, S), colors[0] + (0,))
    out.putalpha(m)
    return out


def icon_voice():
    c = S / 2
    lw = int(S * 0.045)

    def draw(d):
        d.rounded_rectangle([c - S * 0.10, S * 0.20, c + S * 0.10, S * 0.55], radius=S * 0.10, fill=255)
        d.arc([c - S * 0.19, S * 0.30, c + S * 0.19, S * 0.65], start=0, end=180, fill=255, width=lw)
        d.rectangle([c - lw / 2, S * 0.645, c + lw / 2, S * 0.78], fill=255)
        d.rounded_rectangle([c - S * 0.12, S * 0.76, c + S * 0.12, S * 0.80], radius=lw / 2, fill=255)

    img = glass_tile()
    img.alpha_composite(glyph_layer(draw, ORANGE))
    return img


def ring_mask(d, r, width, frac, track=False):
    c = S / 2
    box = [c - r, c - r, c + r, c + r]
    if track:
        d.arc(box, 0, 360, fill=255, width=width)
        return
    end = -90 + 360 * frac
    d.arc(box, -90, end, fill=255, width=width)
    for a in (-90, end):
        x = c + (r - width / 2) * math.cos(math.radians(a))
        y = c + (r - width / 2) * math.sin(math.radians(a))
        d.ellipse([x - width / 2, y - width / 2, x + width / 2, y + width / 2], fill=255)


def icon_usage():
    w = int(S * 0.09)
    r1, r2 = S * 0.37, S * 0.37 - w * 1.45
    img = glass_tile()
    for r, col in ((r1, (0x1F, 0x3A, 0x26)), (r2, (0x17, 0x34, 0x40))):
        m = Image.new("L", (S, S), 0)
        ring_mask(ImageDraw.Draw(m), r, w, 1, track=True)
        t = Image.new("RGBA", (S, S), col + (0,))
        t.putalpha(m)
        img.alpha_composite(t)
    img.alpha_composite(glyph_layer(lambda d: ring_mask(d, r1, w, 0.70), GREEN))
    img.alpha_composite(glyph_layer(lambda d: ring_mask(d, r2, w, 0.60), BLUE))
    return img


def icon_settings():
    c = S / 2
    lw = int(S * 0.055)

    def draw(d):
        # Gear: body + 8 teeth, hole in the middle
        r_body, r_tooth, tw = S * 0.245, S * 0.335, S * 0.105
        d.ellipse([c - r_body, c - r_body, c + r_body, c + r_body], fill=255)
        for k in range(8):
            a = math.radians(k * 45)
            ux, uy = math.cos(a), math.sin(a)
            vx, vy = -uy, ux
            pts = []
            for along, side in ((S * 0.15, -tw / 2), (r_tooth, -tw / 2 * 0.8), (r_tooth, tw / 2 * 0.8), (S * 0.15, tw / 2)):
                pts.append((c + ux * along + vx * side, c + uy * along + vy * side))
            d.polygon(pts, fill=255)
        r = S * 0.105
        d.ellipse([c - r, c - r, c + r, c + r], fill=0)

    img = glass_tile()
    img.alpha_composite(glyph_layer(draw, ((0xD1, 0xD1, 0xD6), (0xD1, 0xD1, 0xD6))))
    return img


# ------------------------------------------------------------------ Startbild

BOOT_W, BOOT_H = 336, 136
# Letters as lines, baseline y=0. main.cpp draws the dot of the i, it moves.
LETTERS = [(0, "M0-112V0M46-70L2-26M18-41L49 0"), (80, "M0-70V0"),
           (112, "M45-57C41-66 33-70 23-70C9-70 2-62 2-53C2-42 12-39 23-36C36-33 46-29 46-18C46-7 37 0 23 0C11 0 3-5 0-14"),
           (182, "M14-98V-20Q14 0 34 0H40M-4-70H38"),
           (238, "M3-36H67C67-57 54-70 35-70C15-70 2-55 2-35C2-15 15 0 36 0C48 0 58-5 64-14")]


def strokes(path):
    """SVG path (only M L H V C Q, absolute) as lists of points."""
    out, x, y = [], 0.0, 0.0
    for cmd, args in re.findall(r"([MLHVCQ])([^MLHVCQ]*)", path):
        v = [float(n) for n in re.findall(r"-?[\d.]+", args)]
        if cmd == "M":
            x, y = v
            out.append([(x, y)])
            continue
        if cmd == "H":
            pts = [(v[0], y)]
        elif cmd == "V":
            pts = [(x, v[0])]
        else:
            pts = list(zip(v[::2], v[1::2]))
        ctrl = [(x, y)] + pts
        n = len(ctrl) - 1
        steps = 60 if n > 1 else 40
        for i in range(1, steps + 1):
            t = i / steps
            out[-1].append(tuple(sum(math.comb(n, k) * (1 - t) ** (n - k) * t ** k * c[a] for k, c in enumerate(ctrl))
                                 for a in (0, 1)))
        x, y = pts[-1]
    return out


def boot_kiste():
    """Boot picture: "kiste" on black, without the dot of the i."""
    k, r = 4, 6.5
    img = Image.new("RGB", (BOOT_W * k, BOOT_H * k), (0, 0, 0))
    d = ImageDraw.Draw(img)
    for x0, path in LETTERS:
        for line in strokes(path):
            pts = [((14 + x0 + x) * k, (124 + y) * k) for x, y in line]
            d.line(pts, fill=(0xF4, 0xF2, 0xF0), width=int(2 * r * k))
            for x, y in pts:
                d.ellipse([x - r * k, y - r * k, x + r * k, y + r * k], fill=(0xF4, 0xF2, 0xF0))
    return img.resize((BOOT_W, BOOT_H), Image.LANCZOS)


# ------------------------------------------------------------------ Round button of a design (box_ui/themes)

BALL_R = 98


def ball(size, bg, stops, halo=None, glow=None):
    """Circle with a diagonal gradient on the ground of the design, with a dark ring or a glow around it."""
    k = 3
    c = size * k / 2
    circle = lambda r: ImageDraw.Draw(m).ellipse([c - r * k, c - r * k, c + r * k, c + r * k], fill=255)
    img = Image.new("RGB", (size * k, size * k), bg)
    if halo:
        m = Image.new("L", img.size, 0)
        circle(size / 2 - 1)
        img.paste(Image.new("RGB", img.size, halo), (0, 0), m)
    if glow:
        m = Image.new("L", img.size, 0)
        circle(BALL_R)
        m = m.filter(ImageFilter.GaussianBlur(11 * k)).point(lambda v: v * 6 // 10)
        img.paste(Image.new("RGB", img.size, glow), (0, 0), m)
    small = Image.new("RGB", (64, 64))
    for y in range(64):
        for x in range(64):
            t = min(1, max(0, (x + y - 18) / 90)) * (len(stops) - 1)
            i = min(int(t), len(stops) - 2)
            small.putpixel((x, y), lerp(stops[i], stops[i + 1], t - i))
    m = Image.new("L", img.size, 0)
    circle(BALL_R)
    img.paste(small.resize(img.size, Image.BICUBIC), (0, 0), m)
    return img.resize((size, size), Image.LANCZOS)


# ------------------------------------------------------------------ Hintergrund

def background():
    """Black with three dark spots of light (green top left, blue top right, orange bottom right)."""
    W = 480
    blobs = [((0.18, 0.22), (0x12, 0x3B, 0x2A), 0.45), ((0.85, 0.80), (0x3A, 0x1A, 0x10), 0.50),
             ((0.80, 0.15), (0x0E, 0x2A, 0x3D), 0.40)]
    img = Image.new("RGB", (W, W))
    px = img.load()
    rnd = random.Random(1)
    for y in range(W):
        for x in range(W):
            r = g = b = 0.0
            for (bx, by), col, rad in blobs:
                dist = math.hypot(x / W - bx, y / W - by) / (rad * math.sqrt(2))
                k = max(0.0, 1.0 - dist)
                k = k * k * (3 - 2 * k)   # weicher Rand
                r, g, b = r + col[0] * k, g + col[1] * k, b + col[2] * k
            px[x, y] = (int(min(255, r)), int(min(255, g)), int(min(255, b)))
    return img, rnd


# ------------------------------------------------------------------ C files

def c_argb(img, name, path, what):
    img = img.resize((N, N), Image.LANCZOS)
    px = img.load()
    data = []
    for y in range(N):
        for x in range(N):
            r, g, b, a = px[x, y]
            data += [b, g, r, a]
    write_c(path, name, data, N, N, "LV_COLOR_FORMAT_ARGB8888", 4, what)
    img.save(path.with_suffix(".png"))


def c_rgb565(img, name, path, what, rnd=None):
    w, h = img.size
    px = img.load()
    data = []
    for y in range(h):
        for x in range(w):
            r, g, b = px[x, y][:3]
            if rnd:   # Dithering: otherwise dark gradients would show steps in RGB565
                r = min(255, max(0, r + rnd.uniform(-4, 4)))
                g = min(255, max(0, g + rnd.uniform(-2, 2)))
                b = min(255, max(0, b + rnd.uniform(-4, 4)))
            v = (int(r) >> 3) << 11 | (int(g) >> 2) << 5 | (int(b) >> 3)
            data += [v & 0xFF, v >> 8]
    write_c(path, name, data, w, h, "LV_COLOR_FORMAT_RGB565", 2, what)


def c_a8(img, name, path, what):
    """Only the shape, LVGL gives it the colour (image_recolor)."""
    img = img.convert("L")
    top = max(img.getdata())
    write_c(path, name, [min(255, v * 255 // top) for v in img.getdata()], *img.size, "LV_COLOR_FORMAT_A8", 1, what)


def write_c(path, name, data, w, h, cf, bpp, what):
    path.parent.mkdir(parents=True, exist_ok=True)
    lines = [", ".join(f"0x{v:02x}" for v in data[i:i + 32]) for i in range(0, len(data), 32)]
    body = ",\n  ".join(lines)
    path.write_text(f'''// Generated by box/make_assets.py: {what} ({w}x{h})
#include "lvgl.h"

static const LV_ATTRIBUTE_LARGE_CONST uint8_t {name}_map[] = {{
  {body}
}};

const lv_image_dsc_t {name} = {{
  .header.magic = LV_IMAGE_HEADER_MAGIC,
  .header.cf = {cf},
  .header.flags = 0,
  .header.w = {w},
  .header.h = {h},
  .header.stride = {w} * {bpp},
  .data_size = sizeof({name}_map),
  .data = {name}_map,
}};
''')


def main():
    c_argb(icon_usage(), "img_app_usage", COMP / "UsageApp/assets/img_app_usage.c", "icon of the quota app")
    c_argb(icon_voice(), "img_app_voice", COMP / "VoiceApp/assets/img_app_voice.c", "icon of the voice app")
    c_argb(icon_settings(), "img_app_settings", COMP / "Settings/assets/img_app_settings.c", "icon of the settings")
    boot = COMP.parent / "main/assets/img_boot_kiste.c"
    c_a8(boot_kiste(), "img_boot_kiste", boot, "boot picture")
    boot_kiste().save(boot.with_suffix(".png"))
    BALLS = {
        "sunset": ball(236, (0, 0, 0), [(0xFF, 0x9F, 0x43), (0xFF, 0x5A, 0x36), (0xFF, 0x3D, 0x7F), (0xA8, 0x55, 0xF7)], halo=(0x2B, 0x0F, 0x09)),
        "neural": ball(264, (0x07, 0x09, 0x12), [(0xFF, 0x9D, 0x7A), (0xFF, 0x5A, 0x36), (0xD8, 0x58, 0x6C), (0x7C, 0x5C, 0xFF)], glow=(0xFF, 0x5A, 0x36)),
    }
    for name, img in BALLS.items():
        c_rgb565(img, f"img_ball_{name}", COMP / f"box_ui/assets/img_ball_{name}.c", f"button of the design {name}", random.Random(1))
    print("ok")


if __name__ == "__main__":
    main()
