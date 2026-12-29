"""Kiste: press a key, speak, and an agent of your choice answers aloud. Start reading at contracts.py."""
import os

if os.name == "nt":
    from . import _runtime  # noqa: F401
