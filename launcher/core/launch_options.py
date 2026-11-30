"""Opções de lançamento (MangoHud, GameMode, Gamescope, variáveis de ambiente) e montagem do comando."""
from dataclasses import dataclass
from pathlib import Path
import configparser
import shlex
import shutil
from typing import Dict, List, Tuple

from .i18n import DEFAULT_LANGUAGE
from .logger import get_logger

log = get_logger("LaunchOptions")

# Predefinições do overlay: valor de MANGOHUD_CONFIG.
MANGOHUD_PRESETS = {
    "minimal": "fps_only",
    "default": "fps,frametime,frame_timing",
    "full": "fps,frametime,frame_timing,cpu_stats,cpu_temp,gpu_stats,gpu_temp,vram,ram,gpu_core_clock",
}

VIDEO_DRIVERS = ["auto", "wayland", "x11"]

_SECTION = "launch"
_UI_SECTION = "interface"       # idioma do launcher (core/i18n.py)


@dataclass
class LaunchOptions:
    """Escolhas do jogador para o modo como o jogo é iniciado."""
    mangohud: bool = False
    mangohud_preset: str = "default"
    gamemode: bool = False
    gamescope: bool = False
    gamescope_args: str = "-f"
    nvidia_offload: bool = False
    video_driver: str = "auto"
    prefix: str = ""          # ex.: taskset -c 0-7
    extra_env: str = ""       # uma variável CHAVE=VALOR por linha
    int_step: bool = False    # WT_INT_STEP: lógica a 60 Hz inteiro com frame_rate > 60 (src/hooks/hooks_timing.c)


def tool_available(name: str) -> bool:
    """True se o executável existe no PATH."""
    return shutil.which(name) is not None


def parse_env_lines(text: str) -> Dict[str, str]:
    """Converte linhas CHAVE=VALOR em dicionário; ignora vazias, comentários e linhas inválidas."""
    env: Dict[str, str] = {}
    for raw in text.splitlines():
        line = raw.strip()
        if not line or line.startswith("#") or "=" not in line:
            continue
        key, value = line.split("=", 1)
        key = key.strip()
        if key.isidentifier():
            env[key] = value.strip()
        else:
            log.warning(f"Variável de ambiente ignorada (nome inválido): {key!r}")
    return env


def build_launch(opts: LaunchOptions, game_cmd: List[str]) -> Tuple[List[str], Dict[str, str]]:
    """Devolve (comando completo, variáveis extras). Ferramentas ausentes são puladas com aviso."""
    env: Dict[str, str] = {}
    wrappers: List[str] = []

    if opts.prefix.strip():
        wrappers += shlex.split(opts.prefix)

    if opts.gamescope:
        if tool_available("gamescope"):
            wrappers += ["gamescope"] + shlex.split(opts.gamescope_args) + ["--"]
        else:
            log.warning("Gamescope solicitado mas não encontrado no PATH; ignorado.")

    if opts.gamemode:
        if tool_available("gamemoderun"):
            wrappers.append("gamemoderun")
        else:
            log.warning("GameMode solicitado mas 'gamemoderun' não encontrado; ignorado.")

    if opts.mangohud:
        if tool_available("mangohud"):
            wrappers.append("mangohud")
            env["MANGOHUD_CONFIG"] = MANGOHUD_PRESETS.get(opts.mangohud_preset, MANGOHUD_PRESETS["default"])
        else:
            log.warning("MangoHud solicitado mas não encontrado no PATH; ignorado.")

    if opts.nvidia_offload:
        env["__NV_PRIME_RENDER_OFFLOAD"] = "1"
        env["__GLX_VENDOR_LIBRARY_NAME"] = "nvidia"
        env["__VK_LAYER_NV_optimus"] = "NVIDIA_only"

    if opts.int_step:
        env["WT_INT_STEP"] = "1"

    if opts.video_driver in ("wayland", "x11"):
        env["SDL_VIDEODRIVER"] = opts.video_driver

    env.update(parse_env_lines(opts.extra_env))
    return wrappers + game_cmd, env


def _bool(value: str) -> bool:
    return value.strip().lower() in ("1", "true", "yes", "on")


def _read_ini(config_dir: Path) -> configparser.ConfigParser:
    """config/launcher.ini inteiro (vazio se o arquivo não existe)."""
    parser = configparser.ConfigParser(interpolation=None)
    path = config_dir / "launcher.ini"
    if path.exists():
        parser.read(path, encoding="utf-8")
    return parser


def _write_ini(config_dir: Path, parser: configparser.ConfigParser) -> None:
    config_dir.mkdir(parents=True, exist_ok=True)
    with open(config_dir / "launcher.ini", "w", encoding="utf-8") as fp:
        parser.write(fp)


def load_launch_options(config_dir: Path) -> LaunchOptions:
    """Lê config/launcher.ini; arquivo ausente devolve o padrão."""
    opts = LaunchOptions()
    path = config_dir / "launcher.ini"
    parser = _read_ini(config_dir)
    if _SECTION not in parser:
        return opts
    sec = parser[_SECTION]
    opts.mangohud = _bool(sec.get("mangohud", "false"))
    opts.mangohud_preset = sec.get("mangohud_preset", opts.mangohud_preset)
    opts.gamemode = _bool(sec.get("gamemode", "false"))
    opts.gamescope = _bool(sec.get("gamescope", "false"))
    opts.gamescope_args = sec.get("gamescope_args", opts.gamescope_args)
    opts.nvidia_offload = _bool(sec.get("nvidia_offload", "false"))
    opts.video_driver = sec.get("video_driver", opts.video_driver)
    opts.prefix = sec.get("prefix", "")
    opts.int_step = _bool(sec.get("int_step", "false"))
    # Linhas de env ficam numa só linha do .ini, separadas por '|'.
    opts.extra_env = sec.get("extra_env", "").replace("|", "\n")
    log.debug(f"Opções de lançamento carregadas de {path}")
    return opts


def save_launch_options(config_dir: Path, opts: LaunchOptions) -> None:
    """Grava a seção [launch] do config/launcher.ini (ignorado pelo git), mantendo as outras seções."""
    parser = _read_ini(config_dir)
    parser[_SECTION] = {
        "mangohud": str(opts.mangohud).lower(),
        "mangohud_preset": opts.mangohud_preset,
        "gamemode": str(opts.gamemode).lower(),
        "gamescope": str(opts.gamescope).lower(),
        "gamescope_args": opts.gamescope_args,
        "nvidia_offload": str(opts.nvidia_offload).lower(),
        "video_driver": opts.video_driver,
        "prefix": opts.prefix,
        "int_step": str(opts.int_step).lower(),
        "extra_env": "|".join(l.strip() for l in opts.extra_env.splitlines() if l.strip()),
    }
    _write_ini(config_dir, parser)
    log.info(f"Opções de lançamento salvas em {config_dir / 'launcher.ini'}")


def load_language(config_dir: Path) -> str:
    """O idioma da interface gravado em [interface] language do launcher.ini; sem nada, inglês."""
    return _read_ini(config_dir).get(_UI_SECTION, "language", fallback=DEFAULT_LANGUAGE).strip()


def save_language(config_dir: Path, code: str) -> None:
    """Grava o idioma da interface em [interface] language, mantendo as outras seções."""
    parser = _read_ini(config_dir)
    if _UI_SECTION not in parser:
        parser[_UI_SECTION] = {}
    parser[_UI_SECTION]["language"] = code
    _write_ini(config_dir, parser)
    log.info(f"Idioma da interface salvo: {code} ({config_dir / 'launcher.ini'})")
