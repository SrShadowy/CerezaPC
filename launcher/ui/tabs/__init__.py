"""Páginas do launcher, uma por arquivo."""
from .controls import ControlsTab
from .diary import LogsTab
from .game_log import GameLogTab
from .graphics import GraphicsTab
from .launch import LaunchTab
from .play import PlayTab
from .tools import ToolsTab

__all__ = ["ControlsTab", "GameLogTab", "GraphicsTab", "LaunchTab", "LogsTab", "PlayTab", "ToolsTab"]
