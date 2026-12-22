"""Serves setup.html like the box does, with the real C code (page.c) behind it. server.py <page.c program> <setup.html>"""
import http.server
import json
import subprocess
import sys
import threading

box = subprocess.Popen([sys.argv[1]], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
lock = threading.Lock()


def ask(request: dict) -> str:
    with lock:
        box.stdin.write(json.dumps(request) + "\n")
        box.stdin.flush()
        return box.stdout.readline()


class Handler(http.server.BaseHTTPRequestHandler):
    def reply(self, body: str, code: int = 200, kind: str = "application/json") -> None:
        self.send_response(code)
        self.send_header("Content-Type", kind)
        self.end_headers()
        self.wfile.write(body.encode())

    def allowed(self) -> bool:
        if self.headers.get("X-Kiste") == "123456":
            return True
        self.reply('{"error":"code"}', 403)
        return False

    def do_GET(self) -> None:
        if self.path == "/setup":
            with open(sys.argv[2], encoding="utf-8") as f:
                self.reply(f.read(), kind="text/html; charset=utf-8")
        elif self.path != "/api/setup":
            self.reply("{}", 404)
        elif self.allowed():
            state = json.loads(ask({"op": "state"}))
            self.reply(json.dumps(state | {"seen": ["Zuhause <b>5G</b>", "Büro"], "online": True, "version": "x"}))

    def do_POST(self) -> None:
        body = json.loads(self.rfile.read(int(self.headers["Content-Length"])))
        if self.allowed():
            self.reply(ask(body))

    def log_message(self, *args) -> None:
        pass


server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler)
print(server.server_port, flush=True)
server.serve_forever()
