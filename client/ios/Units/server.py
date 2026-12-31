"""A server for the tests: answers every question with the same three sentences. server.py [port]; what it was asked is on stdout."""
import io, json, math, re, struct, sys, time, wave
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import urlparse, parse_qs
TEXT = ["At the beginning of May.", "They stay until August.", "Then they fly to Africa."]
JOBS = {}
def tone(seconds):
    f = io.BytesIO(); w = wave.open(f, "wb"); w.setnchannels(1); w.setsampwidth(2); w.setframerate(16000)
    w.writeframes(b"".join(struct.pack("<h", int(6000 * math.sin(i / 16000 * 2 * math.pi * 330))) for i in range(int(16000 * seconds)))); w.close()
    return f.getvalue()
class H(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"
    def log_message(self, *a): print(time.strftime("%H:%M:%S"), *a[1:], flush=True)
    def out(self, what, kind="application/json"):
        body = what if isinstance(what, bytes) else json.dumps(what).encode()
        self.send_response(200); self.send_header("Content-Type", kind); self.send_header("Content-Length", str(len(body))); self.end_headers(); self.wfile.write(body)
    def do_POST(self):
        body = self.rfile.read(int(self.headers.get("Content-Length", 0))); path = urlparse(self.path).path
        if path.endswith("ask"):
            id = re.search(rb'name="id"\r\n\r\n([\w-]+)', body); id = id[1].decode() if id else "x"
            JOBS[id] = time.time(); print("ASK", id, len(body), "bytes", flush=True); return self.out({"id": id, "status": "queued"})
        if path == "/api/dictate": print("DICTATE", len(body), flush=True); time.sleep(1); return self.out({"text": "Please bring some milk.", "inserted": "Please bring some milk."})
        self.out({"ok": True})
    def do_GET(self):
        u = urlparse(self.path); q = parse_qs(u.query); path = u.path
        if m := re.fullmatch(r"/api/jobs/([\w-]+)/next", path):
            after = int(q["after"][0]); began = JOBS.setdefault(m[1], time.time() - 9)
            while time.time() - began < 3 + after: time.sleep(.1)
            return self.out({"ready": "yes", "part": after + 1, "url": f"http://x/api/jobs/{m[1]}/parts/{after + 1}", "text": TEXT[after], "transcript": "When do the swifts come back?", "more": "yes" if after + 1 < len(TEXT) else "no", "empty": "no"} if after < len(TEXT) else {"ready": "no", "more": "no", "empty": "no"})
        if "/parts/" in path: return self.out(tone(4), "audio/wav")
        if path == "/api/box/usage": return self.out({"limits": [{"label": "5 h", "used": 0.37, "status": "allowed"}]})
        if path.endswith("conversations"): return self.out({"conversations": [{"id": "c1", "title": "Swifts", "t": time.time()}]})
        if "conversations/" in path: return self.out({"turns": [{"job": "j1", "question": "When?", "answer": TEXT[0]}]})
        if path == "/api/version": return self.out({"version": "0.3.0"})
        if path == "/api/box/meetings": return self.out({"meetings": []})
        self.out({"jobs": [], "dictations": [], "ok": True})
ThreadingHTTPServer(("127.0.0.1", int((sys.argv + ["8797"])[1])), H).serve_forever()
