"""Puts what the tests of all parts have counted into one page. Started by tests/coverage.sh.

    python tests/coverage.py js <folder> <out.lcov>                       what the browser says (V8) as lcov
    python tests/coverage.py jacoco <report.xml> <out.lcov>               what Android says as lcov
    python tests/coverage.py xccov <coverage.json> <out.lcov>             what the iPhone says as lcov
    python tests/coverage.py report <folder with *.lcov> <index.html>     one table and one page with all files
"""
import collections
import html
import json
import re
import subprocess
import sys
from pathlib import Path
from xml.etree import ElementTree

ROOT = Path(__file__).resolve().parent.parent
PAGES = {"/phone": "kiste/phone.html", "/setup": "box/firmware/components/box_service/setup.html"}   # as the tests open them
PARTS = [   # the first one that fits
    ("Server", r"kiste/|speaker\.py|app\.py"), ("Scripts", r"install|shortcut/|site/|client/designs\.py"), ("Kiste (firmware)", r"box/"),
    ("Apps: core", r"client/core/"), ("App for the computer: program", r"client/desktop/src/"), ("Apps: window", r"client/desktop/ui/"),
    ("Android", r"client/android/"), ("iPhone", r"client/ios/"),
]


def js_file(url: str) -> str:
    path = re.sub(r"^\w+://[^/]*", "", url).split("?")[0].split("#")[0]
    return PAGES.get(path) or (f"client/desktop{path}" if path.startswith("/ui/") else path.removeprefix("/site/") and f"site/{Path(path).name}" if path.startswith("/site/") else "")


def not_run(functions: list, size: int) -> bytearray:
    """1 = this character has not run. An inner range counts more than the one around it."""
    out = bytearray(size)
    for r in sorted((r for f in functions for r in f["ranges"]), key=lambda r: (r["startOffset"], -r["endOffset"])):
        out[r["startOffset"]:r["endOffset"]] = (b"\0" if r["count"] else b"\1") * (min(r["endOffset"], size) - r["startOffset"])
    return out


def js(folder: Path, out: Path) -> None:
    """A line has run if all of it has: there is often more than one thing on it."""
    left: dict[tuple[str, str], bytearray] = {}
    for f in folder.glob("js-*.json"):
        for e in json.loads(f.read_text()):
            if (name := js_file(e["url"])) and (source := e.get("source") or e.get("text")):
                now, before = not_run(e["functions"], len(source)), left.get((name, source))
                left[name, source] = now if before is None else bytearray(a & b for a, b in zip(now, before))
    lines = []
    for (name, source), missing in sorted(left.items()):
        whole = (ROOT / name).read_text()
        at, first = 0, whole[:max(0, whole.find(source))].count("\n") + 1   # a script inside a page begins somewhere
        lines.append(f"SF:{name}")
        for n, line in enumerate(source.split("\n"), first):
            code = re.sub(r"(^|\s)//.*", "", line)
            if re.search(r"\w", code):
                lines.append(f"DA:{n},{int(not any(missing[at + i] for i, c in enumerate(code) if not c.isspace()))}")
            at += len(line) + 1
        lines.append("end_of_record")
    out.write_text("\n".join(lines) + "\n")


def jacoco(report: Path, out: Path) -> None:
    lines = []
    for package in ElementTree.parse(report).getroot().iter("package"):
        for file in package.iter("sourcefile"):
            name = f"client/android/app/src/main/java/{package.get('name')}/{file.get('name')}"
            if (ROOT / name).is_file() and "/generated" not in name:
                lines += [f"SF:{name}", *(f"DA:{n.get('nr')},{int(n.get('ci') != '0')}" for n in file.iter("line")), "end_of_record"]
    out.write_text("\n".join(lines) + "\n")


def xccov(report: Path, out: Path) -> None:
    lines = []
    for path, all_lines in json.loads(report.read_text()).items():
        name = "client/ios/" + path.partition("/client/ios/")[2]
        if (ROOT / name).is_file() and not re.search("/(Units|Tests)/", name):
            lines += [f"SF:{name}", *(f"DA:{n['line']},{int(n['executionCount'] > 0)}" for n in all_lines if n["isExecutable"]), "end_of_record"]
    out.write_text("\n".join(lines) + "\n")


# Written in C, C++, Swift and so on, but no test here runs it: it needs the device, its display or its system
SOURCES = ("box/firmware/main", "box/firmware/components", "client/core/src", "client/desktop/src", "client/ios", "client/android/app/src/main")


def never_built(files: dict) -> dict[str, int]:
    """Lines with something on them, counted roughly: no compiler has said which of them do something."""
    listed = subprocess.run(["git", "ls-files", "-z", *SOURCES], cwd=ROOT, capture_output=True, text=True, check=True).stdout.split("\0")
    out = {}
    for name in listed:
        if name.endswith((".c", ".cpp", ".rs", ".swift", ".kt")) and name not in files and not re.search(r"/(Units|Tests|androidTest|tests|lang|assets|fonts?|esp32_s3\w*|bsp_extra)/", name):
            out[name] = sum(1 for line in (ROOT / name).read_text(errors="replace").splitlines() if re.search(r"\w", re.sub(r"//.*", "", line)))
    return out


def tests_begin(path: Path) -> float:
    """Tests at the end of a file in Rust are not what is counted."""
    if path.suffix != ".rs":
        return float("inf")
    text = path.read_text()
    at = re.search(r"^#\[cfg\(test\)\]\n(?:#.*\n)*mod \w+ \{", text, re.M)
    return text[:at.start()].count("\n") + 1 if at else float("inf")


def read(folder: Path) -> dict[str, dict[int, int]]:
    files: dict[str, dict[int, int]] = collections.defaultdict(dict)
    for f in sorted(folder.glob("*.lcov")):
        name, end = "", 0.0
        for line in f.read_text(errors="replace").splitlines():
            if line.startswith("SF:"):
                name = line[3:].removeprefix(f"{ROOT}/")
                end = tests_begin(ROOT / name) if (ROOT / name).is_file() else 0
            elif line.startswith("DA:") and (n := int(line[3:].split(",")[0])) < end:
                hits = int(line.split(",")[1])
                files[name][n] = files[name].get(n, 0) + hits
    return files


def part(name: str) -> str:
    return next((p for p, pattern in PARTS if re.match(pattern, name)), "Other")


def share(lines) -> tuple[int, int, float]:
    done = sum(1 for hits in lines if hits)
    return done, len(lines), 100 * done / max(1, len(lines))


STYLE = """body{font:15px/1.5 system-ui;margin:2rem auto;max-width:60rem;padding:0 1rem;color:#1c1c1e;background:#fff}
table{border-collapse:collapse;width:100%}td,th{padding:.25rem .5rem;text-align:left;border-bottom:1px solid #ddd}td:nth-child(n+2),th:nth-child(n+2){text-align:right;font-variant-numeric:tabular-nums}
td i{display:inline-block;height:.6rem;background:#2e8b57;vertical-align:middle}td b{display:inline-block;width:8rem;background:#f0c8c0;height:.6rem;line-height:0;text-align:left}
summary{cursor:pointer}pre{font:12px/1.45 ui-monospace,monospace;overflow-x:auto}pre span{display:block}.no{background:#fbd9d3}.yes{background:#dff3e6}
@media(prefers-color-scheme:dark){body{color:#eee;background:#141416}td,th{border-color:#333}.no{background:#5b2620}.yes{background:#173a26}}"""


def report(folder: Path, page: Path) -> None:
    files = read(folder)
    parts: dict[str, dict[str, dict[int, int]]] = collections.defaultdict(dict)
    for name, lines in files.items():
        parts[part(name)][name] = lines
    bar = lambda p: f'<b><i style="width:{p:.0f}%"></i></b>'  # noqa: E731
    row = lambda name, lines: (lambda d, n, p: f"<tr><td>{name}</td><td>{d}</td><td>{n}</td><td>{p:.1f} %</td><td>{bar(p)}</td></tr>")(*share(lines))  # noqa: E731
    head = "<tr><th></th><th>run</th><th>lines</th><th></th><th></th></tr>"
    top, below = [], []
    order = [p for p, _ in PARTS] + ["Other"]
    for name in sorted(parts, key=order.index):
        every = [h for lines in parts[name].values() for h in lines.values()]
        done, n, percent = share(every)
        print(f"{name:32} {done:6} of {n:6} lines  {percent:5.1f} %")
        top.append(row(html.escape(name), every))
        below.append(f"<h2>{html.escape(name)}</h2><table>{head}")
        for file, lines in sorted(parts[name].items(), key=lambda x: share(x[1].values())[2]):
            source = (ROOT / file).read_text(errors="replace").splitlines()
            text = "".join(f'<span class="{"" if n not in lines else "yes" if lines[n] else "no"}">{n:5}  {html.escape(line)}</span>' for n, line in enumerate(source, 1))
            below.append(row(f"<details><summary>{html.escape(file)}</summary><pre>{text}</pre></details>", list(lines.values())))
        below.append("</table>")
    rest: dict[str, dict[str, int]] = collections.defaultdict(dict)
    for name, n in never_built(files).items():
        rest[part(name)][name] = n
    print()
    below.append("<h2>Not measured</h2><p>It needs the device, its display or its system: this is looked at on the box, on the phone and in the pictures of tests/view.</p><table><tr><th></th><th>lines, roughly</th></tr>")
    for name in sorted(rest, key=order.index):
        print(f"{name:32} {sum(rest[name].values()):6} lines not measured")
        below += [f"<tr><td>{html.escape(f)}</td><td>{n}</td></tr>" for f, n in sorted(rest[name].items(), key=lambda x: -x[1])]
    below.append("</table>")
    every = [h for lines in files.values() for h in lines.values()]
    print("{:32} {:6} of {:6} lines  {:5.1f} %".format("All", *share(every)))
    page.write_text(f'<!doctype html><meta charset="utf-8"><meta name="viewport" content="width=device-width"><title>Kiste: what the tests run</title><style>{STYLE}</style>'
                    f"<h1>What the tests run</h1><table>{head}{''.join(top)}{row('<strong>All</strong>', every)}</table>{''.join(below)}", encoding="utf-8")


if __name__ == "__main__":
    {"js": js, "jacoco": jacoco, "xccov": xccov, "report": report}[sys.argv[1]](Path(sys.argv[2]), Path(sys.argv[3]))
