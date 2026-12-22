"""Puts the box, a phone, the sound and the captions around the screens of film.cpp: film.py <film program> <sound folder> <result folder>

film.py --banner <result.webp> draws only the banner of the README.
KISTE_MUSIC=0 leaves out the music. The language is KISTE_LANG (default en), its texts are in lang/film-<language>.json.

The sound folder holds q.wav, a1.wav, a2.wav (at the box) and q3.wav, a3.wav (at the phone).
Writes kiste.mp4 (with sound) and kiste.webp (without, for the README)."""
import json
import os
import subprocess
import sys
import wave
from pathlib import Path

import av
import numpy as np
from PIL import Image, ImageDraw, ImageFilter, ImageFont

from music import compose, under

FPS, W, H, RATE = 30, 1280, 720, 24000
TEXT = json.loads((Path(__file__).parent / f"lang/film-{os.environ.get('KISTE_LANG', 'en')}.json").read_text())
FIRMWARE = Path(__file__).resolve().parents[2] / "box/firmware"
FONT = FIRMWARE / "managed_components/lvgl__lvgl/scripts/built_in_font/Montserrat-Medium.ttf"
ORANGE, DARK, SOFT = (255, 90, 54), (28, 26, 24), (110, 102, 94)


def sound(path: Path) -> np.ndarray:
    with wave.open(str(path)) as w:
        assert w.getframerate() == RATE and w.getnchannels() == 1
        return np.frombuffer(w.readframes(w.getnframes()), np.int16).astype(np.float32) / 32768


def loudness(s: np.ndarray, f: int) -> float:
    part = s[f * RATE // FPS:(f + 1) * RATE // FPS]
    return min(1.0, float(np.sqrt(np.mean(part ** 2))) * 5) if len(part) else 0.0


def font(size: int) -> ImageFont.FreeTypeFont:
    return ImageFont.truetype(str(FONT), size)


def ease(x: float) -> float:
    x = min(1.0, max(0.0, x))
    return x * x * (3 - 2 * x)


def smooth(size: tuple[int, int], draw) -> Image.Image:
    """Draws twice as large and scales down: soft edges."""
    big = Image.new("RGBA", (size[0] * 2, size[1] * 2))
    draw(ImageDraw.Draw(big))
    return big.resize(size, Image.LANCZOS)


def rounded(size: tuple[int, int], radius: int) -> Image.Image:
    return smooth(size, lambda d: d.rounded_rectangle((0, 0, size[0] * 2 - 1, size[1] * 2 - 1), radius * 2, fill=(255,) * 4)).getchannel("A")


def with_shadow(body: Image.Image, at: tuple[int, int]) -> Image.Image:
    """A layer of 680 x 720 with the body at this place."""
    layer, shade = Image.new("RGBA", (680, H)), Image.new("L", (680, H))
    shade.paste(body.getchannel("A").point(lambda v: v * 110 // 255), (at[0], at[1] + 22))
    layer.paste((90, 70, 50, 255), (0, 0), shade.filter(ImageFilter.GaussianBlur(22)))
    layer.alpha_composite(body, at)
    return layer


def microphone(d: ImageDraw.ImageDraw, x: float, y: float, s: float, color) -> None:
    d.rounded_rectangle((x - 9 * s, y - 24 * s, x + 9 * s, y + 8 * s), 9 * s, fill=color)
    d.arc((x - 17 * s, y - 16 * s, x + 17 * s, y + 18 * s), 0, 180, fill=color, width=round(4 * s))
    d.rectangle((x - 2 * s, y + 16 * s, x + 2 * s, y + 26 * s), fill=color)
    d.rounded_rectangle((x - 11 * s, y + 24 * s, x + 11 * s, y + 28 * s), 2 * s, fill=color)


def phone(state: str, words: str, loud: float, tapped: bool) -> Image.Image:
    """Somebody's phone with the shortcut on it: home (icons), ask (dictation), answer (sound is playing)."""
    def body(d):
        d.rounded_rectangle((0, 0, 619, 1239), 100, fill=(38, 38, 41, 255))
        d.rounded_rectangle((8, 8, 611, 1231), 94, fill=(24, 24, 26, 255))
        d.rounded_rectangle((24, 24, 595, 1215), 80, fill=(46, 62, 84, 255))
        d.text((90, 56), "17:44", font=font(34), fill=(255,) * 4)
        d.rounded_rectangle((250, 56, 370, 90), 17, fill=(10, 10, 12, 255))
        for i in range(12):   # nobody's business which apps these are
            x, y = 76 + i % 3 * 170, 170 + i // 3 * 190
            if i == 7:
                g = 6 if tapped else 0
                d.rounded_rectangle((x + g, y + g, x + 126 - g, y + 126 - g), 30, fill=(*ORANGE, 255))
                microphone(d, x + 63, y + 62, 1.5, (255,) * 4)
                d.text((x + 63, y + 150), "Kiste", font=font(26), fill=(255,) * 4, anchor="mm")
            else:
                d.rounded_rectangle((x, y, x + 126, y + 126), 30, fill=(82, 100, 124, 255))
                d.rounded_rectangle((x + 28, y + 144, x + 98, y + 154), 5, fill=(82, 100, 124, 255))
        if state == "home":
            return
        d.rounded_rectangle((48, 690, 571, 1190), 56, fill=(28, 28, 30, 255))
        d.text((310, 742), TEXT["phone_listens"] if state == "ask" else "Kiste", font=font(30), fill=(161, 161, 166, 255), anchor="mm")
        y = 800
        for line in words.split("\n"):
            d.text((310, y + 20), line, font=font(36), fill=(255,) * 4, anchor="mm")
            y += 50
        color = (255, 90, 54, 255) if state == "ask" else (168, 85, 247, 255)
        for k in range(9):   # level
            h = 8 + loud * (60 - abs(k - 4) * 11)
            d.rounded_rectangle((210 + k * 24, 1060 - h, 220 + k * 24, 1060 + h), 5, fill=color)
    return with_shadow(smooth((310, 620), body), (190, 42))


def end_card() -> Image.Image:
    word = Image.open(FIRMWARE / "main/assets/img_boot_kiste.png").convert("RGB")
    logo = Image.new("RGB", (W, H))
    logo.paste(word.resize((504, 204), Image.LANCZOS), (388, 170))
    dot = smooth((36, 36), lambda d: d.ellipse((0, 0, 71, 71), fill=(*ORANGE, 255)))
    logo.paste(dot, (388 + 141 - 18, 170 + 36 - 18), dot)   # as in idle_view.c
    d = ImageDraw.Draw(logo)
    d.text((W // 2, 452), TEXT["end"][0], font=font(40), fill=(255, 255, 255), anchor="mm")
    d.text((W // 2, 506), TEXT["end"][1], font=font(24), fill=(161, 161, 166), anchor="mm")
    d.text((W // 2, 620), "github.com/ManusoftAI/kiste", font=font(24), fill=ORANGE, anchor="mm")

    def seal(d):   # a label like on eggs, made up: no real one looks like this
        d.ellipse((0, 0, 319, 319), fill=(48, 150, 72, 255))
        d.ellipse((12, 12, 307, 307), outline=(235, 245, 225, 255), width=5)
        leaf = [(160 + 62 * np.sin(t) * np.sin(t / 2), 116 - 66 * np.cos(t)) for t in np.linspace(0, 2 * np.pi, 60)]
        d.polygon(leaf, fill=(235, 245, 225, 255))
        d.line((160, 70, 160, 200), fill=(48, 150, 72, 255), width=5)
        d.text((160, 222), TEXT["seal"][0], font=font(42), fill=(235, 245, 225, 255), anchor="mm")
        d.text((160, 262), TEXT["seal"][1], font=font(24), fill=(235, 245, 225, 255), anchor="mm")
    label = smooth((160, 160), seal).rotate(-12, Image.BICUBIC, expand=True)
    logo.paste(label, (960, 120), label)
    return logo


def banner(to: Path) -> None:
    """The end of the film without the address, for the top of the README."""
    picture = end_card()
    picture.paste((0, 0, 0), (0, 580, W, H))
    picture.crop((0, 90, W, 590)).save(to, quality=90, method=6)


def main(program: str, sounds: Path, to: Path) -> None:
    q, a1, a2, q3, a3 = (sound(sounds / f"{n}.wav") for n in ("q", "a1", "a2", "q3", "a3"))
    frames = lambda s: round(len(s) / RATE * FPS)
    wake = 72
    key = wake + 24
    send = key + 14 + frames(q) + 8
    think = send + 18
    say1 = think + 66
    say2 = say1 + frames(a1) + 4
    done = say2 + frames(a2) + 6
    home = done + 24
    swap = home + 126                     # the box leaves, the phone comes
    tap = swap + 40
    ask = tap + 8
    reply = ask + 10 + frames(q3) + 36
    card = reply + frames(a3) + 34
    end = card + 135

    level = [0] * 14 + [int(loudness(q, f) * 100) for f in range(frames(q))]
    for i in range(1, len(level)):        # falls slowly, like on the box
        level[i] = max(level[i], int(level[i - 1] * 0.8))

    for at, s in ((say1, a1), (say2, a2)):   # the wave below the answer
        level += [0] * (at - key - len(level)) + [int(loudness(s, f) * 100) for f in range(frames(s))]

    track = np.zeros(end * RATE // FPS, np.float32)
    for at, s in ((key + 14, q * 0.8), (say1, a1), (say2, a2), (ask + 10, q3 * 0.8), (reply, a3)):
        track[at * RATE // FPS:][:len(s)] += s

    if os.environ.get("KISTE_MUSIC", "1") != "0":
        cue = dict(key=key, think=think, say=say1, done=done, home=home, swap=swap, tap=tap, wait=reply - 26, reply=reply,
                   said=reply + frames(a3), card=card)
        track += under(compose({k: v / FPS for k, v in cue.items()}, len(track) / RATE, RATE)[:len(track)], track, RATE)
        track *= min(1.0, 0.95 / np.abs(track).max())

    captions = [(at, *lines) for at, lines in zip((0, key, think, say1, home, swap + 8, reply), TEXT["captions"], strict=True)]
    for _, head, sub in captions:
        assert 684 + font(34).getlength(head) < W - 20 and all(685 + font(22).getlength(x) < W - 20 for x in sub.split("\n")), f"too wide: {head}"

    # everything that does not move
    back = np.linspace(0, 1, H)[:, None, None] * np.array([-8, -10, -12]) + np.array([244, 239, 231])
    paper = Image.fromarray(np.broadcast_to(back, (H, W, 3)).astype(np.uint8))

    def case(d):
        d.rounded_rectangle((0, 0, 1119, 1139), 150, fill=(38, 38, 41, 255))
        d.rounded_rectangle((8, 8, 1111, 1131), 143, fill=(24, 24, 26, 255))
    box = with_shadow(smooth((560, 570), case), (70, 75))
    corner = rounded((504, 504), 55)

    logo = end_card()

    to.mkdir(parents=True, exist_ok=True)
    out = av.open(str(to / "kiste.mp4"), "w", options={"movflags": "faststart"})
    v = out.add_stream("libx264", rate=FPS, options={"crf": "20", "preset": "medium"})
    v.width, v.height, v.pix_fmt = W, H, "yuv420p"
    a = out.add_stream("aac", rate=RATE, layout="mono")
    box_end = swap + 20
    film = subprocess.Popen([program, TEXT["question"], *TEXT["answer"], *map(str, (wake, key, send, think, say1, say2, done, home, box_end)), *map(str, level)],
                            stdout=subprocess.PIPE)
    large, small, web = font(34), font(22), []
    phone_question = TEXT["phone_question"]
    for f in range(end):
        img = paper.copy()
        if f < box_end:
            raw = film.stdout.read(480 * 480 * 3)
            assert len(raw) == 480 * 480 * 3, f"the film program stopped at frame {f}"
            layer = Image.new("RGBA", (680, H))
            pressed = key - 3 <= f < send
            layer.alpha_composite(box)
            ImageDraw.Draw(layer).rounded_rectangle((629, 300, 633 if pressed else 637, 390), 2, fill=ORANGE if pressed else (70, 70, 74))
            layer.paste(Image.frombytes("RGB", (480, 480), raw).resize((504, 504), Image.LANCZOS), (98, 108), corner)
            out_of_sight = round(ease((f - swap) / 20) * 760)
            img.paste(layer, (-out_of_sight, 0), layer)
        if swap <= f < card + 12:
            state = "home" if f < ask else "ask" if f < reply - 26 else "answer"
            said = int((f - ask - 10) / frames(q3) * (len(phone_question) + 3))
            words = phone_question[:max(0, said)] if f < reply else phone_question
            loud = loudness(q3, f - ask - 10) if ask + 10 <= f < reply - 26 else loudness(a3, f - reply) if f >= reply else 0
            layer = phone(state, words, loud, tap <= f < ask)
            img.paste(layer, (0, round((1 - ease((f - swap - 6) / 22)) * 720)), layer)
        start, head, sub = [c for c in captions if c[0] <= f][-1]
        show = min(1.0, (f - start + 1) / 9) if start else 1.0
        text = Image.new("RGBA", (W, H))
        t, y = ImageDraw.Draw(text), 296 + round((1 - show) ** 2 * 16)
        t.text((684, y), head, font=large, fill=(*DARK, round(255 * show)))
        t.multiline_text((685, y + 58), sub, font=small, spacing=9, fill=(*SOFT, round(255 * show)))
        img.paste(text, (0, 0), text)
        if f >= card:
            img = Image.blend(img, logo, min(1.0, (f - card + 1) / 12))
        for p in v.encode(av.VideoFrame.from_image(img)):
            out.mux(p)
        if f % 3 == 0:
            web.append(img.resize((800, 450), Image.LANCZOS))
        if f in (30, key + 50, think + 50, say2 + 40, home + 30, tap + 3, reply - 40, reply + 40, card + 60):
            img.save(to / f"still-{f:04}.png")
    assert film.wait() == 0
    for p in v.encode():
        out.mux(p)
    pcm = av.AudioFrame.from_ndarray((np.clip(track, -1, 1) * 32767).astype(np.int16)[None], format="s16", layout="mono")
    pcm.rate = RATE
    pcm.pts = 0
    for p in [*a.encode(pcm), *a.encode()]:
        out.mux(p)
    out.close()
    web[0].save(to / "kiste.webp", save_all=True, append_images=web[1:], duration=100, loop=0, quality=72, method=4)
    print(f"{end / FPS:.1f} s:", *(f"{p.name} {p.stat().st_size // 1024} KB" for p in (to / "kiste.mp4", to / "kiste.webp")))


if __name__ == "__main__":
    if sys.argv[1] == "--banner":
        sys.exit(banner(Path(sys.argv[2])))
    main(sys.argv[1], Path(sys.argv[2]), Path(sys.argv[3]))
