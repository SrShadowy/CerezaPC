"""Aba Controles: gamepad e teclado/mouse (controllers.ini)."""
from PyQt6.QtCore import pyqtSignal
from PyQt6.QtWidgets import QCheckBox, QGroupBox, QPushButton, QVBoxLayout, QWidget

from core.config import ControlsConfig


class ControlsTab(QWidget):
    """Aba de controles e mapeamento bimanual."""
    save_requested = pyqtSignal(ControlsConfig)

    def __init__(self, initial_cfg: ControlsConfig, parent=None):
        super().__init__(parent)
        layout = QVBoxLayout(self)

        grp = QGroupBox("Duas Mãos, Duas Almas (Cereza & Cheshire)")
        vbox = QVBoxLayout(grp)
        vbox.setSpacing(10)

        self.chk_gamepad = QCheckBox("Ativar Gamepad (Detecção automática SDL3)")
        self.chk_gamepad.setChecked(initial_cfg.gamepad_enabled)
        vbox.addWidget(self.chk_gamepad)

        self.chk_kbm = QCheckBox("Ativar Teclado e Mouse")
        self.chk_kbm.setChecked(initial_cfg.kbm_enabled)
        vbox.addWidget(self.chk_kbm)

        layout.addWidget(grp)
        layout.addStretch()

        btn_save = QPushButton("Salvar Configurações de Controles")
        btn_save.clicked.connect(self._emit_save)
        layout.addWidget(btn_save)

    def _emit_save(self):
        cfg = ControlsConfig(
            gamepad_enabled=self.chk_gamepad.isChecked(),
            kbm_enabled=self.chk_kbm.isChecked(),
        )
        self.save_requested.emit(cfg)
