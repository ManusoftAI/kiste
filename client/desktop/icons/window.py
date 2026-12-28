# Font and symbols of the box for the window, from the same files as box/fonts.sh. Needed again only for another symbol:
#   uv run --with fonttools --with brotli python client/desktop/icons/window.py <lvgl>/scripts/built_in_font
import re
import sys
from pathlib import Path
from fontTools import subset
from fontTools.pens.svgPathPen import SVGPathPen
from fontTools.pens.transformPen import TransformPen
from fontTools.ttLib import TTFont

HERE, SRC = Path(__file__).resolve().parents[1] / "ui", Path(sys.argv[1])
SYMBOLS = {"mic": 0xF130, "loud": 0xF028, "mute": 0xF6A9, "pause": 0xF04C, "play": 0xF04B, "gear": 0xF013, "back": 0xF053,
           "ok": 0xF00C, "plus": 0xF067, "pen": 0xF304, "keyboard": 0xF11C, "window": 0xF2D0, "info": 0xF05A,
           "other": 0xF233, "home": 0xF015, "work": 0xF1AD, "cloud": 0xF0C2}

font = TTFont(SRC / "FontAwesome5-Solid+Brands+Regular.woff")
glyphs, names, em = font.getGlyphSet(), font.getBestCmap(), font["head"].unitsPerEm
lines = []
for name, code in SYMBOLS.items():
    glyph, k = glyphs[names[code]], 512 / em
    pen = SVGPathPen(glyphs, ntos=lambda v: f"{v:.0f}")
    glyph.draw(TransformPen(pen, (k, 0, 0, -k, (640 - glyph.width * k) / 2, 448)))   # in the middle, 448 above the line of the text
    lines.append(f'  <symbol id="i-{name}" viewBox="0 0 640 512"><path d="{pen.getCommands()}"/></symbol>\n')
page = HERE / "index.html"
text, n = re.subn(r"(<svg hidden>\n).*?(</svg>)", lambda m: m[1] + "".join(lines) + m[2], page.read_text(), count=1, flags=re.S)
assert n == 1
page.write_text(text)

options = subset.Options(flavor="woff2", layout_features=["kern", "liga", "mark", "tnum"])
round_ = subset.load_font(SRC / "Montserrat-Medium.ttf", options)
cut = subset.Subsetter(options)
cut.populate(unicodes=[*range(0x20, 0x250), *range(0x2010, 0x2027), 0x20AC])
cut.subset(round_)
subset.save_font(round_, HERE / "montserrat.woff2", options)
(HERE / "montserrat-LICENSE.txt").write_bytes((SRC / "font_license/Montserrat/OFL.txt").read_bytes())
