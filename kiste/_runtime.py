"""Windows only, loaded before everything else.

Speech recognition and voices need libraries of Microsoft that a new computer does not have. Installing them for everybody would need an
administrator, so they come as a package, and whoever is loaded first is found by the others.

And a file cannot be replaced there while somebody reads it, nor read at the moment when it is replaced: try again instead of losing it.
"""
import ctypes
import sys
import time
from pathlib import Path

for _name in ("vcruntime140", "vcruntime140_1", "msvcp140", "msvcp140_1"):
    if (_file := Path(sys.prefix, "Scripts", f"{_name}.dll")).exists():
        ctypes.WinDLL(str(_file))

_replace, _open = Path.replace, Path.open


def _patient(what, busy):
    end = time.monotonic() + 3
    while True:
        try:
            return what()
        except PermissionError:
            if time.monotonic() > end or not busy():   # it is not only for a moment
                raise
            time.sleep(0.005)


def _replace_patiently(self, target):
    return _patient(lambda: _replace(self, target), lambda: not Path(target).is_dir())


def _open_patiently(self, *args, **more):
    return _patient(lambda: _open(self, *args, **more), self.is_file)


Path.replace, Path.open = _replace_patiently, _open_patiently
