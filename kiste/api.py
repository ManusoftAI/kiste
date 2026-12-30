"""The device protocol: HTTP interface for the box, the phone and your own devices, described in docs/protocol.md."""
from __future__ import annotations

import hmac
import json
import re
import shutil
import tempfile
import time
import uuid
from contextlib import asynccontextmanager
from datetime import datetime
from pathlib import Path
from typing import AsyncIterator, Optional

import anyio
from fastapi import Depends, FastAPI, File, Form, Header, HTTPException, Query, Request, UploadFile
from fastapi.exceptions import RequestValidationError
from fastapi.responses import FileResponse, JSONResponse, Response
from starlette.requests import ClientDisconnect

from . import audio as sound
from . import phone
from . import commands, version
from .commands import DO_FRESH_S
from .cursors import shown
from .dictation import ID, Place
from .jobs import is_done, is_readable, now_iso
from .server import Server

MAX_UPLOAD = 50 * 1024 * 1024
AUDIO_EXT = {"audio/mp4": ".m4a", "audio/x-m4a": ".m4a", "audio/m4a": ".m4a", "audio/aac": ".aac",
             "audio/wav": ".wav", "audio/x-wav": ".wav", "audio/mpeg": ".mp3", "audio/ogg": ".ogg",
             "audio/opus": ".opus", "audio/webm": ".webm"}


def yes(value: Optional[str]) -> bool:
    return str(value or "").lower() in ("1", "true", "yes", "ja")


def age_s(job: dict) -> float:
    return time.time() - datetime.fromisoformat(job["updated"]).timestamp()


def public(job: dict, request: Optional[Request] = None) -> dict:
    out = {k: job.get(k) for k in (
        "id", "status", "created", "updated", "transcript", "answer", "error",
        "session_id", "timings", "source", "speaker", "who")}
    if job.get("answered_in"):   # sent late together with others: the answer is there, this one has none
        out["answered_in"] = job["answered_in"]
    out["done"], out["readable"] = is_done(job), is_readable(job)
    # plain string so an iOS Shortcut can compare it without Boolean quirks
    out["ready"] = "yes" if out["done"] else "no"
    out["parts"] = len(job.get("parts") or [])
    if out["done"] and job.get("audio"):
        path = f"/api/jobs/{job['id']}/audio"
        out["audio_url"] = str(request.base_url).rstrip("/") + path if request else path
    return out


def box_format(path: Path, format: str) -> Optional[FileResponse]:
    """?format=wav|mp3 for the box: the WAV version, or an MP3 made from it."""
    wav = path.with_suffix(".wav")
    if format not in ("wav", "mp3") or not wav.exists():
        return None
    if format == "wav":
        return FileResponse(wav, media_type="audio/wav", filename=wav.name)
    mp3 = sound.wav_to_mp3(wav, path.with_suffix(".mp3"))
    return FileResponse(mp3, media_type="audio/mpeg", filename=mp3.name)


class Places:
    """What stands where the next text goes. It is only needed for the dictation right after it."""
    KEPT_S = 300

    def __init__(self):
        self._all: dict[str, tuple[float, Place]] = {}

    def add(self, place: Place) -> str:
        now, key = time.monotonic(), str(uuid.uuid4())
        self._all = {k: v for k, v in list(self._all.items()) if now - v[0] < self.KEPT_S} | {key: (now, place)}
        return key

    def get(self, key: str) -> Optional[Place]:
        """The same one again: a dictation may be sent twice."""
        return self._all[key][1] if key in self._all else None


async def said(request: Request) -> dict:
    """A small JSON object."""
    body = b""
    async for chunk in request.stream():
        body += chunk
        if len(body) > 1 << 20:
            raise HTTPException(413, "too much")
    try:
        out = json.loads(body)
    except ValueError:
        out = None
    if not isinstance(out, dict):
        raise HTTPException(400, "bad json")
    return out


def computer(name: str) -> str:
    """As the apps call themselves, see kiste/cursors.py."""
    return re.sub(r"[^\w-]", "", name)[:20].lower()


def create_app(server: Server) -> FastAPI:
    jobs, pipeline, voices, box = server.jobs, server.pipeline, server.voices, server.box

    @asynccontextmanager
    async def lifespan(_app):
        server.start()
        yield

    app = FastAPI(title="Kiste Server", lifespan=lifespan)
    app.state.server = server

    def auth(authorization: str = Header(default=""), token: str = Query(default="")) -> None:
        given = authorization.removeprefix("Bearer ").strip() or token
        if not server.token or not hmac.compare_digest(given.encode(), server.token.encode()):
            raise HTTPException(401, "unauthorized")

    protected = [Depends(auth)]
    # Waiting takes a thread each. With weak Wi-Fi the box asks again while its old calls are still waiting: in the pool
    # all calls share (40 threads) they would keep out everything else, uploads too
    waiting = anyio.CapacityLimiter(200)
    places = Places()

    async def wait_for(job_id: str, seconds: float, until=None) -> Optional[dict]:
        return await anyio.to_thread.run_sync(jobs.wait, job_id, seconds, until, limiter=waiting)

    async def existing(id: str, wait: float) -> tuple[str, Optional[dict]]:
        """(job id, job if this upload is a repetition). Answers only when it is known who speaks: the box needs it."""
        if not id:
            return str(uuid.uuid4()), None
        try:
            id = str(uuid.UUID(id))
        except ValueError:
            raise HTTPException(400, "id must be a UUID")
        job = jobs.load(id)
        if not job:
            return id, None
        if not job.get("who") and not is_done(job):
            await anyio.to_thread.run_sync(voices.classify_upload, id)
        return id, await wait_for(id, wait)

    async def store(dest: Path, chunks: AsyncIterator[bytes], empty: str) -> None:
        size = 0
        with dest.open("wb") as f:
            async for chunk in chunks:
                size += len(chunk)
                if size > MAX_UPLOAD:
                    raise HTTPException(413, "audio too large")
                f.write(chunk)
        if size == 0:
            raise HTTPException(400, empty)

    async def receive(job_id: str, ext: str, chunks: AsyncIterator[bytes], empty: str) -> str:
        """Store the recording, returns its file name."""
        d = jobs.dir(job_id)
        d.mkdir(parents=True, exist_ok=True)
        dest = d / f"input{ext}"
        try:
            await store(dest, chunks, empty)
        except BaseException:   # also when the connection breaks off: half a recording belongs to nobody
            if not jobs.load(job_id):
                shutil.rmtree(d, ignore_errors=True)
            raise
        return dest.name

    async def run(job: dict, wait: float, request: Request) -> dict:
        if jobs.load(job["id"]):   # the same upload twice at the same moment: the other one was faster
            return public(await wait_for(job["id"], wait), request)
        jobs.save(job)
        await anyio.to_thread.run_sync(voices.classify_upload, job["id"])
        pipeline.submit(job["id"])
        return public(await wait_for(job["id"], wait), request)

    def known(job_id: str) -> str:
        if not re.fullmatch(r"[0-9a-f-]{36}", job_id):
            raise HTTPException(404)
        return job_id

    # ------------------------------------------------------------------ ask

    @app.get("/health")
    def health() -> dict:
        return {"ok": True, "queue": pipeline.queue.qsize() + (pipeline.late_queue.qsize() if pipeline.late_queue is not None else 0)}

    running = version.here()   # now, not when somebody asks: an update changes the folder and not what is running

    @app.get("/api/version", dependencies=protected)
    def which_version() -> dict:
        return {"version": running}

    @app.get("/phone")
    def phone_page() -> FileResponse:
        """Without a token, there is nothing secret in it: `kiste phone` puts the token behind the # of the address."""
        return FileResponse(Path(__file__).with_name("phone.html"), media_type="text/html", headers={"Cache-Control": "no-cache"})

    @app.get("/phone/{name}.shortcut")
    def phone_shortcut(name: str) -> FileResponse:
        if not (path := phone.signed(server.settings.data, name)):
            raise HTTPException(404, "not there, run kiste phone")
        return FileResponse(path, media_type="application/octet-stream", filename=path.name)

    @app.post("/api/ask", dependencies=protected)
    @app.post("/api/kids/ask", dependencies=protected)
    async def ask(
        request: Request,
        audio: Optional[UploadFile] = File(default=None),
        text: Optional[str] = Form(default=None),
        id: Optional[str] = Form(default=None),
        new: Optional[str] = Form(default=None),
        source: Optional[str] = Form(default=None),
        interrupted: Optional[str] = Form(default=None),
        heard: Optional[int] = Form(default=None),
        recorded_at: Optional[int] = Form(default=None),
        device: Optional[str] = Form(default=None),
        about: Optional[str] = Form(default=None),
        can: Optional[int] = Form(default=None),
        servers: Optional[str] = Form(default=None),
        does: Optional[str] = Form(default=None),
        inserts: Optional[str] = Form(default=None),
        to: Optional[str] = Form(default=None),
        wait: float = Query(default=25),
        new_q: Optional[str] = Query(default=None, alias="new"),
    ):
        """Start a job. Send `audio` (any format ffmpeg reads) or `text`.

        `id` (client-chosen UUID) makes uploads idempotent for devices that retry
        after being offline. `new=1` starts a fresh conversation. Waits up to
        `wait` seconds (max 55) for the answer before returning the job state.
        """
        if kids := of_kids(request):
            about = inserts = can = None   # only the owner's business
        job_id, job = await existing(id or "", wait)
        if job:
            return public(job, request)
        text = (text or "").strip()
        if not audio and not text:
            raise HTTPException(400, "send audio or text")
        if about and not re.fullmatch(r"[a-z_]{1,20}:[\w-]{1,60}", about):
            raise HTTPException(400, "about must be app:key")
        job = {"id": job_id, "status": "queued", "created": now_iso(), "source": source or "", "new": yes(new or new_q)}
        if kids:
            job["kids"] = True
        if interrupted and re.fullmatch(r"[0-9a-f-]{36}", interrupted):   # box: this answer was cut short
            job["cut"] = {"job": interrupted, "heard": max(0, int(heard or 0))}
        if recorded_at and 1767225600 < recorded_at < time.time() + 300:   # box: Unix time, if its clock was set
            job["recorded_at"] = int(recorded_at)
        if name := re.sub(r"[^\w-]", "", device or "")[:40]:   # several boxes: whose question was it?
            job["device"] = name
        if can:   # box: which commands it knows, see kiste/commands.py
            job["can"] = can
            if there := commands.servers(servers or ""):
                job["servers"] = there
            if source != "box" and (names := [w for w in (does or "").split() if w in (*commands.BOX.values(), "server")]):
                job["does"] = names
        if inserts in ("1", "literal"):   # "Dictate ..." becomes text, the client puts it where the cursor stands
            job["inserts"] = inserts
            if to := computer(to or ""):   # unless another one is named
                job["to"] = to
        if about:   # a conversation of its own, started in an app
            job["about"] = about
        if audio:
            ext = Path(audio.filename or "").suffix.lower() or ".m4a"
            if not re.fullmatch(r"\.[a-z0-9]{1,5}", ext):
                ext = ".m4a"

            async def chunks():
                while chunk := await audio.read(1 << 20):
                    yield chunk
            job["input"] = await receive(job_id, ext, chunks(), "empty audio")
        else:
            job["transcript"] = text
        return await run(job, wait, request)

    @app.post("/api/say", dependencies=protected)
    async def say(request: Request, wait: float = Query(default=25), source: str = Query(default=""),
                  new: str = Query(default=""), id: str = Query(default="")):
        """Shortcut-friendly variant of /api/ask: the body is either the raw audio file
        or JSON {"text": "...", "new": "1"}. Same answer format as /api/ask."""
        job_id, job = await existing(id, wait)
        if job:
            return public(job, request)
        ctype = request.headers.get("content-type", "").split(";")[0].strip().lower()
        job = {"id": job_id, "status": "queued", "created": now_iso(), "source": source, "new": yes(new)}
        if ctype == "application/json":
            try:
                body = dict(await request.json())
            except (ValueError, TypeError):
                raise HTTPException(400, "bad json")
            job["transcript"] = str(body.get("text") or "").strip()
            if not job["transcript"]:
                raise HTTPException(400, "empty text")
            job["new"] = job["new"] or yes(body.get("new"))
        else:
            job["input"] = await receive(job_id, AUDIO_EXT.get(ctype, ".m4a"), request.stream(), "empty body")
        return await run(job, wait, request)

    @app.post("/api/dictate", dependencies=protected)
    async def dictate(request: Request, literal: str = Query(default=""), id: str = Query(default=""), device: str = Query(default=""),
                      insert: str = Query(default=""), to: str = Query(default=""), place: str = Query(default="")) -> dict:
        """The body is a recording, the answer its text, corrected by the brain. No job, and the recording is not kept.
        `place`: what stands where it goes, from /api/place, or with `insert` that computer is asked for it.
        `insert=1`: the text does not belong to this device but to the computer that was used last, or to `to`, if the owner is speaking."""
        device = re.sub(r"[^\w-]", "", device)[:40]
        ctype = request.headers.get("content-type", "").split(";")[0].strip().lower()
        with tempfile.TemporaryDirectory(prefix="kiste-") as folder:
            recording = Path(folder) / f"input{AUDIO_EXT.get(ctype, '.wav')}"
            await store(recording, request.stream(), "empty body")
            there: list = []

            def fits() -> bool:   # another voice must not even learn what is marked there
                if not there:
                    there.append(bool(yes(insert) and server.cursors.ready(device, computer(to)) and voices.is_owner(recording)))
                return there[0]

            def look() -> Optional[Place]:
                return places.get(place) if not yes(insert) else server.cursors.look(device, computer(to)) if fits() else None
            out = await anyio.to_thread.run_sync(server.dictation.write, recording, yes(literal), look, limiter=waiting)
            if yes(insert) and (out["text"] or out["change"]):
                await anyio.to_thread.run_sync(fits, limiter=waiting)
        if out["text"]:
            out["id"] = server.texts.add(out["text"], id, device)
        if yes(insert):
            key = out.get("id") or (id if ID.fullmatch(id) else str(uuid.uuid4()))
            out["inserted"] = await anyio.to_thread.run_sync(server.cursors.insert, key, out["text"], device, out["enter"], computer(to), out["change"], limiter=waiting) \
                if there and there[0] and out["change"] != "failed" else ""
            if out["change"] and not out["text"]:   # there is no new text, and the box shows what it gets
                out["text"] = server.pipeline.done_with_it(out["change"], bool(out["inserted"]))
        return out

    @app.post("/api/place", dependencies=protected)
    async def place(request: Request) -> dict:
        """What is marked where a dictation of this device will go, see Place in kiste/dictation.py. In the body, because addresses end up in logs."""
        return {"id": places.add(Place.of(await said(request)))}

    @app.get("/api/targets", dependencies=protected)
    def targets(os: str = Query(default="")) -> dict:
        """How the app recognises the programs that need something special, and what it does differently there, see docs/targets.md."""
        return {"targets": server.targets.for_app(os)}

    @app.get("/api/cursor", dependencies=protected)
    async def cursor(device: str = Query(default=""), idle: float = Query(default=0), wait: float = Query(default=25),
                     looks: str = Query(default="")) -> dict:
        """A computer waits for text that was dictated to another device. Only the id: see kiste/cursors.py. With `looks` it can also
        be asked what stands there, then the answer has `look`."""
        seat = await anyio.to_thread.run_sync(server.cursors.wait, re.sub(r"[^\w-]", "", device)[:40], idle, min(max(wait, 0), 55), yes(looks),
                                              limiter=waiting)
        return {"id": seat.key} | ({"look": True} if seat.look else {})

    @app.post("/api/cursor/{key}/place", dependencies=protected)
    async def looked(key: str, request: Request) -> dict:
        if not server.cursors.looked(key, await said(request)):
            raise HTTPException(410, "too late")
        return {"ok": True}

    @app.post("/api/cursor/{key}", dependencies=protected)
    def take_text(key: str) -> dict:
        if (offer := server.cursors.take(key)) is None:
            raise HTTPException(410, "too late")
        return {"text": offer.text, "enter": offer.enter} | ({"change": offer.change} if offer.change else {})

    @app.post("/api/cursor/{key}/done", dependencies=protected)
    def text_written(key: str, ok: str = Query(default="1")) -> dict:
        server.cursors.written(key, yes(ok))
        return {"ok": True}

    @app.get("/api/dictations", dependencies=protected)
    def dictations(limit: int = Query(default=100), chars: int = Query(default=0)) -> dict:
        """The texts of the last days, newest first. `chars` cuts them, for a small display."""
        out = server.texts.all()[:max(1, min(limit, 500))]
        return {"days": server.texts.days, "dictations": [d | {"text": d["text"][:chars] + "…"} if 0 < chars < len(d["text"]) else d for d in out]}

    @app.get("/api/dictations/{key}", dependencies=protected)
    def one_dictation(key: str) -> dict:
        if not (one := next((d for d in server.texts.all() if d["id"] == key), None)):
            raise HTTPException(404)
        return one

    @app.post("/api/dictations/{key}/insert", dependencies=protected)
    async def insert_dictation(key: str, device: str = Query(default=""), to: str = Query(default="")) -> dict:
        """One from before, now where the cursor stands on the computer that was used last, or on `to`. Every call is a new wish, so none is to be repeated."""
        if not (text := server.texts.get(key)):
            raise HTTPException(404)
        return {"inserted": await anyio.to_thread.run_sync(server.cursors.insert, f"{key}-{uuid.uuid4().hex[:8]}", text,
                                                           re.sub(r"[^\w-]", "", device)[:40], False, computer(to), limiter=waiting)}

    @app.delete("/api/dictations/{key}", dependencies=protected)
    def forget_dictation(key: str) -> dict:
        if not server.texts.delete(key):
            raise HTTPException(404)
        return {"ok": True}

    @app.post("/api/conversation/new", dependencies=protected)
    def new_conversation():
        server.owner.memory.reset()
        return {"ok": True}

    def of_kids(request: Request) -> bool:
        """Under /api/kids everything is in the kids mode, whoever speaks. A path of its own: a server that does not know it must not answer as always."""
        if kids := request.url.path.startswith("/api/kids/"):
            if not server.kids.could_run():
                raise HTTPException(409, "the kids mode is not set up")
        return kids

    def one_conversation(key: str, kids: bool) -> dict:
        if not (one := next((c for c in server.conversations(kids) if c["id"] == key), None)):
            raise HTTPException(404)
        return one

    @app.get("/api/conversations", dependencies=protected)
    @app.get("/api/kids/conversations", dependencies=protected)
    def conversations(request: Request, limit: int = Query(default=50)) -> dict:
        """What was talked about, newest first: the first question of each, what it was about, how many there are, when the last one was."""
        kids = of_kids(request)
        memory, all_ = (server.kids if kids else server.owner).memory, server.conversations(kids)
        now = memory.session() or (getattr(memory, "older", "") or all_[-1]["id"] if all_ and memory.history() else "")
        server.summaries.wake()
        return {"conversations": [{"id": c["id"], "t": c["t"], "n": len(c["turns"]), "title": c["turns"][0]["question"][:200],
                                   "summary": server.summaries.get(c["id"]), "on": c["id"] == now} for c in all_[::-1][:max(1, min(limit, 200))]]}

    @app.get("/api/conversations/{key}", dependencies=protected)
    @app.get("/api/kids/conversations/{key}", dependencies=protected)
    def conversation_turns(request: Request, key: str, last: int = Query(default=0), chars: int = Query(default=0)) -> dict:
        """`last`: only so many turns from the end, `chars`: no longer than this each, for a small display."""
        one = one_conversation(key, of_kids(request))
        cut = lambda s: s[:chars] + "…" if 0 < chars < len(s) else s
        return one | {"turns": [t | {"question": cut(t["question"]), "answer": cut(t["answer"])} for t in one["turns"][-max(last, 0):]]}

    @app.post("/api/conversations/{key}/continue", dependencies=protected)
    @app.post("/api/kids/conversations/{key}/continue", dependencies=protected)
    def continue_conversation(request: Request, key: str) -> dict:
        """The next question belongs to it, from whatever device."""
        kids = of_kids(request)
        turns = one_conversation(key, kids)["turns"]
        (server.kids if kids else server.owner).memory.go_on(key, [(t["question"], t["answer"]) for t in turns])
        return {"ok": True}

    # ------------------------------------------------------------------ answers

    @app.get("/api/jobs/{job_id}", dependencies=protected)
    async def get_job(job_id: str, request: Request, wait: float = Query(default=0)):
        job = await wait_for(known(job_id), wait)
        if not job:
            raise HTTPException(404)
        return public(job, request)

    @app.get("/api/jobs/{job_id}/audio", dependencies=protected)
    def get_audio(job_id: str, format: str = Query(default="")):
        job = jobs.load(known(job_id))
        if not job or not job.get("audio"):
            raise HTTPException(404, "no audio yet")
        path = jobs.dir(job_id) / job["audio"]
        if (alt := box_format(path, format)) is not None:
            return alt
        media = "audio/mp4" if path.suffix == ".m4a" else "audio/wav"
        return FileResponse(path, media_type=media, filename=f"answer{path.suffix}")

    @app.get("/api/jobs/{job_id}/next", dependencies=protected)
    async def next_part(job_id: str, request: Request, after: int = Query(default=0), wait: float = Query(default=25)):
        """Long-poll for the answer part after `after` (start with 0), to play an answer sentence by sentence.
        `ready` yes: play `url`, then ask again with after=`part`, as long as `more` is yes.
        Answers without parts (errors, "new conversation") come as one part: the whole answer audio."""
        job = await wait_for(known(job_id), wait, lambda j: len(j.get("parts") or []) > after)
        if not job:
            raise HTTPException(404)
        base = str(request.base_url).rstrip("/") + f"/api/jobs/{job_id}"
        parts, texts, done = job.get("parts") or [], job.get("part_texts") or [], is_done(job)
        out = {"status": job.get("status"), "answer": job.get("answer"), "transcript": job.get("transcript"),
               "ready": "no", "part": after, "more": "no" if done else "yes", "url": "", "text": ""}
        if job.get("source") == "box":
            # The box reads at most 8 KB (firmware until 2026-12-22) and shows 512 bytes of the question; it takes the
            # answer from `text`. After a long recording the message did not fit and it waited forever.
            out.update(answer=None, transcript=(job.get("transcript") or "")[:500] or None)
        if job.get("empty"):
            out["empty"] = "yes"
        if job.get("dictated") and done:
            out["dictated"], out["enter"] = server.texts.get(job_id), bool(job.get("enter"))
        if job.get("do") and done and age_s(job) < DO_FRESH_S:
            out["do"] = job["do"]
        if len(parts) > after:
            n = after + 1
            out.update(ready="yes", part=n, url=f"{base}/parts/{n}",
                       more="yes" if not done or len(parts) > n else "no",
                       text=texts[n - 1] if len(texts) >= n else "")
        elif done and not parts and after == 0 and job.get("audio"):
            out.update(ready="yes", part=1, url=f"{base}/audio", more="no",
                       text=job.get("answer") or job.get("error") or "")
        return out

    @app.get("/api/jobs/{job_id}/parts/{n}", dependencies=protected)
    def get_part(job_id: str, n: int, format: str = Query(default="")):
        parts = (jobs.load(known(job_id)) or {}).get("parts") or []
        if not 1 <= n <= len(parts):
            raise HTTPException(404, "no such part yet")
        path = jobs.dir(job_id) / parts[n - 1]
        pipeline.interruptions.goes_on(job_id, n)
        if (alt := box_format(path, format)) is not None:
            return alt
        return FileResponse(path, media_type="audio/mp4", filename=f"part{n}.m4a")

    @app.get("/api/jobs", dependencies=protected)
    def list_jobs(request: Request, since: str = "", limit: int = 20, brief: bool = False, device: str = ""):
        """Jobs updated after `since` (ISO time), newest last. For devices syncing answers.
        `brief=1` leaves texts and details out (the box only needs ids, times and who asked), `device` those of other devices."""
        out = [public(j, request) for j in jobs.recent(since, max(1, min(limit, 200)), device)]
        if brief:   # the box reads 40 of them, and has little memory
            for j in out:
                j["transcript"] = j["answer"] = None
                for k in ("timings", "speaker", "session_id", "error"):
                    del j[k]
        return out

    # ------------------------------------------------------------------ the box itself

    @app.get("/api/box/usage", dependencies=protected)
    def box_usage(refresh: bool = False) -> dict:
        """Quotas of the brain in a form that knows no vendors, see contracts.usage_shape."""
        return server.usage(refresh)

    @app.get("/api/box/firmware", dependencies=protected)
    def box_firmware(request: Request, version: str = "", ip: str = "", reset: str = "", config: int = 0) -> JSONResponse:
        manifest = box.manifest(version, ip or (request.client.host if request.client else ""), reset, bool(config))
        return JSONResponse(manifest if "version" in manifest else {"error": "no firmware built", **manifest})   # not 404: the box
        # would take the server for unreachable and ask every minute

    @app.get("/api/box/firmware.bin", dependencies=protected)
    def box_firmware_bin() -> FileResponse:
        path = box.dist / "firmware.bin"
        if not path.exists():
            raise HTTPException(404, "no firmware built")
        return FileResponse(path, media_type="application/octet-stream")

    @app.get("/api/box/cursor", dependencies=protected)
    def box_cursor(device: str = "") -> dict:
        """The computer that would get a dictation now, for the display. Empty: it only goes to the dictations.
        `chosen`: it was chosen on this box and stays that, even while it is not `there`."""
        device = re.sub(r"[^\w-]", "", device)[:40]
        name, names = server.cursors.name(device), server.cursors.names(device)
        return {"name": shown(name), "names": [shown(n) for n in names], "chosen": bool(server.cursors.chosen(device)), "there": name in names}

    @app.post("/api/box/cursor", dependencies=protected)
    def choose_cursor(device: str = "", to: str = "") -> dict:
        """All dictations of this box go to that computer from now on. Empty: to the one used last."""
        server.cursors.choose(re.sub(r"[^\w-]", "", device)[:40], computer(to))
        return box_cursor(device)

    @app.post("/api/box/arrived", dependencies=protected)
    def box_arrived(device: str = "") -> dict:
        """The box has sent what was waiting on it: how many recordings are being worked on, and for how long."""
        return server.arrivals.tell(re.sub(r"[^\w-]", "", device)[:40])

    @app.post("/api/box/status", dependencies=protected)
    def box_status(
        request: Request,
        bat: int = -1, mv: int = 0, charging: int = 0, screen: str = "", state: str = "",
        rssi: int = 0, uptime: int = 0, version: str = "", icc: int = -1, bssid: str = "", ch: int = 0,
    ) -> dict:
        box.status(request.client.host if request.client else "", bat, mv, charging, screen, state, rssi, uptime,
                   version, icc, bssid, ch)
        return {"ok": True}

    @app.post("/api/box/log", dependencies=protected)
    async def box_log(request: Request, boot: str = "", pos: int = 0, uptime: int = 0, version: str = "",
                      device: str = "") -> dict:
        body = await request.body()
        if len(body) > 64 * 1024:
            raise HTTPException(413, "log chunk too large")
        boot = f"{device[:6]}-{boot}" if device else boot   # every box counts its starts itself
        return {"ok": True} if box.log(body, boot, pos, uptime, version) else {"ok": True, "dup": True}

    for part in server.apps.values():
        part.routes(app, protected)

    @app.exception_handler(HTTPException)
    async def http_error(_request: Request, exc: HTTPException):
        return JSONResponse({"error": exc.detail}, status_code=exc.status_code)

    @app.exception_handler(RequestValidationError)
    async def bad_parameter(_request: Request, exc: RequestValidationError):
        e = exc.errors()[0]
        return JSONResponse({"error": f"{e['loc'][-1]}: {e['msg']}"}, status_code=400)

    @app.exception_handler(ClientDisconnect)
    async def gone(_request: Request, _exc: ClientDisconnect):   # weak Wi-Fi: the box sends it again, nothing to log
        return Response(status_code=499)

    return app
