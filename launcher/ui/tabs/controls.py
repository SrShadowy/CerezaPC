"""Aba Controles: [general] e [keyboard] do controllers.ini (dispositivos, botões, vibração, mouse e teclas)."""
from typing import Dict

from PyQt6.QtCore import pyqtSignal
from PyQt6.QtWidgets import QComboBox, QGridLayout, QGroupBox, QLabel, QLineEdit, QPushButton, QScrollArea, QVBoxLayout, QWidget

from core.config import ControlsConfig
from core.i18n import tr
from core.options_schema import CONTROLLER_OPTIONS, KEY_BINDINGS, MOUSE_OPTIONS
from ..option_form import LABEL_COLUMN_PX, make_section

KEY_COLUMNS = 2             # pares rótulo + campo por linha na grade de teclas


class ControlsTab(QWidget):
    """Dispositivos, imagens dos botões, vibração, zona morta, mouse e teclas: só o que tem efeito no jogo."""
    save_requested = pyqtSignal(ControlsConfig)

    def __init__(self, initial_cfg: ControlsConfig, parent=None):
        super().__init__(parent)
        body = QWidget()
        layout = QVBoxLayout(body)
        section, self._combos = make_section(tr("Two Hands, Two Souls"), CONTROLLER_OPTIONS, initial_cfg.get)
        layout.addWidget(section)
        mouse, self._mouse = make_section(tr("Mouse"), MOUSE_OPTIONS, initial_cfg.get_keyboard)
        layout.addWidget(mouse)
        layout.addWidget(self._make_keys_group(initial_cfg))
        layout.addStretch()

        scroll = QScrollArea()
        scroll.setWidgetResizable(True)
        scroll.setFrameShape(QScrollArea.Shape.NoFrame)
        scroll.setWidget(body)
        outer = QVBoxLayout(self)
        outer.addWidget(scroll)
        btn_save = QPushButton(tr("Save Controls Settings"))
        btn_save.clicked.connect(self._emit_save)
        outer.addWidget(btn_save)

    def _make_keys_group(self, cfg: ControlsConfig) -> QGroupBox:
        """Um campo de texto por botão: 'MOUSE2, ENTER' (até duas teclas separadas por vírgula; vazio = sem tecla)."""
        group = QGroupBox(tr("Keyboard keys"))
        grid = QGridLayout(group)
        grid.setHorizontalSpacing(16)
        grid.setVerticalSpacing(8)
        self._keys: Dict[str, QLineEdit] = {}
        for i, bind in enumerate(KEY_BINDINGS):
            row, col = divmod(i, KEY_COLUMNS)
            edit = QLineEdit(cfg.get_keyboard(bind.key))
            edit.setPlaceholderText(bind.default)
            edit.setToolTip(tr("Keys separated by a comma, e.g. MOUSE2, ENTER. Names: letters, SPACE, ENTER, LSHIFT, LCTRL, F1..F12, MOUSE1..MOUSE5. Empty = unbound. Takes effect when the game starts."))
            label = QLabel(tr(bind.label) + ":")
            label.setMinimumWidth(LABEL_COLUMN_PX // 2)
            grid.addWidget(label, row, col * 2)
            grid.addWidget(edit, row, col * 2 + 1)
            self._keys[bind.key] = edit
        grid.setColumnStretch(1, 1)
        grid.setColumnStretch(3, 1)
        return group

    def _emit_save(self):
        keyboard = {key: combo.currentData() for key, combo in self._mouse.items()}
        keyboard.update({key: edit.text().strip() for key, edit in self._keys.items()})
        self.save_requested.emit(ControlsConfig({key: combo.currentData() for key, combo in self._combos.items()}, keyboard))
