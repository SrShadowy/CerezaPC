"""Leitura de controles via SDL3 (ctypes), sem dependências Python extras.

Emite nomes de botões lógicos (up/down/left/right/a/b/x/y/lb/rb/start/back). O analógico esquerdo
age como direcional, com repetição ao segurar. Sem libSDL3 ou sem controle, simplesmente não faz nada.
"""
import ctypes
import ctypes.util
import time
from typing import Dict, Optional

from PyQt6.QtCore import QObject, QTimer, pyqtSignal

from .logger import get_logger

log = get_logger("Gamepad")

SDL_INIT_GAMEPAD = 0x00002000

# Índices de SDL_GamepadButton (SDL3): posição física, não rótulo (SOUTH = botão de baixo).
_BUTTONS = {
    "a": 0, "b": 1, "x": 2, "y": 3, "back": 4, "start": 6,
    "lb": 9, "rb": 10, "up": 11, "down": 12, "left": 13, "right": 14,
}
_DIRECTIONS = ("up", "down", "left", "right")
_AXIS_LEFT_X, _AXIS_LEFT_Y, _AXIS_RIGHT_Y = 0, 1, 3
STICK_THRESHOLD = 0.55
SCROLL_DEADZONE = 0.2
REPEAT_FIRST_S = 0.35     # atraso até começar a repetir
REPEAT_NEXT_S = 0.11
POLL_MS = 16
RESCAN_S = 1.0            # procura de controles novos (hotplug)


def _load_sdl():
    """Carrega a libSDL3 e declara as assinaturas usadas; None se indisponível."""
    for name in ("libSDL3.so.0", "libSDL3.so", ctypes.util.find_library("SDL3")):
        if not name:
            continue
        try:
            lib = ctypes.CDLL(name)
        except OSError:
            continue
        c_void, c_int, c_u32 = ctypes.c_void_p, ctypes.c_int, ctypes.c_uint32
        lib.SDL_Init.argtypes, lib.SDL_Init.restype = [c_u32], ctypes.c_bool
        lib.SDL_SetHint.argtypes, lib.SDL_SetHint.restype = [ctypes.c_char_p, ctypes.c_char_p], ctypes.c_bool
        lib.SDL_GetGamepads.argtypes, lib.SDL_GetGamepads.restype = [ctypes.POINTER(c_int)], ctypes.POINTER(c_u32)
        lib.SDL_free.argtypes = [c_void]
        lib.SDL_OpenGamepad.argtypes, lib.SDL_OpenGamepad.restype = [c_u32], c_void
        lib.SDL_CloseGamepad.argtypes = [c_void]
        lib.SDL_GamepadConnected.argtypes, lib.SDL_GamepadConnected.restype = [c_void], ctypes.c_bool
        lib.SDL_GetGamepadName.argtypes, lib.SDL_GetGamepadName.restype = [c_void], ctypes.c_char_p
        lib.SDL_GetGamepadButton.argtypes, lib.SDL_GetGamepadButton.restype = [c_void, c_int], ctypes.c_bool
        lib.SDL_GetGamepadAxis.argtypes, lib.SDL_GetGamepadAxis.restype = [c_void, c_int], ctypes.c_int16
        return lib
    return None


class GamepadPoller(QObject):
    """Consulta o primeiro controle conectado a cada 16 ms (thread da interface)."""
    button = pyqtSignal(str)
    connected_changed = pyqtSignal(bool, str)   # conectado?, nome
    scrolled = pyqtSignal(float)                # analógico direito: -1 (cima) .. 1 (baixo), a cada ciclo

    def __init__(self, parent: Optional[QObject] = None):
        super().__init__(parent)
        self._sdl = None
        self._pad = None
        self._prev: Dict[str, bool] = {}
        self._repeat_at: Dict[str, float] = {}
        self._last_scan = 0.0

        sdl = _load_sdl()
        if sdl is None:
            log.warning("libSDL3 não encontrada: navegação por controle desativada.")
            return
        sdl.SDL_SetHint(b"SDL_JOYSTICK_ALLOW_BACKGROUND_EVENTS", b"1")
        if not sdl.SDL_Init(SDL_INIT_GAMEPAD):
            log.warning("SDL_Init(GAMEPAD) falhou: navegação por controle desativada.")
            return
        self._sdl = sdl
        log.info("Suporte a controle (SDL3) inicializado.")
        self._timer = QTimer(self)
        self._timer.timeout.connect(self._tick)
        self._timer.start(POLL_MS)

    @property
    def available(self) -> bool:
        return self._sdl is not None

    def close(self):
        """Fecha o controle aberto (chamado ao encerrar o launcher)."""
        if self._sdl is not None and self._pad:
            self._sdl.SDL_CloseGamepad(self._pad)
            self._pad = None

    def _scan(self):
        sdl = self._sdl
        if self._pad and not sdl.SDL_GamepadConnected(self._pad):
            sdl.SDL_CloseGamepad(self._pad)
            self._pad = None
            self._prev.clear()
            log.info("Controle desconectado.")
            self.connected_changed.emit(False, "")
        if self._pad:
            return
        count = ctypes.c_int(0)
        ids = sdl.SDL_GetGamepads(ctypes.byref(count))
        if not ids:
            return
        try:
            first = ids[0] if count.value > 0 else None
        finally:
            sdl.SDL_free(ids)
        if first is None:
            return
        pad = sdl.SDL_OpenGamepad(first)
        if pad:
            self._pad = pad
            name = (sdl.SDL_GetGamepadName(pad) or b"controle").decode("utf-8", "replace")
            log.info(f"Controle conectado: {name}")
            self.connected_changed.emit(True, name)

    def _tick(self):
        sdl = self._sdl
        sdl.SDL_PumpEvents()
        now = time.monotonic()
        if now - self._last_scan >= RESCAN_S:
            self._last_scan = now
            self._scan()
        if not self._pad:
            return
        state = {name: bool(sdl.SDL_GetGamepadButton(self._pad, idx)) for name, idx in _BUTTONS.items()}
        x = sdl.SDL_GetGamepadAxis(self._pad, _AXIS_LEFT_X) / 32767.0
        y = sdl.SDL_GetGamepadAxis(self._pad, _AXIS_LEFT_Y) / 32767.0
        state["left"] |= x < -STICK_THRESHOLD
        state["right"] |= x > STICK_THRESHOLD
        state["up"] |= y < -STICK_THRESHOLD
        state["down"] |= y > STICK_THRESHOLD
        for name, pressed in state.items():
            if not pressed:
                continue
            if not self._prev.get(name, False):
                self._repeat_at[name] = now + REPEAT_FIRST_S
                self.button.emit(name)
            elif name in _DIRECTIONS and now >= self._repeat_at.get(name, now):
                self._repeat_at[name] = now + REPEAT_NEXT_S
                self.button.emit(name)
        self._prev = state
        ry = sdl.SDL_GetGamepadAxis(self._pad, _AXIS_RIGHT_Y) / 32767.0
        if abs(ry) > SCROLL_DEADZONE:
            self.scrolled.emit(ry)
