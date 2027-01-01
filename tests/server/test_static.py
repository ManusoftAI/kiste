"""Checks of the source: no secrets in git, texts of the box complete and with letters that its fonts have."""
import ast
import hashlib
import importlib.util
import json
import re
import subprocess
from pathlib import Path

import pytest

from kiste import terminal
from kiste.box import SETTINGS
from kiste.lang.de import setup as lang_setup

ROOT = Path(__file__).resolve().parents[2]
COMP = ROOT / "box/firmware/components"
UI = [p for d in ("Settings", "VoiceApp", "UsageApp") for p in (COMP / d).rglob("*.[ch]pp")]
UI += [*(COMP / "ServerApp").glob("*.c*"), *(COMP / "MeetingApp").glob("*.c*"), *(COMP / "HistoryApp").glob("*.c*"), COMP / "UsageApp/modes_view.c", *(COMP / "box_config/lang").glob("*.h"), COMP / "UsageApp/usage_text.h"]
UI += [COMP / "VoiceApp/voice_engine.c", COMP / "VoiceApp/voice_engine.h", ROOT / "box/firmware/main/main.cpp"]


def tracked():
    out = subprocess.run(["git", "ls-files", "-co", "--exclude-standard", "."], cwd=ROOT, capture_output=True, text=True, check=True)
    return [ROOT / f for f in out.stdout.splitlines() if (ROOT / f).is_file()]


def test_no_secrets_in_git():
    secrets = {}
    env = ROOT / ".env"
    if env.exists():
        for line in env.read_text().splitlines():
            k, _, v = line.partition("=")
            if re.search(r"TOKEN|PASS|KEY|SECRET|PSK", k) and len(v.strip(" '\"")) >= 8:
                secrets[k] = v.strip(" '\"")
    pattern = re.compile(r"sk-ant-[a-z0-9]{3,}-[\w-]{20,}|-----BEGIN [A-Z ]*PRIVATE KEY-----|^\s*(?:PrivateKey|PresharedKey)\s*=\s*\S{40,}", re.M)
    files = tracked()
    assert len(files) > 20
    for f in files:
        text = f.read_text(errors="ignore")
        # no assert on the values: pytest would print the secret itself
        if pattern.search(text):
            pytest.fail(f"key in {f.relative_to(ROOT)}", pytrace=False)
        for k, v in secrets.items():
            if v in text:
                pytest.fail(f"{k} is in {f.relative_to(ROOT)}", pytrace=False)


def test_secret_files_are_ignored():
    names = [".env", "data/x", "box/wireguard-box.conf", "box/firmware/components/box_service/secrets.h",
             "box/firmware/components/box_service/wg.h", "box/firmware/components/system_status/hotspot.h",
             "box/firmware/components/box_config/seed.h"]
    for n in names:
        assert subprocess.run(["git", "check-ignore", "-q", n], cwd=ROOT).returncode == 0, n


def ui_strings():
    for p in UI:
        code = re.sub(r"/\*.*?\*/", "", p.read_text(), flags=re.S)
        for n, line in enumerate(code.splitlines(), 1):
            line = re.sub(r"(?<!:)//.*", "", line)
            if "LOG" not in line:
                for s in re.findall(r'"((?:[^"\\]|\\.)*)"', line):
                    yield f"{p.name}:{n}", s


def test_ui_text_is_in_the_fonts():
    """Missing characters show up as little boxes on the display."""
    extra = set("–—‘’‚“”„•…€")
    seen = 0
    for where, s in ui_strings():
        bad = {c for c in s if ord(c) > 0x7E and not 0xA0 <= ord(c) <= 0xFF and c not in extra}
        assert not bad, f"{where}: {bad} in {s!r}"
        seen += 1
    assert seen > 200


def test_settings_use_fonts_with_umlauts():
    for p in (COMP / "Settings").rglob("*.[ch]pp"):
        assert not re.search(r"&lv_font_montserrat_\d+", p.read_text()), f"{p.name}: font without umlauts"


def used_texts():
    """English texts in the code that are shown in the language of the user."""
    out = {}
    for p in [*COMP.rglob("*.c"), *COMP.rglob("*.cpp"), *COMP.rglob("*.h"), *COMP.rglob("*.hpp"), ROOT / "box/firmware/main/main.cpp"]:
        for s in re.findall(r'\b(?:tr|N_)\("((?:[^"\\]|\\.)*)"\)', re.sub(r"(?m)^\s*//.*$", "", p.read_text())):
            out[s] = p.name
    lang = (COMP / "box_config/box_lang.c").read_text()
    for names in re.findall(r"const (?:days|months)\[\] = \{(.*?)\};", lang, re.S):
        out |= dict.fromkeys(re.findall(r'"(\w+)"', names), "box_lang.c")
    out[re.search(r'VE_ERR_LATER "(.*?)"', (COMP / "VoiceApp/voice_engine.h").read_text()).group(1)] = "voice_engine.h"
    return out


@pytest.mark.parametrize("lang", sorted(p.stem for p in (COMP / "box_config/lang").glob("*.h")))
def test_every_text_is_translated(lang):
    code = re.sub(r"(?m)^//.*", "", (COMP / f"box_config/lang/{lang}.h").read_text())
    pairs = re.findall(r'\{"((?:[^"\\]|\\.)*)", "((?:[^"\\]|\\.)*)"\}', code)
    texts, used = dict(pairs), used_texts()
    assert len(used) > 150 and len(texts) == len(pairs), "a text is there twice"
    assert not {k: v for k, v in used.items() if k not in texts}, "not translated"
    assert sorted(texts.keys() - used.keys()) == [], "no longer used"
    for en, other in pairs:
        if "%H" not in en:   # strftime, any order will do
            conv = r"%[-0-9.]*[a-z]+|%%"
            assert re.findall(conv, en) == re.findall(conv, other), f"{en!r} and {other!r} take different values"
    assert f'"{lang}"' in (COMP / "box_config/box_lang.c").read_text()
    assert f"{lang}:" in (COMP / "box_service/setup.html").read_text().split("const NAMES = ")[1].split("}")[0]


def test_texts_on_the_box_go_through_tr():
    """Everything else would stay English for everybody."""
    same = re.compile(r"^(> \w+_|WireGuard|SSID|Chip|ESP-IDF|ESP-Brookesia|Waveshare.*|Flash / PSRAM|SDMMC.*|ABC|LLM|.*(MHz|MiB/s|dBm)|"
                      r"4 MiB test.*)$")
    show = re.compile(r"set_text\w*\(|add_\w+\(|add\(|st_error\(|hint = |note = |placeholder|create_confirmation|setBusy|label\(|\btext\(")
    bad = []
    for p in UI:
        if p.name == "main.cpp":   # what it shows comes before the settings are loaded
            continue
        for n, line in enumerate(p.read_text().splitlines(), 1):
            line = re.sub(r"(?<![:\"])//.*", "", line)
            if show.search(line) and "LOG" not in line:
                line = re.sub(r'\b(tr|N_)\("(?:[^"\\]|\\.)*"\)', "", line)
                bad += [f"{p.name}:{n}: {s}" for s in re.findall(r'"((?:[^"\\]|\\.)*)"', line)
                        if re.search(r"[A-Za-z]{3}", re.sub(r"\\x..|%\w+", "", s)) and not same.match(s)]
    assert not bad, bad


def test_manifest_matches_firmware():
    d = ROOT / "box/dist"
    if not (d / "manifest.json").exists():
        pytest.skip("nothing built yet")
    m, data = json.loads((d / "manifest.json").read_text()), (d / "firmware.bin").read_bytes()
    assert m["size"] == len(data) and m["sha256"] == hashlib.sha256(data).hexdigest()
    assert data[48:80].split(b"\0")[0].decode() == m["version"]
    assert len(data) < 6 * 1024 * 1024, "does not fit into the area for updates"


def test_code_and_comments_are_english():
    """Only what users read or hear exists in other languages, in the folders for them."""
    german = re.compile(r"\b(und|nicht|oder|wird|werden|keine?|eine[nmrs]?|für|über|zurück|Uhr|Akku|Karte|Ablauf|Taste|Einrichten|"
                        r"Netz|Warteschlange|abgeschaltet|dieser|sind|noch|nur|aktuell|Akku\w+|Lautsprecher\w*|Mikrofon\w*|vorhanden|messen|halten|"
                        r"Ausschalten|Einschalten|serialisiert|Zustand\w*|Zugangspunkt|neuer?|Dateien|Bausteine|verpasst|C-Dateien)\b")
    bad = []
    for f in tracked():
        path = f.relative_to(ROOT).as_posix()
        if f.suffix not in (".py", ".c", ".h", ".cpp", ".hpp", ".sh", ".cmake") or re.search(r"/lang/|/assets/|/fonts/|setup\.html", path):
            continue
        for n, line in enumerate(f.read_text(errors="ignore").splitlines(), 1):
            if path.startswith("box/") or not path.startswith("tests/"):
                part = line   # texts as well
            else:             # the tests speak German to the server, only their comments count
                part = (re.search(r"(?:^|\s)(?://|#(?!define|include)).*", line) or [""])[0]
            part = re.sub(r'tr\("[^"]*"\)', "", part)
            if german.search(part) and "test_static.py" not in path:
                bad.append(f"{path}:{n}: {line.strip()[:100]}")
    assert not bad, "\n".join(bad)


DOCS = [p for p in tracked() if p.suffix == ".md"]


@pytest.mark.parametrize("doc", DOCS, ids=lambda p: p.relative_to(ROOT).as_posix())
def test_links_in_the_documents_work(doc):
    slug = lambda h: re.sub(r"[^\w\- ]", "", h.lower()).strip().replace(" ", "-")
    for link in re.findall(r"\]\(([^)\s]+)\)", re.sub(r"```.*?```", "", doc.read_text(), flags=re.S)):
        if link.startswith("http"):
            continue
        file, _, anchor = link.partition("#")
        target = (doc.parent / file).resolve() if file else doc
        assert target.exists(), f"{doc.name}: {link}"
        if anchor:
            assert anchor in [slug(h) for h in re.findall(r"^#+ (.+)$", target.read_text(), re.M)], f"{doc.name}: {link}"


def test_protocol_guide_is_complete():
    """Every call of server and box is described, with all its parameters, and nothing that does not exist."""
    guide = (ROOT / "docs/protocol.md").read_text()
    api = (ROOT / "kiste/api.py").read_text()
    routes = api + "".join(f.read_text() for f in (ROOT / "kiste/apps").rglob("*.py"))
    calls = {(m.upper(), p) for m, p in re.findall(r'@app\.(get|post)\("([^"]+)"', routes)}
    box = "".join((COMP / "box_service" / f).read_text() for f in ("box_service.c", "box_setup.c"))
    calls |= {(m, p) for p, m in re.findall(r'\.uri = "([^"]+)", \.method = HTTP_(\w+)', box)}
    assert len(calls) > 15
    text = guide.replace("<id>", "{job_id}").replace("<n>", "{n}")
    for method, path in calls:
        if path == "/api/setup":   # belongs to the setup page, not for others
            continue
        assert path in text, f"{method} {path} is not in docs/protocol.md"
        if path not in ("/api/jobs/{job_id}/audio", "/api/jobs/{job_id}/parts/{n}"):
            assert re.search(rf"{method} {re.escape(path)}(?![\w/])", text), f"{method} {path}"
    for method, path in re.findall(r"(GET|POST) (/[\w/.{}]*)", text):
        assert (method, path) in calls, f"docs/protocol.md describes {method} {path}, which does not exist"
    asked = api[api.index("async def ask("):api.index('"""Start a job')]
    for field in re.findall(r"^        (\w+): Optional", asked, re.M):
        assert field == "new_q" or f"`{field}" in guide, f"field {field} of /api/ask"


def test_installers_name_what_is_on_the_screen():
    """The installer once sent people to a menu entry that is only called so in German."""
    files = ("kiste/setup.py", "kiste/usb.py", "kiste/doctor.py")
    entries = [e for f in files for e in re.findall(r"Settings, (?:then )?([A-Z][\w-]+)", (ROOT / f).read_text())]
    shown = "".join(p.read_text() for p in (COMP / "Settings").rglob("*.cpp"))
    assert entries and all(f'"{e}"' in shown for e in entries), entries


def test_apps_of_the_box_exist():
    """A removed app must not leave anything behind that asks for it, and one in the list needs its folder."""
    fw = ROOT / "box/firmware"
    apps = set(re.search(r"BOX_ALL_APPS ([^)]*)\)", (fw / "box_apps.cmake").read_text())[1].split())
    assert apps and all((fw / "components" / a / "CMakeLists.txt").is_file() for a in apps)
    for f in [*fw.glob("main/*.cpp"), *fw.glob("components/*/*.c*")]:
        assert set(re.findall(r"BOX_HAS_(\w+)", f.read_text(errors="ignore"))) <= apps, f.name


def test_panel_commands_hold_the_display_lock():
    """The SPI driver has one lock bit for the panel, not one for each task. A command from a second task while a
    picture was sent made the start hang: no display, no keys, only the voice still worked."""
    seen = 0
    for f in [*(ROOT / "box/firmware/main").glob("*.c*"), *COMP.rglob("*.c"), *COMP.rglob("*.cpp")]:
        depth = 0
        for n, line in enumerate(f.read_text(errors="ignore").splitlines(), 1):
            line = re.sub(r"//.*", "", line)
            if line.startswith("}"):
                depth = 0
            depth += len(re.findall(r"\besp_lv_adapter_lock\(", line)) - len(re.findall(r"\besp_lv_adapter_unlock\(", line))
            if re.search(r"\besp_lcd_panel_(io_tx_\w+|disp_on_off|disp_sleep|draw_bitmap)\(", line):
                seen += 1
                assert depth > 0, f"{f.name}:{n} sends to the panel without esp_lv_adapter_lock"
    assert seen >= 4


def test_keys_always_get_their_memory():
    """After an update the web server once took the last large piece of internal memory. The task of the keys could not be
    created, nothing said so, and the box could only be switched on and off."""
    keys = (COMP / "VoiceApp/VoiceApp.cpp").read_text()
    assert "xTaskCreateStatic(buttonTask," in keys
    service = (COMP / "box_service/box_service.c").read_text()
    start = service[service.index("void box_service_start(void)"):]
    assert "web_start" not in start[:start.index("\n}")]
    for name in ("VoiceApp/VoiceApp.cpp", "VoiceApp/voice_engine.c", "box_service/box_service.c", "box_service/box_sdlog.c", "box_power/box_power.c"):
        assert not re.findall(r"^ *xTaskCreate(?!Static)\w*\(", (COMP / name).read_text(), re.M), f"{name}: nobody notices when there is no memory"


def test_wireguard_and_long_texts_leave_the_internal_memory_alone():
    """In 7 of 21 starts out of deep sleep there was no piece of 8 KB left for WireGuard, and on the road no tunnel until the next one."""
    service = (COMP / "box_service/box_service.c").read_text()
    assert re.search(r'WithCaps\(wg_task, .*MALLOC_CAP_SPIRAM\)', service)
    task = service[service.index("static void wg_task(void *arg)"):]
    assert not re.search(r"nvs_|esp_ota|esp_partition", task[:task.index("\n}")]), "a stack in PSRAM and the flash do not go together"
    assert "static char s_text[" not in (COMP / "VoiceApp/voice_engine.c").read_text()


def test_what_is_opened_by_voice_is_not_covered():
    """"Start a meeting" with a dark box: the light went on, the voice app opened on top of the meeting, and because the
    keys do nothing while it records, there was no way back to it."""
    commands = (ROOT / "box/firmware/main/voice_commands.cpp").read_text()
    show = commands[commands.index("static void show(void)"):]
    show = show[:show.index("\n}")]
    assert 0 < show.index("VoiceApp::stayBack()") < show.index("box_power_wake()")
    others = commands.replace(show, "")
    assert re.findall(r"box_power_wake\(\);(.*)", others) == ["   // dimmed, one would not see it"], "use show()"
    keys = (COMP / "VoiceApp/VoiceApp.cpp").read_text()
    assert "if (s_open_pending.exchange(false)) _instance->openSelf();" in keys
    meeting = (COMP / "MeetingApp/MeetingApp.cpp").read_text()
    behind = meeting[meeting.index("if (!in_front(timer)) {"):meeting.index("if (const int wish = s_wish)")]
    assert "st.state != MEET_IDLE" in behind and "sendAppEvent" in behind


def test_what_is_asked_for_in_the_dark_is_done():
    """The box said "I am recording now" and did nothing: the task of the display does the commands, and in the dark it
    stands still."""
    keys = (COMP / "VoiceApp/VoiceApp.cpp").read_text()
    task = keys[keys.index("void VoiceApp::buttonTask("):]
    assert re.search(r"if \(box_power_screen\(\) == BOX_SCREEN_OFF && ve_command_waiting\(\)\) \{\s+stayBack\(\);\s+box_power_wake\(\);", task)


def test_waiting_for_the_minutes_cannot_empty_the_battery():
    """Without a server the task turns round early: the box must be allowed to sleep before that."""
    upload = (COMP / "MeetingApp/meeting_upload.c").read_text()
    task = upload[upload.index("static void upload_task("):]
    assert 0 < task.index("if (!watching()) ve_keep_awake(false);") < task.index("continue;")


def test_gong_leads_to_its_meeting():
    """After stopping a meeting the app is still open. Whoever switched the display on after the gong saw "Saved" and had to
    look for the meeting in the list."""
    app = (COMP / "MeetingApp/MeetingApp.cpp").read_text()
    news = app[app.index("static void look_for_news("):]
    assert "if (s_timer ||" not in news[:news.index("\n}")]
    refresh = app[app.index("static void refresh(lv_timer_t *timer)"):]
    assert 0 < refresh.index("show_news(true)") < refresh.index("if (s_screen != RECORDER)")


def test_branch_build_removes_what_was_removed():
    """The build folder kept deleted components and compiled them."""
    assert re.search(r"^rsync .*--delete\b", (ROOT / "box/branch.sh").read_text(), re.M)


def test_film_has_the_same_texts_in_every_language():
    shape = lambda x: {k: shape(v) for k, v in x.items()} if isinstance(x, dict) else [shape(v) for v in x] if isinstance(x, list) else type(x)
    en, *others = (json.loads(p.read_text()) for p in sorted((ROOT / "tests/view/lang").glob("film-*.json"), key=lambda p: p.stem != "film-en"))
    assert others and all(shape(o) == shape(en) for o in others)


def test_manual_has_the_same_texts_in_every_language():
    folder = ROOT / "docs/manual"
    shape = lambda x: {k: shape(v) for k, v in x.items()} if isinstance(x, dict) else [shape(v) for v in x] if isinstance(x, list) else type(x)
    texts = {p.stem: json.loads(p.read_text()) for p in (folder / "lang").glob("*.json")}
    assert len(texts) > 1 and all(shape(t) == shape(texts["en"]) for t in texts.values())
    pictures = {p.name for p in (folder / "pictures").iterdir()}
    assert pictures == {p.replace("en-", f"{lang}-", 1) for lang in texts for p in pictures if p.startswith("en-")}


def test_readme_gets_the_code_before_it_starts_an_installer():
    """The Mac section once began with a script, without saying where that comes from."""
    start = (ROOT / "README.md").read_text().split("\n## Install")[1].split("```")[1]
    assert "raw.githubusercontent.com/ManusoftAI/kiste/main/install.sh" in start and (ROOT / "install.sh").exists()


def test_guides_name_files_that_exist():
    """For agents a wrong path in a guide is worse than none."""
    made = ("box/dist", "box/firmware/build", "box/wireguard-box.conf", "kiste/designs", "kiste/queue")   # built, private, on the card
    for doc in DOCS:
        for path in re.findall(r"`((?:kiste|box|docs|tests|install|shortcut|config\.example)/[\w./-]+)", doc.read_text()):
            assert path.startswith(made) or (ROOT / path).exists(), f"{doc.name}: {path}"


def test_guides_name_commands_that_exist():
    from kiste.__main__ import COMMANDS
    for doc in DOCS:
        for name in re.findall(r"(?:python -m kiste|`kiste|^kiste) ([a-z]+)\b", doc.read_text(), re.M):
            assert name in COMMANDS, f"{doc.name}: kiste {name}"
        for module in re.findall(r"python -m kiste\.([\w.]*\w)", doc.read_text()):
            path = ROOT / "kiste" / module.replace(".", "/")
            assert path.with_suffix(".py").exists() or (path / "__main__.py").exists(), f"{doc.name}: {module}"


def test_an_update_waits_longer_than_a_recording_can_take():
    """It once gave up after five minutes and would have restarted the box in the middle of a long recording."""
    folder = ROOT / "box/firmware/components"
    longest = int(re.search(r"define MAX_REC_SD_S (\d+)", (folder / "VoiceApp/voice_engine.c").read_text())[1])
    service = (folder / "box_service/box_service.c").read_text()
    minutes = int(re.search(r"define QUIET_WAIT_S \((\d+) \* 60\)", service)[1])
    assert minutes * 60 > longest and re.findall(r"^ +wait_until_quiet\((\w+)\);", service, re.M) == ["QUIET_WAIT_S"] * 2
    # a meeting can take hours: while it runs the waiting does not end
    assert re.search(r"busy\(void\) \{ return s_no_restart \|\|", service) and "busy(); i += !s_no_restart)" in service


def test_box_and_server_know_the_same_settings():
    """Names and limits in box_tune.h and kiste/box.py, the defaults in the example, and the answer fits into the buffer of the box."""
    lines = re.findall(r"^    X\((\w+), +(-?\d+), +(-?\d+), +(-?\d+)\)",
                       (ROOT / "box/firmware/components/box_config/include/box_tune.h").read_text(), re.M)
    assert {name: (int(low), int(high)) for name, _, low, high in lines} == SETTINGS
    example = (ROOT / "config.example/kiste.toml").read_text()
    for name, default, *_ in lines:
        assert re.search(rf"^# {name} = {default}\b", example, re.M), name
    service = (ROOT / "box/firmware/components/box_service/box_service.c").read_text()
    room = int(re.search(r"char buf\[(\d+)\]", service[service.index("static bool fetch_manifest"):])[1])
    largest = {"version": "x" * 31, "size": 10**7, "sha256": "x" * 64, "tz": "x" * 47, "config": {n: -99999 for n in SETTINGS}}
    assert len(json.dumps(largest)) < room


def test_box_does_not_measure_for_the_access_point():
    """Repeaters ask for it all the time (802.11k). While the box did it, questions and answers got stuck for minutes."""
    code = "".join(p.read_text() for p in (ROOT / "box/firmware/components").rglob("*.cpp") if "managed" not in str(p))
    assert re.findall(r"rm_enabled = (\d)", code) and "rm_enabled = 1" not in code


def test_box_transmits_with_less_power_from_the_start():
    """With full power packets of the box got lost next to the access point. Every way to a connection has to set it, also the first."""
    code = (ROOT / "box/firmware/components/system_status/system_status.cpp").read_text()
    start = code[code.index("case WIFI_EVENT_STA_START:"):code.index("case WIFI_EVENT_STA_CONNECTED:")]
    assert "setWifiPower(WIFI_POWER_NO_SIGNAL, 0);" in start
    assert len(re.findall(r"setWifiPower\([^;]+, failed\);\n +const esp_err_t result = esp_wifi_connect\(\);", code)) == code.count("= esp_wifi_connect()")
    assert "setWifiPower(access_point.rssi, 0);" in code and code.count("esp_wifi_set_max_tx_power") == 1


def test_box_goes_straight_to_the_access_point_it_found():
    """A second look through all channels cost 2.4 s. But only the first attempt: if that access point does not answer,
    the driver must be free to take another one. And a pinned one must never get into the saved Wi-Fi."""
    code = (ROOT / "box/firmware/components/system_status/system_status.cpp").read_text()
    best = code[code.index("bool connectBestKnown(int failed)"):]
    assert "std::exchange(_quick_connect, false)" in best
    quick = best[best.index("if (quick) {"):best.index("esp_wifi_connect()")]
    for part in ("WIFI_FAST_SCAN", "sta.channel = best->primary", "bssid_set = true", "WIFI_STORAGE_RAM"):
        assert part in quick, part
    assert len(re.findall(r"_quick_connect = true;", code)) == 2   # declaration, and once there is an address


def test_box_repeats_lost_packets_soon():
    """lwIP needs 3 steps of its slow timer (2 x the interval), with fewer it repeats packets that are just on their way."""
    for name in ("sdkconfig", "sdkconfig.defaults"):
        cfg = dict(re.findall(r"^CONFIG_LWIP_TCP_(\w+)=(\d+)$", (ROOT / "box/firmware" / name).read_text(), re.M))
        rto, step = int(cfg["RTO_TIME"]), 2 * int(cfg["TMR_INTERVAL"])
        assert rto <= 600 and rto // step >= 3, name
        assert rto * int(cfg["OOSEQ_TIMEOUT"]) >= 9000, name


def test_wifi_comes_before_the_microphone_when_woken():
    """With the recording first, signing in to the Wi-Fi failed again and again after deep sleep. Whoever starts the
    Wi-Fi later must cope with a driver that runs already, otherwise the clock is never set."""
    fw = ROOT / "box/firmware"
    main = (fw / "main/main.cpp").read_text()
    main = main[main.index("void app_main("):]
    assert 0 < main.index("nvs_flash_init()") < main.index("start_wifi_first()") < main.index("VoiceApp::earlyStart()")
    settings = (fw / "components/Settings/Settings.cpp").read_text()
    assert re.search(r"esp_wifi_get_mode\(&mode\) == ESP_OK \? ESP_OK : esp_wifi_init\(&cfg\)", settings)
    assert re.search(r"ip\.ip\.addr\) start_time_sync_once\(\);", settings)


def test_every_story_of_the_box_is_run():
    """Three of them were written and never put into the list."""
    code = (ROOT / "tests/box/test_engine.c").read_text()
    told = re.findall(r"^STORY\((\w+)\)", code, re.M)
    forgotten = [s for s in told if len(re.findall(rf"\b{s}\b", code)) < 3]   # DECL, STORY and the list, or a story in two halves
    assert len(told) > 100 and not forgotten


def test_vendors_are_named_in_their_adapters_only():
    """A new agent is one new file. Nobody should have to look through the code for the one before it."""
    vendor = re.compile(r"claude|anthropic|codex|openai|chatgpt|gemini|mistral|ollama|lm.studio", re.I)
    allowed = {"kiste/settings.py"}   # the default, and names from before kiste.toml
    files = [f for f in (ROOT / "kiste").rglob("*") if f.suffix in (".py", ".html", ".js") and "adapters" not in f.parts]
    files += [ROOT / "app.py", ROOT / "voice-resume"]
    found = [f"{f.relative_to(ROOT)}:{n}: {m[0]}" for f in files if f.relative_to(ROOT).as_posix() not in allowed
             for n, line in enumerate(f.read_text().splitlines(), 1) if (m := vendor.search(line))]
    assert len(files) > 30 and not found


def test_the_app_has_the_designs_of_the_box():
    spec = importlib.util.spec_from_file_location("designs", ROOT / "client/designs.py")
    designs = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(designs)
    assert designs.TO.read_text(encoding="utf-8") == designs.script(), "run client/designs.py"


def test_the_setup_speaks_german():
    """Everything `kiste setup`, `kiste connect` and what belongs to them ask and say is in kiste/lang/de/setup.py, otherwise there is English in between."""
    def texts(node):   # what is put in is "{}", as there
        match node:
            case ast.JoinedStr():
                return ["".join(v.value if isinstance(v, ast.Constant) else "{}" for v in node.values)]
            case ast.Constant(value=str(text)):
                return [text]
            case ast.IfExp():
                return texts(node.body) + texts(node.orelse)
            case ast.BinOp():
                return [t + "{}" * t.endswith("\n") for t in texts(node.left)]
            case ast.Call(func=ast.Attribute(value=ast.Dict() as known)):   # {...}.get(...)
                return [t for v in known.values for t in texts(v)]
            case ast.List():
                return [t for x in node.elts for t in texts(x)]
            case ast.Tuple():   # an option: its value is not shown
                return [t for x in node.elts[1:] for t in texts(x)]
        return []

    asked, files = set(), ["terminal", "setup", "agent_setup", "usb", "phone", "app", "connect", *(p.relative_to(ROOT / "kiste").with_suffix("")
                                                                                     for p in (ROOT / "kiste/adapters/brain").glob("*.py"))]
    for name in files:
        for node in ast.walk(ast.parse((ROOT / f"kiste/{name}.py").read_text(encoding="utf-8"))):
            if isinstance(node, ast.Return) and isinstance(node.value, ast.Tuple) and len(node.value.elts) == 2 and name in ("agent_setup", files[-1]):
                asked.update(t for t in texts(node.value) if t)   # a doubt about an answer
            if not isinstance(node, ast.Call):
                continue
            does = getattr(node.func, "attr", getattr(node.func, "id", ""))
            asked.update(t for arg in {"choice": node.args[:2], "Switch": node.args[1:2], "Offer": node.args[1:3], "talking": node.args}.get(
                does, node.args[:1] if does in ("on", "text", "secret", "say", "busy", "show", "wrong", "tr", "Stop") else []) for t in texts(arg))
            asked.update(k.value.value for k in node.keywords if k.arg == "needs" and k.value.value)
    known = lang_setup.TEXTS
    assert not [k for k, v in known.items() if k.count("{}") != v.count("{}")]
    names = re.compile(r"English|Deutsch|[{}\s:,?]*|.*\bcannot go on in the terminal\.|the program of .*|its folder .*|not logged in: .*|there is no model .*|.* does not list any models.*")
    terminal.speak("de")
    missing = [t for t in asked if t not in known and terminal.tr(t) == t and not names.fullmatch(t)]   # `kiste doctor` says the last ones, in English
    terminal.speak("en")
    assert len(asked) > 100 and not missing


def test_the_window_on_windows_has_no_white_frame():
    """For a shadow the library keeps a few pixels free around the page. Windows only makes them transparent if the size of the window can be changed."""
    window = json.loads((ROOT / "client/desktop/tauri.windows.conf.json").read_text(encoding="utf-8"))["app"]["windows"][0]
    assert not window["decorations"] and (window["resizable"] or not window["shadow"])


def test_what_is_held_in_deep_sleep_is_released_at_the_start():
    """A pin that stays held is dead after waking up: no picture, no sound, no touch, until the battery is empty."""
    code = (ROOT / "box/firmware/components/box_power/box_power.c").read_text(encoding="utf-8")
    held, released = (set(re.findall(r"[A-Z0-9]+_(?:[A-Z]+_)?GPIOS?\b", re.search(rf"\n(?:static )?void {name}\(void\)\n{{(.*?)\n}}", code, re.S)[1]))
                      for name in ("sleep_pins", "box_power_release_sleep_holds"))
    assert len(held) == 6 and held <= released, held - released


def test_volume_and_brightness_are_as_they_were_from_the_first_moment():
    """The first sound comes right after waking up, the first picture before the settings used to be read."""
    main = (ROOT / "box/firmware/main/main.cpp").read_text(encoding="utf-8")
    first, second = (m.start() for m in re.finditer(r"codec_volume_set\(cfg_level\(CFG_VOLUME\)", main))
    assert first < main.index("VoiceApp::earlyStart()") < second < main.index("bsp_extra_codec_init()")
    assert main.index("settings = init_nvs() == ESP_OK") < main.index("brightness_set(cfg_level(CFG_BRIGHTNESS))")


def test_a_silent_touch_chip_does_not_keep_the_display_dark():
    """The board software looks for the touch chip before it resets it. Sent to sleep it did not answer, and the start gave up."""
    firmware = ROOT / "box/firmware"
    power, board, main = ((firmware / f).read_text(encoding="utf-8") for f in (
        "components/box_power/box_power.c", "components/esp32_s3_touch_amoled_2_16/src/bsp_compat.c", "main/main.cpp"))
    start = re.search(r"\nvoid box_power_release_sleep_holds\(void\)\n{(.*?)\n}", power, re.S)[1]
    assert re.search(r"set_level\(TOUCH_RST_GPIO, 0\).*hold_dis\(TOUCH_RST_GPIO\).*vTaskDelay.*set_level\(TOUCH_RST_GPIO, 1\)", start, re.S)
    assert main.index("box_power_release_sleep_holds()") < main.index("VoiceApp::earlyStart()") < main.index("display = start_brookesia_display()")
    assert "esp_board_device_init(ESP_BOARD_DEVICE_NAME_LCD_TOUCH)" in board
    assert "return nullptr" not in re.search(r"if \(bsp_touch_get_handle\(&touch\) != ESP_OK\) {(.*?)}", main, re.S)[1]
