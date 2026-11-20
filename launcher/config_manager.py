"""Gerenciador de configurações INI para o Launcher do CerezaPC."""
import configparser
import shutil
from pathlib import Path


class ConfigManager:
    """Gerencia leitura e escrita dos arquivos INI de gráficos e controles."""

    def __init__(self, root_dir: Path):
        self.root_dir = root_dir
        self.config_dir = self.root_dir / "config"
        self.graphics_file = self.config_dir / "graphics.ini"
        self.controllers_file = self.config_dir / "controllers.ini"
        self._ensure_files()

    def _ensure_files(self):
        """Garante que os arquivos existam a partir dos exemplos."""
        self.config_dir.mkdir(parents=True, exist_ok=True)
        gfx_ex = self.config_dir / "graphics.ini.example"
        ctrl_ex = self.config_dir / "controllers.ini.example"

        if not self.graphics_file.exists() and gfx_ex.exists():
            shutil.copy2(gfx_ex, self.graphics_file)
        if not self.controllers_file.exists() and ctrl_ex.exists():
            shutil.copy2(ctrl_ex, self.controllers_file)

    def load_graphics(self) -> dict:
        """Carrega configurações gráficas com fallbacks seguros."""
        config = configparser.ConfigParser()
        defaults = {
            "window_mode": "borderless",
            "vsync": "true",
            "target_fps": "60",
            "resolution_scale": "1.0",
            "vram_profile": "auto",
            "anisotropic_filtering": "16",
        }
        if self.graphics_file.exists():
            config.read(self.graphics_file, encoding="utf-8")
            if "display" in config:
                defaults["window_mode"] = config["display"].get("window_mode", defaults["window_mode"])
                defaults["vsync"] = config["display"].get("vsync", defaults["vsync"])
                defaults["target_fps"] = config["display"].get("target_fps", defaults["target_fps"])
            if "rendering" in config:
                defaults["resolution_scale"] = config["rendering"].get("resolution_scale", defaults["resolution_scale"])
                defaults["vram_profile"] = config["rendering"].get("vram_profile", defaults["vram_profile"])
                defaults["anisotropic_filtering"] = config["rendering"].get(
                    "anisotropic_filtering", defaults["anisotropic_filtering"]
                )
        return defaults

    def save_graphics(self, settings: dict):
        """Grava configurações gráficas atualizadas."""
        config = configparser.ConfigParser()
        config["display"] = {
            "window_mode": str(settings.get("window_mode", "borderless")),
            "vsync": str(settings.get("vsync", "true")).lower(),
            "target_fps": str(settings.get("target_fps", "60")),
        }
        config["rendering"] = {
            "resolution_scale": str(settings.get("resolution_scale", "1.0")),
            "vram_profile": str(settings.get("vram_profile", "auto")),
            "anisotropic_filtering": str(settings.get("anisotropic_filtering", "16")),
        }
        with open(self.graphics_file, "w", encoding="utf-8") as f:
            config.write(f)

    def load_controllers(self) -> dict:
        """Carrega configurações de controles."""
        config = configparser.ConfigParser()
        defaults = {
            "gamepad_enabled": "true",
            "kbm_enabled": "true",
            "cereza_up": "W",
            "cereza_left": "A",
            "cereza_down": "S",
            "cereza_right": "D",
            "cheshire_up": "I",
            "cheshire_left": "J",
            "cheshire_down": "K",
            "cheshire_right": "L",
        }
        if self.controllers_file.exists():
            config.read(self.controllers_file, encoding="utf-8")
            if "gamepad" in config:
                defaults["gamepad_enabled"] = config["gamepad"].get("enabled", "true")
            if "keyboard_mouse" in config:
                defaults["kbm_enabled"] = config["keyboard_mouse"].get("enabled", "true")
                for key in ["cereza_up", "cereza_left", "cereza_down", "cereza_right",
                            "cheshire_up", "cheshire_left", "cheshire_down", "cheshire_right"]:
                    defaults[key] = config["keyboard_mouse"].get(key, defaults[key])
        return defaults

    def save_controllers(self, settings: dict):
        """Grava configurações de controle."""
        config = configparser.ConfigParser()
        config["gamepad"] = {
            "enabled": str(settings.get("gamepad_enabled", "true")).lower()
        }
        config["keyboard_mouse"] = {
            "enabled": str(settings.get("kbm_enabled", "true")).lower(),
            "cereza_up": str(settings.get("cereza_up", "W")),
            "cereza_left": str(settings.get("cereza_left", "A")),
            "cereza_down": str(settings.get("cereza_down", "S")),
            "cereza_right": str(settings.get("cereza_right", "D")),
            "cheshire_up": str(settings.get("cheshire_up", "I")),
            "cheshire_left": str(settings.get("cheshire_left", "J")),
            "cheshire_down": str(settings.get("cheshire_down", "K")),
            "cheshire_right": str(settings.get("cheshire_right", "L")),
        }
        with open(self.controllers_file, "w", encoding="utf-8") as f:
            config.write(f)
