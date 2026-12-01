"""Aba 'Preparativos': MangoHud, GameMode, Gamescope, variáveis de ambiente do lançamento e o idioma do launcher."""
from PyQt6.QtCore import Qt, pyqtSignal
from PyQt6.QtWidgets import (
    QApplication, QWidget, QVBoxLayout, QHBoxLayout, QGridLayout, QPushButton, QLabel,
    QComboBox, QCheckBox, QLineEdit, QGroupBox, QPlainTextEdit, QFrame, QScrollArea
)

from core.i18n import LANGUAGES, language, tr
from core.launch_options import (
    LaunchOptions, MANGOHUD_PRESETS, VIDEO_DRIVERS, tool_available
)
from ..theme import THEME_COLORS


def _availability(name: str) -> str:
    return tr("installed") if tool_available(name) else tr("not found in PATH")


class LaunchTab(QWidget):
    """Edita LaunchOptions; ferramentas ausentes ficam desabilitadas. O idioma é gravado à parte, ao trocar."""
    save_requested = pyqtSignal(LaunchOptions)
    language_changed = pyqtSignal(str)      # código de core/i18n.py LANGUAGES

    def __init__(self, initial: LaunchOptions, parent=None):
        super().__init__(parent)
        layout = QVBoxLayout(self)
        layout.setContentsMargins(0, 0, 0, 0)

        # As seções rolam (como na aba Gráficos) para não ficarem espremidas; o botão Salvar fica fixo embaixo.
        self.scroll = QScrollArea()
        self.scroll.setWidgetResizable(True)
        self.scroll.setFrameShape(QFrame.Shape.NoFrame)
        self.scroll.setFocusPolicy(Qt.FocusPolicy.NoFocus)
        self.scroll.viewport().setAutoFillBackground(False)
        body = QWidget()
        body_layout = QVBoxLayout(body)
        body_layout.setContentsMargins(0, 0, 8, 0)
        body_layout.setSpacing(12)
        body_layout.addWidget(self._build_language())
        body_layout.addWidget(self._build_overlays(initial))
        body_layout.addWidget(self._build_system(initial))
        body_layout.addWidget(self._build_env(initial))
        body_layout.addStretch()
        self.scroll.setWidget(body)
        layout.addWidget(self.scroll, 1)
        QApplication.instance().focusChanged.connect(self._keep_in_view)

        btn_save = QPushButton(tr("Save Preparations"))
        btn_save.clicked.connect(lambda: self.save_requested.emit(self.collect()))
        layout.addWidget(btn_save)

    def _keep_in_view(self, _old, new):
        """O foco (teclado ou controle) leva a rolagem junto."""
        if new is not None and self.scroll.widget() and self.scroll.widget().isAncestorOf(new):
            self.scroll.ensureWidgetVisible(new, 0, 40)

    def _tool_checkbox(self, label: str, binary: str, checked: bool) -> QCheckBox:
        chk = QCheckBox(f"{label}  ({_availability(binary)})")
        available = tool_available(binary)
        chk.setEnabled(available)
        chk.setChecked(checked and available)
        return chk

    def _build_overlays(self, opts: LaunchOptions) -> QGroupBox:
        grp = QGroupBox(tr("Travel Companions"))
        grid = QGridLayout(grp)

        self.chk_mangohud = self._tool_checkbox(tr("MangoHud — FPS and metrics on screen"), "mangohud", opts.mangohud)
        self.cmb_mango = QComboBox()
        self.cmb_mango.addItems(list(MANGOHUD_PRESETS))
        self.cmb_mango.setCurrentText(opts.mangohud_preset)
        grid.addWidget(self.chk_mangohud, 0, 0)
        grid.addWidget(QLabel(tr("Detail:")), 0, 1)
        grid.addWidget(self.cmb_mango, 0, 2)

        self.chk_gamemode = self._tool_checkbox(tr("GameMode — CPU/GPU priority"), "gamemoderun", opts.gamemode)
        grid.addWidget(self.chk_gamemode, 1, 0, 1, 3)

        self.chk_gamescope = self._tool_checkbox(tr("Gamescope — micro-compositor"), "gamescope", opts.gamescope)
        self.txt_gamescope = QLineEdit(opts.gamescope_args)
        self.txt_gamescope.setPlaceholderText("-W 1920 -H 1080 -r 60 -f")
        grid.addWidget(self.chk_gamescope, 2, 0)
        grid.addWidget(QLabel(tr("Arguments:")), 2, 1)
        grid.addWidget(self.txt_gamescope, 2, 2)
        grid.setColumnStretch(2, 1)
        return grp

    def _build_system(self, opts: LaunchOptions) -> QGroupBox:
        grp = QGroupBox(tr("System"))
        box = QVBoxLayout(grp)
        self.chk_nvidia = QCheckBox(tr("Force NVIDIA GPU (PRIME offload)"))
        self.chk_nvidia.setChecked(opts.nvidia_offload)
        self.cmb_video = QComboBox()
        self.cmb_video.addItems(VIDEO_DRIVERS)
        self.cmb_video.setCurrentText(opts.video_driver)
        self.chk_int_step = QCheckBox(tr("Whole-tick animation (fixes flicker above 60 fps)"))
        self.chk_int_step.setChecked(opts.int_step)
        box.addWidget(self.chk_nvidia)
        box.addWidget(self.chk_int_step)
        row = QHBoxLayout()
        row.addWidget(QLabel(tr("SDL video driver:")))
        row.addWidget(self.cmb_video)
        row.addStretch()
        box.addLayout(row)
        return grp

    def _build_env(self, opts: LaunchOptions) -> QGroupBox:
        grp = QGroupBox(tr("Advanced Enchantments"))
        box = QVBoxLayout(grp)

        box.addWidget(QLabel(tr("Command prefix (e.g. taskset -c 0-7):")))
        self.txt_prefix = QLineEdit(opts.prefix)
        box.addWidget(self.txt_prefix)

        box.addWidget(QLabel(tr("Environment variables (one KEY=VALUE per line):")))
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

        hint = QLabel(tr("Launch order: prefix → gamescope → gamemoderun → mangohud → game."))
        hint.setStyleSheet(f"color: {THEME_COLORS['text_muted']}; font-style: italic;")
        box.addWidget(hint)
        return grp

    def _build_language(self) -> QGroupBox:
        grp = QGroupBox(tr("Launcher"))
        row = QHBoxLayout(grp)
        self.cmb_language = QComboBox()
        for code, name in LANGUAGES.items():
            self.cmb_language.addItem(name, code)
        self.cmb_language.setCurrentIndex(self.cmb_language.findData(language()))
        self.cmb_language.currentIndexChanged.connect(
            lambda _i: self.language_changed.emit(self.cmb_language.currentData())
        )
        row.addWidget(QLabel(tr("Language:")))
        row.addWidget(self.cmb_language)
        row.addStretch()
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
            int_step=self.chk_int_step.isChecked(),
        )
