"""Windows starts this at login, without a window, see kiste/windows.py."""
import os
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
os.chdir(ROOT)
sys.path[0] = str(ROOT)
from kiste.windows import keep  # noqa: E402

keep()
