# The icons of the app from the word the box starts with (LETTERS in box/make_assets.py):
#   uv run --with pillow python client/desktop/icons/make.py
import sys
from pathlib import Path
from PIL import Image, ImageDraw

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parents[2] / "box"))
from make_assets import LETTERS, strokes

WORD, DOT = (0xF4, 0xF2, 0xF0), (0xFF, 0x5A, 0x36)
R = 6.5              # half the thickness of a line
DOT_AT = (80, -100)  # as in idle_view.c


def word(img, middle, width, color=WORD, dot=DOT, thick=1.0):
    """Draws "kiste" with the orange dot, `width` wide around `middle`."""
    lines = [[(x0 + x, y) for x, y in line] for x0, path in LETTERS for line in strokes(path)]
    xs, ys = [x for line in lines for x, _ in line], [y for line in lines for _, y in line]
    k = width / (max(xs) - min(xs) + 2 * R)
    cx, cy = (max(xs) + min(xs)) / 2, (max(ys) + min(ys)) / 2
    at = lambda x, y: (middle[0] + (x - cx) * k, middle[1] + (y - cy) * k)
    d, r = ImageDraw.Draw(img), R * k * thick
    for line in lines:
        pts = [at(*p) for p in line]
        d.line(pts, fill=color, width=round(2 * r))
        for x, y in pts:
            d.ellipse([x - r, y - r, x + r, y + r], fill=color)
    (x, y), r = at(*DOT_AT), 12 * k * thick
    d.ellipse([x - r, y - r, x + r, y + r], fill=dot)


def app(size, plate=824 / 1024):
    """Black tile with round corners. The Mac wants exactly this size and shape: anything else it shrinks and puts on a grey plate,
    and only in some sizes, so look at all of them."""
    k = max(3, 512 // size)
    n = size * k
    small = size <= 32   # there the lines would be thinner than a pixel
    img = Image.new("RGBA", (n, n), (0, 0, 0, 0))
    m = n * (1 - plate) / 2
    ImageDraw.Draw(img).rounded_rectangle([m, m, n - m - 1, n - m - 1], radius=n * plate * 0.225, fill=(0, 0, 0, 255))
    word(img, (n / 2, n / 2), n * plate * (0.86 if small else 0.75), thick=1.3 if small else 1.0)
    return img.resize((size, size), Image.LANCZOS)


def tray(size, color):
    """Only "ki" with its dot, next to the clock the word would be 16 pixels wide. Bolder than in the word, and with more room below the
    dot. Out of 16 pixels, the long lines on whole ones. The same in src/tray.rs, there out of 18."""
    k = 16
    p = size * k / 16
    img = Image.new("RGBA", (size * k, size * k), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    circle = lambda x, y, r, fill: d.ellipse([(x - r) * p, (y - r) * p, (x + r) * p - 1, (y + r) * p - 1], fill=fill)
    for x0, y0, x1, y1 in [(3, 3, 3, 13), (7.2, 7.5, 3.2, 10.7), (4.6, 9.5, 7.7, 13), (11.5, 7.5, 11.5, 13)]:
        d.line([x0 * p, y0 * p, x1 * p, y1 * p], fill=color, width=round(2 * p))
        circle(x0, y0, 1, color)
        circle(x1, y1, 1, color)
    circle(11.5, 3.5, 1.5, DOT)
    return img.resize((size, size), Image.LANCZOS)


if __name__ == "__main__":
    mac = [app(n) for n in (16, 32, 64, 128, 256, 512, 1024)]
    mac[-1].save(HERE / "icon.png")
    mac[-1].save(HERE / "icon.icns", append_images=mac[:-1])
    windows = [app(n, 1) for n in (16, 24, 32, 48, 64, 128, 256)]
    windows[-1].save(HERE / "icon.ico", append_images=windows[:-1], sizes=[i.size for i in windows])
    windows[2].save(HERE / "32x32.png")
    windows[5].save(HERE / "128x128.png")
    # A phone cuts the corners itself, and wants nothing to shine through
    phone = Image.new("RGB", (1024, 1024))
    word(phone, (512, 512), 1024 * 0.72)
    phone.save(HERE.parents[1] / "ios/App/Assets.xcassets/AppIcon.appiconset/icon.png")
    # Android moves the word and its ground apart, and shows only what lies in the middle two thirds
    word(front := Image.new("RGBA", (432, 432)), (216, 216), 432 * 0.5)
    front.save(HERE.parents[1] / "android/app/src/main/res/mipmap-xxxhdpi/icon_front.png")
    # 16 to 32 pixels are needed, from a larger one Windows makes a bad small one
    tray(32, (255, 255, 255)).save(HERE / "tray-white.png")
    tray(32, (0, 0, 0)).save(HERE / "tray-black.png")
