"""The questions for the openai-compatible adapter: address, key and model, tried out at once. Finds models on this computer by itself."""
from __future__ import annotations

import difflib
import http.client
import json
import os
import re
import urllib.error
import urllib.request

from kiste.contracts import ELSEWHERE, LOCAL, Offer
from kiste.terminal import Stop, tr

SERVERS = {"Ollama": "http://127.0.0.1:11434/v1", "LM Studio": "http://127.0.0.1:1234/v1"}
OPENAI = "https://api.openai.com/v1"
ONLY = "only talks, no files and no tools"


def models_at(url: str, key: str = "", timeout: float = 3) -> tuple[int, list[str]]:
    """Asks an OpenAI-compatible address for its models. Returns the code of the answer, 0 = nobody there, and the models."""
    try:
        head = {"Authorization": f"Bearer {key}"} if key else {}
        with urllib.request.urlopen(urllib.request.Request(f"{url}/models", headers=head), timeout=timeout) as r:
            return r.status, [m["id"] for m in json.load(r)["data"] if "embed" not in m["id"]]
    except urllib.error.HTTPError as e:
        return e.code, []
    except (OSError, http.client.HTTPException, UnicodeError):
        return 0, []
    except (ValueError, KeyError, TypeError):   # a web page, for example
        return 404, []


def about_address(typed: str) -> tuple[str, str]:
    url = typed.rstrip("/").removesuffix("/chat/completions")
    if not re.match(r"https?://[^/\s]", url):
        raise Stop("It has to begin with http:// or https://")
    code, _ = models_at(url, timeout=10)
    if code == 404 and not url.endswith("/v1") and models_at(f"{url}/v1", timeout=10)[0] not in (0, 404):
        return f"{url}/v1", ""
    return url, {0: f"Nobody answers at {url}.", 404: f"Something answers at {url}, but it does not know any models."}.get(code, "")


class Setup:
    names = tuple(SERVERS)
    hint = "--brain openai-compatible --url http://127.0.0.1:11434/v1 --model ..."

    def offers(self) -> list[Offer]:
        local = {name: models for name, url in SERVERS.items() if (models := models_at(url)[1])}
        return [*(Offer(name, f"{name} on this computer", f"{', '.join(models[:3])}, {tr(ONLY)}", LOCAL, ready=True) for name, models in local.items()),
                Offer("openai-compatible", "OpenAI, OpenRouter, Mistral or another address", ONLY, ELSEWHERE)]

    def questions(self, ask, options, now, name: str) -> dict:
        before = now.str("openai_compatible.url")
        url = SERVERS.get(name) or ask.text("Address of the interface", before or OPENAI, about_address, options.url)
        out, models = {"brain": "openai-compatible", "openai_compatible.url": url}, models_at(SERVERS[name])[1] if name in SERVERS else []

        def about_key(key: str) -> tuple[str, str]:
            code, models[:] = models_at(url, key, 10)
            if code in (401, 403) and not key:
                raise Stop("It wants a key" + (", in the environment: KISTE_OPENAI_COMPATIBLE_KEY=..." if ask.yes else ""))
            return key, "The address does not accept this key." if code in (401, 403) else ""

        def about_model(model: str) -> tuple[str, str]:
            if not model:
                raise Stop("A model is needed" + (": --model ..." if ask.yes else ""))
            if not models or model in models or f"{model}:latest" in models:
                return model, ""
            near = difflib.get_close_matches(model, models, 3, 0.5)
            return model, f"The address does not know {model}, but {', '.join(near)}." if near else f"The address does not know {model}."

        if name not in SERVERS:   # a key never goes to another address than the one it was typed in for
            key = now.str("openai_compatible.key") if ask.yes or before in ("", url) else ""
            key = key or (os.environ.get("OPENAI_API_KEY", "") if "://api.openai.com/" in url else "")
            if not key or about_key(key)[1]:
                key = key if key and ask.yes else ask.secret("Key (stays in .env, is not shown)", about_key)
            if key:
                out["openai_compatible.key"] = key
        model = now.str("openai_compatible.model")
        if not (options.model or model) and len(models) == 1:
            model = models[0]
        elif not options.model and 1 < len(models) <= 12:
            model = ask.choice("Which model?", [(m, m) for m in models], model or models[0])
        else:
            model = ask.text("Which model?", model, about_model, options.model)
        return {**out, "openai_compatible.model": model}

    def prepare(self, ask, now) -> dict:
        return {}

    def check(self, settings) -> str:
        url, model = settings.str("openai_compatible.url", OPENAI), settings.str("openai_compatible.model")
        _, models = models_at(url, settings.str("openai_compatible.key"), 10)
        if not models:
            raise Stop(f"{url} does not list any models. Does it run, is the key right (KISTE_OPENAI_COMPATIBLE_KEY in .env)?")
        if model not in models and f"{model}:latest" not in models:
            raise Stop(f"there is no model {model!r}, but for example {', '.join(models[:5])}")
        return f"{model} at {url}"

    def resume(self, settings, session: str) -> None:
        return None


SETUP = Setup()
