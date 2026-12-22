"""Build the iOS Shortcuts "Kiste" (records) and "Kiste Text" (dictates) with
Cherri (https://github.com/electrikmilk/cherri) as unsigned .shortcut files.

    python3 shortcut/build_shortcut.py --ask <folder>   for everybody: asks for the connection when it is added. The ones in
                                                        shortcut/ready are made like this, `kiste phone` hands them out
    python3 shortcut/build_shortcut.py <folder>         only for you: both are inside (token from .env, address from
                                                        $KISTE_URL), so never pass these files on

Cherri has to be on the PATH, or in $CHERRI. iOS only takes signed files: sign them on a Mac with
    shortcuts sign --mode anyone --input Kiste-unsigned.shortcut --output Kiste.shortcut
Never use Cherri's remote signing (--hubsign) for files with your token.
"""
import argparse
import os
import shutil
import subprocess
import tempfile
from pathlib import Path

BASE = Path(__file__).resolve().parent.parent
DEFAULT_URL = "http://kiste.local:10041"

ASK = """
#question connection "Tap the field, then Paste (what you copied in step 1).  /  Tippe ins Feld, dann auf Einsetzen (die Kopie aus Schritt 1)." ""
@both = text(connection)
@parts = splitText(@both, " ")
@server = getFirstItem(@parts)
@token = getLastItem(@parts)
"""
FIXED = """
@server = text("SERVER")
@token = text("TOKEN")
"""

# Plays the answer part by part (GET /api/jobs/<id>/next): the first sentence is heard while the
# server is still voicing the rest. playSound waits until the part has played.
COMMON_TAIL = """
@jobId = getValue(@job, "id")
@after = "0"
@more = "yes"
repeat i for 60 {
    if @more == "yes" {
        @job = downloadURL("{server}/api/jobs/{jobId}/next?after={after}&wait=25", {"Authorization": "Bearer {token}"})
        @moreValue = getValue(@job, "more")
        @more = "{moreValue}"
        @readyValue = getValue(@job, "ready")
        @ready = "{readyValue}"
        if @ready == "yes" {
            @partUrl = getValue(@job, "url")
            @part = downloadURL("{partUrl}", {"Authorization": "Bearer {token}"})
            playSound(@part)
            @partValue = getValue(@job, "part")
            @after = "{partValue}"
        }
    }
}
"""

SOURCES = {
    "Kiste": """#define name Kiste
#define color orange
#define glyph microphone

#include 'actions/media'
#include 'actions/web'
#include 'actions/text'
SETUP
@recording = recordAudio("Normal", "Immediately")
@job = fileRequest("{server}/api/say?source=iphone&wait=0", "POST", @recording, {"Authorization": "Bearer {token}"})
""" + COMMON_TAIL,
    "Kiste Text": """#define name Kiste Text
#define color orange
#define glyph textBubble

#include 'actions/media'
#include 'actions/web'
#include 'actions/text'
SETUP
@spoken = listen("After Pause")
@job = jsonRequest("{server}/api/say?source=iphone-text&wait=0", "POST", {"text": "{spoken}"}, {"Authorization": "Bearer {token}"})
""" + COMMON_TAIL,
}


def token() -> str:
    for line in (BASE / ".env").read_text().splitlines():
        if line.startswith(("KISTE_TOKEN=", "VOICE_TOKEN=")):
            return line.split("=", 1)[1].strip()
    raise SystemExit("KISTE_TOKEN missing in .env")


def main() -> None:
    args = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    args.add_argument("--ask", action="store_true", help="without your address and token")
    args.add_argument("folder", type=Path)
    args = args.parse_args()
    setup = ASK if args.ask else FIXED.replace("SERVER", os.environ.get("KISTE_URL", DEFAULT_URL)).replace("TOKEN", token())
    cherri = os.environ.get("CHERRI") or shutil.which("cherri") or "cherri"
    args.folder.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory() as tmp:
        for name, src in SOURCES.items():
            src_file = Path(tmp) / f"{name.replace(' ', '_')}.cherri"
            src_file.write_text(src.replace("SETUP", setup))
            dest = args.folder / f"{name}-unsigned.shortcut"
            subprocess.run([cherri, str(src_file), "--skip-sign", "--no-ansi", "--derive-uuids"],
                           check=True, cwd=tmp)
            # with --skip-sign cherri ignores -o and writes <shortcut name>_unsigned.shortcut
            (built,) = Path(tmp).glob("*_unsigned.shortcut")
            shutil.move(built, dest)
            if not args.ask:
                dest.chmod(0o600)
            print(dest)


if __name__ == "__main__":
    main()
