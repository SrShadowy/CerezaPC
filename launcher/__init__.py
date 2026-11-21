"""Pacote do Launcher CerezaPC."""
from pathlib import Path
import sys

_LAUNCHER_DIR = str(Path(__file__).resolve().parent)
if _LAUNCHER_DIR not in sys.path:
    sys.path.insert(0, _LAUNCHER_DIR)
