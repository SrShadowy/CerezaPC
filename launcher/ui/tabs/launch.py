"""Aba 'Preparativos': MangoHud, GameMode, Gamescope e variáveis de ambiente do lançamento."""
from PyQt6.QtCore import pyqtSignal
from PyQt6.QtWidgets import (
    QWidget, QVBoxLayout, QHBoxLayout, QGridLayout, QPushButton, QLabel,
    QComboBox, QCheckBox, QLineEdit, QGroupBox, QPlainTextEdit
)

from core.launch_options import (
    LaunchOptions, MANGOHUD_PRESETS, VIDEO_DRIVERS, tool_available
)
from ..theme import THEME_COLORS


def _availability(name: str) -> str:
    return "instalado" if tool_available(name) else "não encontrado no PATH"


class LaunchTab(QWidget):
    """Edita LaunchOptions; ferramentas ausentes ficam desabilitadas."""
    save_requested = pyqtSignal(LaunchOptions)

    def __init__(self, initial: LaunchOptions, parent=None):
        super().__init__(parent)
        layout = QVBoxLayout(self)
        layout.addWidget(self._build_overlays(initial))
        layout.addWidget(self._build_system(initial))
        layout.addWidget(self._build_env(initial))

        btn_save = QPushButton("Salvar Preparativos")
        btn_save.clicked.connect(lambda: self.save_requested.emit(self.collect()))
        layout.addWidget(btn_save)

    def _tool_checkbox(self, label: str, binary: str, checked: bool) -> QCheckBox:
        chk = QCheckBox(f"{label}  ({_availability(binary)})")
        available = tool_available(binary)
        chk.setEnabled(available)
        chk.setChecked(checked and available)
        return chk

    def _build_overlays(self, opts: LaunchOptions) -> QGroupBox:
        grp = QGroupBox("Companheiros de Jornada")
        grid = QGridLayout(grp)

        self.chk_mangohud = self._tool_checkbox("MangoHud — FPS e métricas na tela", "mangohud", opts.mangohud)
        self.cmb_mango = QComboBox()
        self.cmb_mango.addItems(list(MANGOHUD_PRESETS))
        self.cmb_mango.setCurrentText(opts.mangohud_preset)
        grid.addWidget(self.chk_mangohud, 0, 0)
        grid.addWidget(QLabel("Detalhe:"), 0, 1)
        grid.addWidget(self.cmb_mango, 0, 2)

        self.chk_gamemode = self._tool_checkbox("GameMode — prioridade de CPU/GPU", "gamemoderun", opts.gamemode)
        grid.addWidget(self.chk_gamemode, 1, 0, 1, 3)

        self.chk_gamescope = self._tool_checkbox("Gamescope — microcompositor", "gamescope", opts.gamescope)
        self.txt_gamescope = QLineEdit(opts.gamescope_args)
        self.txt_gamescope.setPlaceholderText("-W 1920 -H 1080 -r 60 -f")
        grid.addWidget(self.chk_gamescope, 2, 0)
        grid.addWidget(QLabel("Argumentos:"), 2, 1)
        grid.addWidget(self.txt_gamescope, 2, 2)
        grid.setColumnStretch(2, 1)
        return grp

    def _build_system(self, opts: LaunchOptions) -> QGroupBox:
        grp = QGroupBox("Sistema")
        row = QHBoxLayout(grp)
        self.chk_nvidia = QCheckBox("Forçar GPU NVIDIA (PRIME offload)")
        self.chk_nvidia.setChecked(opts.nvidia_offload)
        self.cmb_video = QComboBox()
        self.cmb_video.addItems(VIDEO_DRIVERS)
        self.cmb_video.setCurrentText(opts.video_driver)
        row.addWidget(self.chk_nvidia)
        row.addStretch()
        row.addWidget(QLabel("Driver de vídeo SDL:"))
        row.addWidget(self.cmb_video)
        return grp

    def _build_env(self, opts: LaunchOptions) -> QGroupBox:
        grp = QGroupBox("Encantamentos Avançados")
        box = QVBoxLayout(grp)

        box.addWidget(QLabel("Prefixo do comando (ex.: taskset -c 0-7):"))
        self.txt_prefix = QLineEdit(opts.prefix)
        box.addWidget(self.txt_prefix)

        box.addWidget(QLabel("Variáveis de ambiente (uma CHAVE=VALOR por linha):"))
        self.txt_env = QPlainTextEdit(opts.extra_env)
        self.txt_env.setPlaceholderText("MESA_VK_WSI_PRESENT_MODE=mailbox\nSDL_AUDIODRIVER=pipewire")
        self.txt_env.setMinimumHeight(70)
        self.txt_env.setMaximumHeight(100)
        self.txt_env.setStyleSheet(
            f"background-color: {THEME_COLORS['bg_input']}; color: {THEME_COLORS['ink']};"
            f"border: 1px solid {THEME_COLORS['border_subtle']}; border-bottom: 2px solid {THEME_COLORS['ink']};"
            "font-family: 'DejaVu Sans Mono', monospace; font-size: 12px;"
        )
        box.addWidget(self.txt_env)

        hint = QLabel("Ordem do lançamento: prefixo → gamescope → gamemoderun → mangohud → jogo.")
        hint.setStyleSheet(f"color: {THEME_COLORS['text_muted']}; font-style: italic;")
        box.addWidget(hint)
        return grp

    def collect(self) -> LaunchOptions:
        return LaunchOptions(
            mangohud=self.chk_mangohud.isChecked(),
            mangohud_preset=self.cmb_mango.currentText(),
            gamemode=self.chk_gamemode.isChecked(),
            gamescope=self.chk_gamescope.isChecked(),
            gamescope_args=self.txt_gamescope.text().strip(),
            nvidia_offload=self.chk_nvidia.isChecked(),
            video_driver=self.cmb_video.currentText(),
            prefix=self.txt_prefix.text().strip(),
            extra_env=self.txt_env.toPlainText(),
        )
