"""Gerenciamento de configurações (gráficos e controles) para o CerezaPC."""
from dataclasses import dataclass, asdict
from pathlib import Path
import configparser
import shutil

from .logger import get_logger

log = get_logger("Config")


@dataclass
class GraphicsConfig:
    """Configurações gráficas e do backend Vulkan 1.3."""
    window_mode: str = "borderless"
    vsync: bool = True
    target_fps: str = "60"
    resolution_scale: str = "1.0"
    vram_profile: str = "auto"
    anisotropic_filtering: str = "16"

    @classmethod
    def from_dict(cls, data: dict) -> "GraphicsConfig":
        vsync_val = data.get("vsync", "true")
        if isinstance(vsync_val, str):
            vsync_bool = vsync_val.strip().lower() in ("true", "1", "yes", "on", "clock", "display", "auto")
        else:
            vsync_bool = bool(vsync_val)

        return cls(
            window_mode=str(data.get("window", data.get("window_mode", "borderless"))),
            vsync=vsync_bool,
            target_fps=str(data.get("frame_rate", data.get("target_fps", "60"))),
            resolution_scale=str(data.get("resolution_scale", "1.0")),
            vram_profile=str(data.get("profile", data.get("vram_profile", "auto"))),
            anisotropic_filtering=str(data.get("anisotropic_filtering", "16")),
        )

    def to_dict(self) -> dict:
        d = asdict(self)
        d["vsync"] = "true" if self.vsync else "false"
        return d


@dataclass
class ControlsConfig:
    """Configurações de controles e mapeamento bimanual (SDL3 / Teclado)."""
    gamepad_enabled: bool = True
    kbm_enabled: bool = True
    cereza_up: str = "W"
    cereza_left: str = "A"
    cereza_down: str = "S"
    cereza_right: str = "D"
    cereza_action: str = "Space"
    cereza_magic: str = "LeftShift"
    cheshire_up: str = "I"
    cheshire_left: str = "J"
    cheshire_down: str = "K"
    cheshire_right: str = "L"
    cheshire_attack: str = "LeftMouse"
    cheshire_transform: str = "RightMouse"

    @classmethod
    def from_dict(cls, data: dict) -> "ControlsConfig":
        def to_bool(v):
            if isinstance(v, str):
                return v.strip().lower() in ("true", "1", "yes", "on")
            return bool(v)

        return cls(
            gamepad_enabled=to_bool(data.get("gamepad_enabled", True)),
            kbm_enabled=to_bool(data.get("kbm_enabled", True)),
            cereza_up=str(data.get("cereza_up", "W")),
            cereza_left=str(data.get("cereza_left", "A")),
            cereza_down=str(data.get("cereza_down", "S")),
            cereza_right=str(data.get("cereza_right", "D")),
            cereza_action=str(data.get("cereza_action", "Space")),
            cereza_magic=str(data.get("cereza_magic", "LeftShift")),
            cheshire_up=str(data.get("cheshire_up", "I")),
            cheshire_left=str(data.get("cheshire_left", "J")),
            cheshire_down=str(data.get("cheshire_down", "K")),
            cheshire_right=str(data.get("cheshire_right", "L")),
            cheshire_attack=str(data.get("cheshire_attack", "LeftMouse")),
            cheshire_transform=str(data.get("cheshire_transform", "RightMouse")),
        )

    def to_dict(self) -> dict:
        d = asdict(self)
        d["gamepad_enabled"] = "true" if self.gamepad_enabled else "false"
        d["kbm_enabled"] = "true" if self.kbm_enabled else "false"
        return d


class ConfigManager:
    """Gerencia leitura e persistência das configurações dos subsistemas."""

    def __init__(self, root_dir: Path):
        self.root_dir = root_dir
        self.config_dir = self.root_dir / "config"
        self.graphics_file = self.config_dir / "graphics.ini"
        self.controllers_file = self.config_dir / "controllers.ini"
        self._ensure_files()

    def _ensure_files(self):
        """Garante que os arquivos existam criando a partir dos exemplos."""
        self.config_dir.mkdir(parents=True, exist_ok=True)
        gfx_ex = self.config_dir / "graphics.ini.example"
        ctrl_ex = self.config_dir / "controllers.ini.example"

        if not self.graphics_file.exists() and gfx_ex.exists():
            shutil.copy2(gfx_ex, self.graphics_file)
            log.info(f"Criado arquivo de gráficos inicial: {self.graphics_file}")
        if not self.controllers_file.exists() and ctrl_ex.exists():
            shutil.copy2(ctrl_ex, self.controllers_file)
            log.info(f"Criado arquivo de controles inicial: {self.controllers_file}")

    def load_graphics(self) -> GraphicsConfig:
        """Lê graphics.ini (suporta formato chave=valor plano e INI padrão)."""
        raw = GraphicsConfig().to_dict()
        if not self.graphics_file.exists():
            log.warning("graphics.ini não encontrado. Usando perfil padrão.")
            return GraphicsConfig.from_dict(raw)

        text = self.graphics_file.read_text(encoding="utf-8", errors="replace")
        for line in text.splitlines():
            line = line.strip()
            if not line or line.startswith((";", "#")):
                continue
            if "=" in line:
                k, v = line.split("=", 1)
                k = k.strip().lower()
                v = v.split(";")[0].split("#")[0].strip()
                raw[k] = v

        cfg = GraphicsConfig.from_dict(raw)
        log.debug(f"Configurações gráficas carregadas: res={cfg.resolution_scale}, vram={cfg.vram_profile}, fps={cfg.target_fps}")
        return cfg

    def save_graphics(self, config: GraphicsConfig) -> None:
        """Salva configurações preservando estrutura e comentários do motor."""
        log.info(f"Salvando configurações gráficas: Modo={config.window_mode}, Res={config.resolution_scale}, V-Sync={config.vsync}, VRAM={config.vram_profile}")
        key_map = {
            "window": config.window_mode,
            "window_mode": config.window_mode,
            "vsync": "clock" if config.vsync else "off",
            "resolution_scale": config.resolution_scale,
            "frame_rate": config.target_fps,
            "target_fps": config.target_fps,
            "profile": "low" if config.vram_profile == "low_vram" else config.vram_profile,
            "vram_profile": config.vram_profile,
        }

        if self.graphics_file.exists():
            lines = self.graphics_file.read_text(encoding="utf-8").splitlines()
            updated_lines = []
            found_keys = set()

            for line in lines:
                sline = line.strip()
                if not sline.startswith((";", "#")) and "=" in sline:
                    k, _ = sline.split("=", 1)
                    k_clean = k.strip().lower()
                    if k_clean in key_map:
                        updated_lines.append(f"{k_clean} = {key_map[k_clean]}")
                        found_keys.add(k_clean)
                        continue
                updated_lines.append(line)

            for target_k in ["window", "resolution_scale", "vsync"]:
                if target_k not in found_keys and target_k in key_map:
                    updated_lines.append(f"{target_k} = {key_map[target_k]}")

            self.graphics_file.write_text("\n".join(updated_lines) + "\n", encoding="utf-8")
        else:
            content = (
                f"window = {config.window_mode}\n"
                f"resolution_scale = {config.resolution_scale}\n"
                f"vsync = {'clock' if config.vsync else 'off'}\n"
                f"frame_rate = {config.target_fps}\n"
                f"profile = {key_map['profile']}\n"
            )
            self.graphics_file.write_text(content, encoding="utf-8")
        log.debug(f"Arquivo graphics.ini atualizado com sucesso em {self.graphics_file}")

    def load_controllers(self) -> ControlsConfig:
        """Lê controllers.ini e retorna instância de ControlsConfig."""
        raw = ControlsConfig().to_dict()
        if self.controllers_file.exists():
            parser = configparser.ConfigParser()
            parser.read(self.controllers_file, encoding="utf-8")
            if "gamepad" in parser:
                raw["gamepad_enabled"] = parser["gamepad"].get("enabled", raw["gamepad_enabled"])
            if "keyboard_mouse" in parser:
                kbm = parser["keyboard_mouse"]
                raw["kbm_enabled"] = kbm.get("enabled", raw["kbm_enabled"])
                for key in [
                    "cereza_up", "cereza_left", "cereza_down", "cereza_right",
                    "cereza_action", "cereza_magic",
                    "cheshire_up", "cheshire_left", "cheshire_down", "cheshire_right",
                    "cheshire_attack", "cheshire_transform"
                ]:
                    if key in kbm:
                        raw[key] = kbm.get(key, raw[key])
        cfg = ControlsConfig.from_dict(raw)
        log.debug(f"Configurações de controles carregadas: Gamepad={cfg.gamepad_enabled}, KBM={cfg.kbm_enabled}")
        return cfg

    def save_controllers(self, config: ControlsConfig) -> None:
        """Salva a estrutura ControlsConfig no formato INI."""
        log.info(f"Salvando controles: Gamepad={config.gamepad_enabled}, Teclado={config.kbm_enabled}")
        parser = configparser.ConfigParser()
        parser["gamepad"] = {
            "enabled": "true" if config.gamepad_enabled else "false"
        }
        parser["keyboard_mouse"] = {
            "enabled": "true" if config.kbm_enabled else "false",
            "cereza_up": config.cereza_up,
            "cereza_left": config.cereza_left,
            "cereza_down": config.cereza_down,
            "cereza_right": config.cereza_right,
            "cereza_action": config.cereza_action,
            "cereza_magic": config.cereza_magic,
            "cheshire_up": config.cheshire_up,
            "cheshire_left": config.cheshire_left,
            "cheshire_down": config.cheshire_down,
            "cheshire_right": config.cheshire_right,
            "cheshire_attack": config.cheshire_attack,
            "cheshire_transform": config.cheshire_transform,
        }
        with open(self.controllers_file, "w", encoding="utf-8") as f:
            parser.write(f)
        log.debug(f"Arquivo controllers.ini atualizado com sucesso em {self.controllers_file}")
