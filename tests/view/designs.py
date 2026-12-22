"""The picture of the built-in designs in the README: designs.py <folder with design-screen.ppm> <result.webp>"""
import sys
from pathlib import Path

from PIL import Image, ImageDraw

DESIGNS = ("sunset", "teal", "paper", "terminal", "neural")
SCREENS = ("1home", "4think", "5speak")
SIZE, EDGE, GAP = 300, 14, 22   # screen, black case around it, space between
BOX = SIZE + 2 * EDGE


def rounded(size: int, radius: int) -> Image.Image:
    mask = Image.new("L", (size * 4, size * 4), 0)
    ImageDraw.Draw(mask).rounded_rectangle((0, 0, size * 4 - 1, size * 4 - 1), radius * 4, fill=255)
    return mask.resize((size, size), Image.LANCZOS)


out = Image.new("RGB", (GAP + len(DESIGNS) * (BOX + GAP), GAP + len(SCREENS) * (BOX + GAP)), (240, 235, 226))
for x, design in enumerate(DESIGNS):
    for y, screen in enumerate(SCREENS):
        at = (GAP + x * (BOX + GAP), GAP + y * (BOX + GAP))
        out.paste((26, 26, 28), (*at, at[0] + BOX, at[1] + BOX), rounded(BOX, 58))
        picture = Image.open(Path(sys.argv[1]) / f"{design}-{screen}.ppm").resize((SIZE, SIZE), Image.LANCZOS)
        out.paste(picture, (at[0] + EDGE, at[1] + EDGE), rounded(SIZE, 44))
out.save(sys.argv[2], quality=88, method=6)
