"""Páginas do launcher, uma por arquivo."""
from .controls import ControlsTab
from .dev import DevTab
from .diary import LogsTab
from .game_log import GameLogTab
from .graphics import GraphicsTab
from .infos import InfosTab
from .launch import LaunchTab
from .play import PlayTab
from .tools import ToolsTab

__all__ = [
    "ControlsTab", "DevTab", "GameLogTab", "GraphicsTab", "InfosTab",
    "LaunchTab", "LogsTab", "PlayTab", "ToolsTab",
]
