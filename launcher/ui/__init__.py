"""Módulo de interface gráfica (Design, Tema e Componentes) do CerezaPC."""
from .theme import get_application_stylesheet, THEME_COLORS
from .window import MainWindow

__all__ = ["get_application_stylesheet", "THEME_COLORS", "MainWindow"]
