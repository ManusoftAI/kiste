"""One picture with all the screens, a row for each design: sheet.py <folder with design-screen.ppm> <result.png>
For the README, start screen, thinking and answer, as boxes side by side: sheet.py <folder> docs/designs.webp <design> ..."""
import sys
from pathlib import Path

from PIL import Image, ImageDraw


def box(screen: Image.Image) -> Image.Image:
    """The screen in its case, drawn at twice the size for smooth edges."""
    case = Image.new("RGBA", (656, 656))
    ImageDraw.Draw(case).rounded_rectangle((0, 0, 655, 655), 126, (27, 27, 29))
    mask = Image.new("L", (600, 600))
    ImageDraw.Draw(mask).rounded_rectangle((0, 0, 599, 599), 96, 255)
    case.paste(screen.convert("RGB").resize((600, 600), Image.LANCZOS), (28, 28), mask)
    return case.resize((328, 328), Image.LANCZOS)


if names := sys.argv[3:]:
    page = Image.new("RGB", (22 + 350 * len(names), 22 + 350 * 3), (240, 233, 226))
    for x, name in enumerate(names):
        for y, screen in enumerate(("1home", "4think", "5speak")):
            b = box(Image.open(Path(sys.argv[1]) / f"{name}-{screen}.ppm"))
            page.paste(b, (22 + x * 350, 22 + y * 350), b)
    page.save(sys.argv[2], quality=88, method=6)
    sys.exit()

rows = {}
for p in sorted(Path(sys.argv[1]).glob("*.ppm")):
    rows.setdefault(p.stem.rsplit("-", 1)[0], []).append(p)
STEP = 496
out = Image.new("RGB", (STEP * max(map(len, rows.values())), STEP * len(rows)), (240, 235, 226))
for y, row in enumerate(rows.values()):
    for x, p in enumerate(row):
        out.paste(Image.open(p), (8 + x * STEP, 8 + y * STEP))
out.save(sys.argv[2])
