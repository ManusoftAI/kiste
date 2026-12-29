"""The short manual as a page for every language: manual.py <folder for the result>. build.sh prints it.

The texts are in lang/<code>.json, another language is one more file and its pictures."""
import json
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
INSTALL = "curl -fsSL https://raw.githubusercontent.com/ManusoftAI/kiste/main/install.sh | bash"
WINDOWS = "irm https://raw.githubusercontent.com/ManusoftAI/kiste/main/install.ps1 | iex"


def page(lang: str, t: dict) -> str:
    def screen(name):
        return f'<div class="case"><img src="{HERE}/pictures/{lang}-{name}.png"></div>'

    def table(rows):
        return "<table>" + "".join(f"<tr><td>{a}</td><td>{b}</td></tr>" for a, b in rows) + "</table>"

    def foot(right):
        return f'<div class="foot"><span>{t["name"]}</span><span>{right}</span></div>'

    def block(name, body):
        return f'<div><h3>{t[name + "_title"]}</h3>{body}</div>'

    steps = "".join(f'<div>{screen(s)}<h3><span class="n">{i}</span>{a}</h3><p>{b}</p></div>'
                    for i, (s, (a, b)) in enumerate(zip(("listen", "think", "speak"), t["steps"], strict=True), 1))
    say = "".join(f'<div class="grp">{group}</div>' + "".join(f"<b>{a}</b><span>{b}</span>" for a, b in rows)
                  for group, rows in t["say"])
    meeting = "".join(f"<div>{screen(s)}{text}</div>"
                      for s, text in zip(("start", "rec", "saved"), t["meeting_steps"], strict=True))
    return f"""<!doctype html><html lang="{lang}"><meta charset="utf-8"><title>{t["name"]}</title>
<style>@font-face{{font-family:Inter;src:url({HERE}/inter.woff2);font-weight:100 900}}
{(HERE / "manual.css").read_text()}</style>
<section class="page"><div class="hero"><div><div class="kick">{t["label"]}</div><h1>Kiste</h1>
<div class="sub">{t["slogan"]}</div><p class="soft">{t["intro"]}</p></div>{screen("home")}</div>
<div class="steps">{steps}</div><div class="big">{t["banner"]}</div><p class="hold">{t["hold"]}</p>{foot(t["date"])}</section>
<section class="page"><h2>{t["say_title"]}</h2><p class="lead tight">{t["say_intro"]}</p>
<div class="say">{say}</div><div class="note">{t["say_note"]}</div>{foot(2)}</section>
<section class="page"><h2>{t["meeting_title"]}</h2><p class="lead">{t["meeting_intro"]}</p><div class="shots">{meeting}</div>
<div class="note close">{t["meeting_note"]}</div><hr><div class="two">{block("sounds", table(t["sounds"]))}
{block("keys", table(t["keys"]))}{block("offline", f"<p>{t['offline']}</p>")}{block("battery", f"<p>{t['battery']}</p>")}</div>{foot(3)}</section>
<section class="page"><h2>{t["brain_title"]}</h2><p class="lead small">{t["brain_intro"]}</p>
<div class="brain"><img src="{HERE}/pictures/{lang}-brain.jpg"></div><p class="cap">{t["brain_caption"]}</p>
<div class="two">{block("privacy", f"<p>{t['privacy']}</p>")}{block("trouble", table(t["trouble"]))}</div><hr class="close">
<h3>{t["setup_title"]}</h3><p class="close">{t["setup"]}</p><code>{INSTALL}<br>{WINDOWS}</code><p>{t["setup_after"]}</p>
<p class="more">{t["more"]}</p>{foot(4)}</section></html>"""


for f in sorted((HERE / "lang").glob("*.json")):
    texts = json.loads(f.read_text())
    Path(sys.argv[1], texts["file"] + ".html").write_text(page(f.stem, texts))
