"""Any language model behind the interface of OpenAI (POST /chat/completions): OpenAI itself, OpenRouter, Mistral, or a
model on your own computer with Ollama, LM Studio, llama.cpp or vLLM. It can only talk: no files, no tools, no web.

[openai_compatible]
url       default https://api.openai.com/v1; Ollama: http://127.0.0.1:11434/v1, LM Studio: http://127.0.0.1:1234/v1
model     name of the model, required
timeout   seconds for the whole answer

The key is a secret and belongs in .env: KISTE_OPENAI_COMPATIBLE_KEY=... Models of your own need none.
"""
import http.client
import json
import re
import socket
import threading
import urllib.parse

from kiste import registry
from kiste.contracts import BrainError, Capabilities, Done, Say, Turn
from kiste.speech import SentenceStream

from ._openai_setup import SETUP  # noqa: F401  what `kiste setup` asks

LIMIT = re.compile(r"quota|rate.?limit|usage limit|insufficient (funds|credits|balance)", re.I)


# A model that thinks first takes half a minute for a sentence somebody waits for. Not every server knows this, see quick()
AT_ONCE = {"reasoning_effort": "none", "temperature": 0}


class Thoughts:
    """Some models write what they think into the answer: <think>...</think> at the start. Nobody wants to hear that."""

    def __init__(self):
        self.held, self.over = "", False

    def drop(self, text: str) -> str:
        if self.over:
            return text
        self.held += text
        start = self.held.lstrip()
        if start.startswith("<think>"):
            _, end, rest = start.partition("</think>")
            if not end:
                return ""
        elif "<think>".startswith(start):   # could still become one, also when empty
            return ""
        else:
            rest = self.held
        self.over = True
        return rest


class OpenAICompatible:
    capabilities = Capabilities(isolated=True)

    def __init__(self, url, key, model, timeout, lang):
        self.url, self.key, self.model, self.timeout, self.lang = urllib.parse.urlsplit(url), key, model, timeout, lang
        self.at_once = AT_ONCE
        if self.url.scheme not in ("http", "https") or not self.url.hostname:
            raise ValueError(f"openai_compatible.url = {url!r} is not an address")

    def ready(self) -> bool:
        return bool(self.model and (self.key or self.url.hostname != "api.openai.com"))

    def messages(self, turn) -> list[dict]:
        out = [{"role": "system", "content": turn.instructions}] if turn.instructions else []
        for question, answer in turn.history:
            out += [{"role": "user", "content": question}, {"role": "assistant", "content": answer}]
        return [*out, {"role": "user", "content": turn.text}]

    def quick(self, instructions, text):
        said, seconds = text()
        turn = Turn(said, instructions)
        try:
            yield from self.ask(turn, self.at_once, seconds)
        except BrainError as e:
            if not self.at_once or not re.search(r"HTTP 4(00|22)\b", str(e)):
                raise
            self.at_once = {}   # it does not take these settings
            yield from self.ask(turn, {}, seconds)

    def ask(self, turn, more=None, timeout=None):
        timeout = timeout or self.timeout
        secure = self.url.scheme == "https"
        connection = (http.client.HTTPSConnection if secure else http.client.HTTPConnection)(
            self.url.hostname, self.url.port, timeout=timeout)
        late = threading.Event()
        try:
            connection.connect()
            sock = connection.sock

            def too_late():
                late.set()
                try:
                    sock.shutdown(socket.SHUT_RDWR)   # wakes up the reading below
                except OSError:
                    pass
            timer = threading.Timer(timeout, too_late)
            timer.start()
            try:
                yield from self._answer(connection, turn, more or {})
            finally:
                timer.cancel()
            if late.is_set():
                raise BrainError("timeout")
        except (OSError, http.client.HTTPException) as e:
            if late.is_set() or isinstance(e, TimeoutError):
                raise BrainError("timeout") from None
            raise BrainError("failed", f"{self.url.netloc}: {e or type(e).__name__}") from None
        finally:   # also stops the model when the server does not want the rest of the answer
            connection.close()
        yield Done()

    def _answer(self, connection, turn, more):
        headers = {"Content-Type": "application/json", "Connection": "close"}
        if self.key:
            headers["Authorization"] = f"Bearer {self.key}"
        body = json.dumps({"model": self.model, "messages": self.messages(turn), "stream": True, **more})
        connection.request("POST", self.url.path.rstrip("/") + "/chat/completions", body.encode(), headers)
        with connection.getresponse() as response:
            if response.status != 200:
                raise self._error(response.status, response.read(4000).decode(errors="replace"))
            sentences, thoughts = SentenceStream(self.lang), Thoughts()
            finished = False
            for line in response:
                if not line.startswith(b"data:"):
                    continue
                data = line[5:].strip()
                if data == b"[DONE]":
                    finished = True
                    break
                chunk = json.loads(data)
                if chunk.get("error"):   # went wrong in the middle of the answer
                    raise self._error(200, json.dumps(chunk))
                for choice in chunk.get("choices") or []:
                    finished = finished or bool(choice.get("finish_reason"))
                    text = thoughts.drop((choice.get("delta") or {}).get("content") or "")
                    yield from map(Say, sentences.feed(text))
            yield from map(Say, sentences.rest())
            if not finished:
                raise http.client.IncompleteRead(b"")

    @staticmethod
    def _error(status: int, body: str) -> BrainError:
        try:
            detail = json.loads(body)["error"]
            message = f"{detail.get('code') or detail.get('type') or ''} {detail.get('message') or ''}".strip()
        except (ValueError, KeyError, TypeError, AttributeError):
            message = body.strip()
        limit = status in (402, 429) or LIMIT.search(message)
        return BrainError("limit" if limit else "failed", f"HTTP {status}: {message[:500]}")


def create(settings):
    return OpenAICompatible(settings.str("openai_compatible.url", "https://api.openai.com/v1"),
                            settings.str("openai_compatible.key"), settings.str("openai_compatible.model"),
                            settings.int("openai_compatible.timeout", 120), registry.language(settings))
