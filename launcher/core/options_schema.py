"""Opções que o jogo tem de verdade hoje, na mesma ordem e com os mesmos valores do menu F1 (src/runtime/pcmenu.c).

Esta lista é a fonte do launcher: a aba Gráficos é montada a partir dela. Uma opção que o motor (cvk) ainda não tem
(FSR 3, DLSS, geração de quadros, HDR, film grain) fica de fora; entra aqui e em `k_tabs` do pcmenu.c quando existir.
`tools/qa/options_sync.py` compara as duas listas (chaves, páginas e valores) e falha se divergirem.
"""
from dataclasses import dataclass
from typing import Dict, List, Tuple


@dataclass(frozen=True)
class Choice:
    value: str      # o texto gravado no graphics.ini
    label: str      # o texto mostrado no launcher (em inglês; passa por core.i18n.tr)


@dataclass(frozen=True)
class Option:
    key: str                    # chave do graphics.ini ('size' grava width e height)
    label: str
    page: str                   # display | graphics | input (as páginas do menu F1)
    choices: Tuple[Choice, ...]
    default: str
    help: str = ""


def _c(*pairs: Tuple[str, str]) -> Tuple[Choice, ...]:
    return tuple(Choice(v, l) for v, l in pairs)


PAGE_TITLES = {"display": "Display", "graphics": "Picture", "input": "Input"}

# Rótulos e dicas em inglês (os nomes do menu F1); a tradução fica em core/translations/pt_br_options.py.
OPTIONS: Tuple[Option, ...] = (
    # ---- Display
    Option("window", "Display mode", "display",
           _c(("windowed", "Windowed"), ("borderless", "Borderless"), ("fullscreen", "Fullscreen")), "windowed",
           "Borderless and fullscreen cover the monitor the window is on."),
    Option("size", "Window size", "display",
           _c(("1280x720", "1280 × 720"), ("1600x900", "1600 × 900"), ("1920x1080", "1920 × 1080"),
              ("2560x1440", "2560 × 1440"), ("3840x2160", "3840 × 2160")), "1280x720",
           "The window's size in windowed mode. The game is drawn at the internal resolution and shown at this size."),
    Option("vsync", "Vertical sync", "display",
           _c(("auto", "Auto"), ("display", "Display rate"), ("clock", "Internal clock"), ("off", "Off"),
              ("on", "On (FIFO)"), ("mailbox", "Mailbox")), "auto",
           "Auto: locked to a 60 / 120 / 240 Hz display, else the internal 60 Hz clock."),
    Option("fps", "Frame rate", "display",
           _c(("30", "30 fps (original)"), ("60", "60 fps"), ("90", "90 fps"), ("120", "120 fps")), "30",
           "30: the game as made, as on the console (some scenes and loading screens update at 15 fps in the original too). "
           "60: smooth, by real time. 90 and 120 are experimental and apply at the next start. Sets cutscene_fps and frame_rate together."),
    Option("aspect", "Picture fit", "display", _c(("keep", "Keep shape"), ("stretch", "Stretch")), "keep",
           "Keep shape: black bars on a window of another shape. Stretch: fills the window."),
    Option("aspect_ratio", "Aspect ratio", "display", _c(("16:9", "Fixed 16:9"), ("auto", "Unlocked (window shape)")), "16:9",
           "Unlocked shows more at the sides (or above and below). Applies at the next start."),
    Option("hud_area", "HUD layout", "display", _c(("screen", "Full Screen"), ("16:9", "Centered")), "screen",
           "With an aspect ratio wider than 16:9: the HUD at the screen's edges or in a 16:9 area in the middle."),
    # ---- Graphics
    Option("resolution_scale", "Internal resolution", "graphics",
           _c(("0.4", "360p"), ("0.5", "450p"), ("0.6", "540p"), ("0.75", "675p"), ("0.8", "720p"), ("1.0", "900p (original)"),
              ("1.2", "1080p"), ("1.6", "1440p"), ("2.0", "1800p"), ("2.4", "2160p"), ("3.0", "2700p")), "1.0",
           "The size the game renders at. Applies at the next start."),
    Option("scaling_filter", "Scaling filter", "graphics",
           _c(("bilinear", "Bilinear"), ("nearest", "Nearest"), ("bicubic", "Bicubic"), ("zero_tangent", "Zero tangent"),
              ("bspline", "B-spline"), ("mitchell", "Mitchell"), ("gaussian", "Gaussian"), ("lanczos", "Lanczos"),
              ("area", "Area"), ("fsr1", "FSR 1")), "bilinear",
           "How the game's picture is scaled to the window. FSR 1 uses EASU and RCAS sharpening."),
    Option("sharpness", "Sharpness", "graphics",
           _c(("0", "Off"), ("20", "20 %"), ("40", "40 %"), ("60", "60 %"), ("80", "80 %"), ("100", "100 %")), "0",
           "AMD's RCAS sharpening, when the scaling filter is FSR 1."),
    Option("antialiasing", "Anti-aliasing", "graphics", _c(("off", "Off"), ("fxaa", "FXAA"), ("smaa", "SMAA 1x")), "off",
           "Smooths jagged edges at the game's resolution, before scaling. FXAA is light; SMAA is sharper."),
    Option("frame_generation", "Frame generation", "graphics", _c(("off", "Off"), ("on", "On")), "off",
           "Experimental: a generated picture between two frames. Frame rate 30: 60 on screen. Frame rate 60: 120 on screen, from the next start, smooth on a 120 Hz display or with adaptive sync. Needs Vertical sync On or Display. Adds about half a frame of delay."),
    Option("info_overlay", "Info overlay", "graphics", _c(("off", "Off"), ("fps", "FPS only"), ("full", "Full")), "off",
           "A box over the game: the frame rate, or also the frame time, resolution, filter and anti-aliasing in use, frame generation, sync and GPU."),
    Option("model_lod", "Model detail", "graphics", _c(("game", "Game"), ("highest", "Highest")), "game",
           "Highest: models keep their finest detail at any distance."),
    # ---- Input (o menu F1 tem estas duas; swap_confirm e o rebind por personagem não fazem nada neste jogo)
    Option("layout", "Face buttons", "input",
           _c(("auto", "Auto"), ("positional", "Position (as on Switch)"), ("labels", "Printed letter")), "auto",
           "Position: the right button acts as A. Printed letter: the button marked A (Cross on PlayStation)."),
    Option("button_prompts", "Button prompts", "input",
           _c(("auto", "Auto (follows the device in use)"), ("playstation", "PlayStation"), ("xbox", "Xbox"),
              ("switch", "Switch"), ("keyboard", "Keyboard and mouse")), "auto",
           "The button pictures the game shows. Auto: a PlayStation pad shows PlayStation, an Xbox pad Xbox, other pads Switch, "
           "the keyboard or mouse the keys you bound. Changes at once, even in the game."),
)

# Só do launcher: um perfil que fixa escala, filtro e sincronia para GPUs fracas (profile = low no graphics.ini).
PROFILE = Option("profile", "Profile", "graphics", _c(("custom", "Custom"), ("low", "Low power")), "custom",
                 "Low power fixes the resolution, vsync and filter for weak GPUs.")

# Chaves que versões antigas do launcher gravaram no fim do graphics.ini e que o jogo não lê.
LEGACY_KEYS = ("window_mode", "target_fps", "vram_profile")
# Chaves de recursos que o motor ainda não tem: se estiverem ligadas no arquivo, o launcher as desliga ao salvar.
UNSUPPORTED_OFF = {"upscaler": "off"}

BY_KEY: Dict[str, Option] = {o.key: o for o in OPTIONS}

# Aba Controles do launcher: [general] do controllers.ini (o que o jogo lê em nnpad_sdl.c). 'layout' é o mesmo do menu F1.
CONTROLLER_OPTIONS: Tuple[Option, ...] = (
    Option("input", "Input devices", "input",
           _c(("both", "Keyboard and controller"), ("keyboard", "Keyboard and mouse only"), ("controller", "Controller only")), "both",
           "Controller only ignores the keyboard and mouse; keyboard only ignores the controllers."),
    BY_KEY["layout"],
    BY_KEY["button_prompts"],
    Option("rumble", "Rumble", "input", _c(("on", "On"), ("off", "Off")), "on", "Controller rumble."),
    Option("deadzone", "Stick dead zone", "input",
           _c(("0.05", "5 %"), ("0.10", "10 % (default)"), ("0.15", "15 %"), ("0.20", "20 %"), ("0.25", "25 %")), "0.10",
           "How far the stick must move before it counts. Raise it if the character walks on its own."),
)

# Teclado e mouse: a seção [keyboard] do controllers.ini (o jogo relê o arquivo em até 1 s; as teclas valem ao iniciar).
MOUSE_OPTIONS: Tuple[Option, ...] = (
    Option("mouse_camera", "Mouse moves the camera", "input", _c(("on", "On"), ("off", "Off")), "on",
           "The mouse drives the right stick once you click into the game. Esc or Alt+Tab lets it go."),
    Option("mouse_sensitivity", "Mouse sensitivity", "input",
           _c(("0.5", "0.5×"), ("1.0", "1.0× (default)"), ("1.5", "1.5×"), ("2.0", "2.0×"), ("3.0", "3.0×")), "1.0",
           "1.0 is a full stick at 1200 counts a second."),
    Option("mouse_invert_y", "Invert mouse Y", "input", _c(("off", "Off"), ("on", "On")), "off",
           "On: mouse up moves the camera down."),
)


@dataclass(frozen=True)
class KeyBinding:
    key: str            # a chave do [keyboard] (um botão do Pro Controller ou um sentido do direcional)
    label: str
    default: str        # o que o jogo grava sem arquivo (src/runtime/nnpad_sdl.c, g_default_ini)


# Teclas: uma ou duas por botão, separadas por vírgula (ex.: MOUSE2, ENTER). Nomes: letras, LEFT, SPACE, LSHIFT, MOUSE1..MOUSE5, F1..F12, none.
KEY_BINDINGS: Tuple[KeyBinding, ...] = (
    KeyBinding("LSTICK_UP", "Move up", "W"),
    KeyBinding("LSTICK_LEFT", "Move left", "A"),
    KeyBinding("LSTICK_DOWN", "Move down", "S"),
    KeyBinding("LSTICK_RIGHT", "Move right", "D"),
    KeyBinding("WALK", "Walk (held)", "LCTRL"),
    KeyBinding("RSTICK_UP", "Camera up", "I"),
    KeyBinding("RSTICK_LEFT", "Camera left", "J"),
    KeyBinding("RSTICK_DOWN", "Camera down", "K"),
    KeyBinding("RSTICK_RIGHT", "Camera right", "L"),
    KeyBinding("X", "Punch (X)", "MOUSE1"),
    KeyBinding("A", "Kick, confirm (A)", "MOUSE2, ENTER"),
    KeyBinding("B", "Dodge, back (B)", "SPACE, BACKSPACE"),
    KeyBinding("Y", "Action (Y)", "E"),
    KeyBinding("ZR", "ZR", "LSHIFT"),
    KeyBinding("ZL", "ZL", "Q, MOUSE4"),
    KeyBinding("L", "L", "R"),
    KeyBinding("R", "R", "F"),
    KeyBinding("STICK_L", "Left stick click", "C"),
    KeyBinding("STICK_R", "Right stick click", "MOUSE3, V"),
    KeyBinding("PLUS", "Pause (PLUS)", "ESC"),
    KeyBinding("MINUS", "MINUS", "TAB"),
    KeyBinding("UP", "D-pad up", "UP, 2"),
    KeyBinding("LEFT", "D-pad left", "LEFT, 1"),
    KeyBinding("DOWN", "D-pad down", "DOWN, T"),
    KeyBinding("RIGHT", "D-pad right", "RIGHT, 3"),
)


def launcher_options(page: str) -> List[Option]:
    """As opções de uma página que o launcher edita (a página de controles tem aba própria)."""
    return [o for o in OPTIONS if o.page == page]
