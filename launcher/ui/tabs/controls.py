"""Aba Controles: as opções de entrada que o jogo lê do [general] do controllers.ini."""
from typing import Dict

from PyQt6.QtCore import pyqtSignal
from PyQt6.QtWidgets import QComboBox, QPushButton, QVBoxLayout, QWidget

from core.config import ControlsConfig
from core.i18n import tr
from core.options_schema import CONTROLLER_OPTIONS
from ..option_form import make_section


class ControlsTab(QWidget):
    """Dispositivos, botões de face, vibração e zona morta: só o que tem efeito no jogo."""
    save_requested = pyqtSignal(ControlsConfig)

    def __init__(self, initial_cfg: ControlsConfig, parent=None):
        super().__init__(parent)
        self._combos: Dict[str, QComboBox] = {}
        layout = QVBoxLayout(self)
        section, self._combos = make_section(tr("Two Hands, Two Souls"), CONTROLLER_OPTIONS, initial_cfg.get)
        layout.addWidget(section)
        layout.addStretch()
        btn_save = QPushButton(tr("Save Controls Settings"))
        btn_save.clicked.connect(self._emit_save)
        layout.addWidget(btn_save)

    def _emit_save(self):
        self.save_requested.emit(ControlsConfig({key: combo.currentData() for key, combo in self._combos.items()}))
