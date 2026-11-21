"""Módulo de compatibilidade: reexporta ConfigManager a partir de core.config."""
from core.config import ConfigManager, GraphicsConfig, ControlsConfig

__all__ = ["ConfigManager", "GraphicsConfig", "ControlsConfig"]
