"""Gerenciamento de configurações (gráficos e controles) para o CerezaPC."""
from dataclasses import dataclass, asdict, field
from pathlib import Path
import configparser
import shutil
from typing import Dict

from .logger import get_logger
from .options_schema import BY_KEY, LEGACY_KEYS, OPTIONS, PROFILE, UNSUPPORTED_OFF, launcher_options

log = get_logger("Config")


@dataclass
class GraphicsConfig:
    """Valores das opções gráficas por chave do esquema (core/options_schema.py); 'size' é 'LxA' e 'profile' é do launcher."""
    values: Dict[str, str] = field(default_factory=dict)

    def get(self, key: str) -> str:
        opt = BY_KEY.get(key) or (PROFILE if key == "profile" else None)
        return self.values.get(key, opt.default if opt else "")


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

    @staticmethod
    def _normalize(raw: str, choices) -> str:
        """O valor do arquivo como uma das opções (1 = 1.0); se nenhuma servir, o texto como está."""
        values = [c.value for c in choices]
        if raw in values:
            return raw
        try:
            for v in values:
                if abs(float(raw) - float(v)) < 1e-6:
                    return v
        except ValueError:
            pass
        return raw

    def _read_ini(self) -> Dict[str, str]:
        raw: Dict[str, str] = {}
        if not self.graphics_file.exists():
            return raw
        for line in self.graphics_file.read_text(encoding="utf-8", errors="replace").splitlines():
            line = line.strip()
            if not line or line.startswith((";", "#")) or "=" not in line:
                continue
            k, v = line.split("=", 1)
            raw[k.strip().lower()] = v.split(";")[0].split("#")[0].strip()
        return raw

    def load_graphics(self) -> GraphicsConfig:
        """Lê graphics.ini: o valor de cada opção do esquema (o que falta fica no padrão do jogo)."""
        if not self.graphics_file.exists():
            log.warning("graphics.ini não encontrado. Usando os padrões do jogo.")
        raw = self._read_ini()
        values: Dict[str, str] = {}
        for opt in list(OPTIONS) + [PROFILE]:
            if opt.key == "size":
                text = f"{raw['width']}x{raw['height']}" if "width" in raw and "height" in raw else opt.default
            else:
                text = raw.get(opt.key, opt.default)
            values[opt.key] = self._normalize(text, opt.choices)
            if opt.key == "profile" and values[opt.key] not in [c.value for c in opt.choices]:
                values[opt.key] = opt.default                 # o jogo só conhece 'low'; o resto vale como personalizado
        log.debug(f"Configurações gráficas carregadas de {self.graphics_file}")
        return GraphicsConfig(values)

    def save_graphics(self, config: GraphicsConfig) -> None:
        """Grava as opções do launcher no graphics.ini, preservando comentários e as outras chaves do jogo."""
        updates: Dict[str, str] = {}
        for opt in launcher_options("display") + launcher_options("graphics") + [PROFILE]:
            value = config.get(opt.key)
            if opt.key == "size" and "x" in value:
                updates["width"], updates["height"] = value.split("x", 1)
            else:
                updates[opt.key] = value
        log.info("Salvando configurações gráficas: " + ", ".join(f"{k}={v}" for k, v in updates.items()))

        lines = self.graphics_file.read_text(encoding="utf-8").splitlines() if self.graphics_file.exists() else []
        out, done = [], set()
        for line in lines:
            sline = line.strip()
            key = sline.split("=", 1)[0].strip().lower() if "=" in sline and not sline.startswith((";", "#")) else None
            if key in LEGACY_KEYS:
                continue                                        # lixo de versões antigas do launcher
            if key in updates:
                out.append(f"{key} = {updates[key]}")
                done.add(key)
            elif key in UNSUPPORTED_OFF and sline.split("=", 1)[1].split(";")[0].strip().lower() != UNSUPPORTED_OFF[key]:
                out.append(f"{key} = {UNSUPPORTED_OFF[key]}")   # o motor ainda não tem: desligado
            else:
                out.append(line)
        out += [f"{k} = {v}" for k, v in updates.items() if k not in done]
        self.graphics_file.write_text("\n".join(out) + "\n", encoding="utf-8")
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
