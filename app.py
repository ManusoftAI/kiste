"""Entry point: `uvicorn app:app`. Everything else is in kiste/, start reading at kiste/contracts.py."""
import logging

from kiste.api import create_app
from kiste.server import Server
from kiste.settings import Settings

logging.basicConfig(level=logging.INFO, format="%(asctime)s %(levelname)s %(message)s")
app = create_app(Server(Settings.from_environment()))
