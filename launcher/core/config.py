"""Gerenciamento de configurações (gráficos e controles) para o CerezaPC."""
from dataclasses import dataclass, field
from pathlib import Path
import shutil
from typing import Dict, List, Optional

from .logger import get_logger
from .options_schema import BY_KEY, CONTROLLER_OPTIONS, KEY_BINDINGS, LEGACY_KEYS, MOUSE_OPTIONS, OPTIONS, PROFILE, UNSUPPORTED_OFF, launcher_options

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
    """Valores por chave do [general] do controllers.ini (core/options_schema.py, CONTROLLER_OPTIONS)."""
    values: Dict[str, str] = field(default_factory=dict)
    keyboard: Dict[str, str] = field(default_factory=dict)     # o [keyboard]: teclas e opções do mouse

    def get(self, key: str) -> str:
        opt = next((o for o in CONTROLLER_OPTIONS if o.key == key), None)
        return self.values.get(key, opt.default if opt else "")

    @staticmethod
    def default_keyboard(key: str) -> str:
        default = next((b.default for b in KEY_BINDINGS if b.key == key), None)
        return default if default is not None else next((o.default for o in MOUSE_OPTIONS if o.key == key), "")

    def get_keyboard(self, key: str) -> str:
        return self.keyboard.get(key, self.default_keyboard(key))


def general_value(lines: List[str], key: str, section_name: str = "general") -> Optional[str]:
    """O valor de `key` na seção [general] (ou em `section_name`); None se não estiver."""
    section = ""
    for line in lines:
        text = line.strip()
        if text.startswith("["):
            section = text.strip("[]").strip().lower()
        elif section == section_name and "=" in text and not text.startswith((";", "#")):
            k, v = text.split("=", 1)
            if k.strip().lower() == key.lower():
                return v.split(";")[0].split("#")[0].strip()
    return None


def set_general_value(lines: List[str], key: str, value: str, section_name: str = "general") -> List[str]:
    """Troca `key = value` na seção [general] (ou em `section_name`; a acrescenta ali), sem tocar em mais nada do arquivo."""
    out, section, last_general, done = [], "", -1, False
    for line in lines:
        text = line.strip()
        if text.startswith("["):
            section = text.strip("[]").strip().lower()
        if section == section_name:
            if text:
                last_general = len(out)                  # a última linha com conteúdo da seção
            if not done and "=" in text and not text.startswith((";", "#")) and text.split("=", 1)[0].strip().lower() == key.lower():
                line, done = f"{key} = {value}", True
        out.append(line)
    if done:
        return out
    if last_general >= 0:                               # a seção existe: a chave entra depois da última linha dela
        out.insert(last_general + 1, f"{key} = {value}")
    else:
        out += ["", f"[{section_name}]", f"{key} = {value}"]
    return out


FRAME_RATE_MAX = 240                                # o mesmo teto do jogo (gfx_options.c, frame_rate)


def fps_from_keys(cutscene_fps: str, frame_rate: str) -> str:
    """The Frame rate option from its two keys: cutscene_fps leaves the game's 30 fps mode, frame_rate goes above 60."""
    if cutscene_fps.strip() != "60":
        return "30"                                 # frame_rate does nothing in the 30 fps mode (measured: 30 fps with frame_rate = 120)
    try:
        fr = int(float(frame_rate))
    except ValueError:
        fr = 60
    return str(min(fr, FRAME_RATE_MAX)) if fr > 60 else "60"   # 90, 120 ou um valor personalizado (Custom), como está


def keys_from_fps(fps: str) -> Dict[str, str]:
    """The two keys of the file for a Frame rate value (frame_rate alone does nothing in the 30 fps mode)."""
    if fps == "30":
        return {"cutscene_fps": "30", "frame_rate": "60"}
    try:
        fr = max(60, min(int(float(fps)), FRAME_RATE_MAX))
    except ValueError:
        fr = 60
    return {"cutscene_fps": "60", "frame_rate": str(fr)}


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

        if not self.graphics_file.exists() and gfx_ex.exists():
            shutil.copy2(gfx_ex, self.graphics_file)
            log.info(f"Criado arquivo de gráficos inicial: {self.graphics_file}")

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
            elif opt.key == "fps":
                text = fps_from_keys(raw.get("cutscene_fps", "30"), raw.get("frame_rate", "60"))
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
            elif opt.key == "fps":
                updates.update(keys_from_fps(value))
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

    def _read_controllers(self):
        """(linhas, quebra de linha) do controllers.ini; sem arquivo, o jogo escreve o dele ao iniciar."""
        if not self.controllers_file.exists():
            return [], "\n"
        with open(self.controllers_file, encoding="utf-8", errors="replace", newline="") as fp:
            text = fp.read()
        return text.splitlines(), "\r\n" if "\r\n" in text else "\n"

    def load_controllers(self) -> ControlsConfig:
        """Lê as opções de controle do [general] do controllers.ini (o que falta fica no padrão do jogo)."""
        lines, _ = self._read_controllers()
        values: Dict[str, str] = {}
        for opt in CONTROLLER_OPTIONS:
            raw = general_value(lines, opt.key)
            values[opt.key] = self._normalize(raw if raw is not None else opt.default, opt.choices)
        keyboard: Dict[str, str] = {}
        for opt in MOUSE_OPTIONS:
            raw = general_value(lines, opt.key, "keyboard")
            keyboard[opt.key] = self._normalize(raw if raw is not None else opt.default, opt.choices)
        for bind in KEY_BINDINGS:
            raw = general_value(lines, bind.key, "keyboard")
            keyboard[bind.key] = raw if raw is not None else bind.default
        log.debug(f"Configurações de controles carregadas de {self.controllers_file}")
        return ControlsConfig(values, keyboard)

    def save_controllers(self, config: ControlsConfig) -> None:
        """Grava as opções no [general] do controllers.ini, preservando comentários, outras seções e a quebra de linha."""
        log.info("Salvando controles: " + ", ".join(f"{k}={config.get(k)}" for k in (o.key for o in CONTROLLER_OPTIONS)))
        lines, eol = self._read_controllers()
        for opt in CONTROLLER_OPTIONS:
            lines = set_general_value(lines, opt.key, config.get(opt.key))
        for key in [o.key for o in MOUSE_OPTIONS] + [b.key for b in KEY_BINDINGS]:
            value = config.get_keyboard(key).strip() or "none"        # campo vazio = sem tecla
            current = general_value(lines, key, "keyboard")
            if value != (current if current is not None else config.default_keyboard(key)):   # só o que mudou: o resto fica como está
                lines = set_general_value(lines, key, value, "keyboard")
        self.config_dir.mkdir(parents=True, exist_ok=True)
        with open(self.controllers_file, "w", encoding="utf-8", newline="") as fp:
            fp.write(eol.join(lines) + eol)
        log.debug(f"Arquivo controllers.ini atualizado com sucesso em {self.controllers_file}")
