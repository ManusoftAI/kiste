"""Texts of this app: one file for each language, a class with the same names. A language that is missing here gets English."""
from . import de, en


def of(language: str) -> type[en.Texts]:
    return {"de": de}.get(language, en).Texts
