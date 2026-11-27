"""Aba Gráficos: as mesmas opções (e valores) do menu F1 do jogo, montadas a partir de core/options_schema.py."""
from typing import Dict

from PyQt6.QtCore import Qt, pyqtSignal
from PyQt6.QtWidgets import (QApplication, QComboBox, QFrame, QGroupBox, QHBoxLayout, QPushButton, QScrollArea, QSpinBox,
                             QVBoxLayout, QWidget)

from core.config import FRAME_RATE_MAX, GraphicsConfig
from core.i18n import tr
from core.options_schema import PAGE_TITLES, PROFILE, launcher_options
from ..option_form import make_section

CUSTOM_FPS = "custom"           # o item do combo Frame rate que libera a caixa do valor (só no launcher; o menu F1 mostra o valor)
CUSTOM_FPS_DEFAULT = 141        # alguns abaixo de 144 Hz: fica dentro da faixa do FreeSync / VRR


class GraphicsTab(QWidget):
    """Uma seção por página do menu (Tela, Imagem) e o perfil; um combo por opção."""
    save_requested = pyqtSignal(GraphicsConfig)

    def __init__(self, initial_cfg: GraphicsConfig, parent=None):
        super().__init__(parent)
        self._combos: Dict[str, QComboBox] = {}
        self._fps_spin = None
        layout = QVBoxLayout(self)
        layout.setContentsMargins(0, 0, 0, 0)

        self.scroll = QScrollArea()
        self.scroll.setWidgetResizable(True)
        self.scroll.setFrameShape(QFrame.Shape.NoFrame)
        self.scroll.setFocusPolicy(Qt.FocusPolicy.NoFocus)
        self.scroll.viewport().setAutoFillBackground(False)
        body = QWidget()
        body_layout = QVBoxLayout(body)
        body_layout.setContentsMargins(0, 0, 8, 0)
        for page in ("display", "graphics"):
            options = launcher_options(page) + ([PROFILE] if page == "graphics" else [])
            section, combos = make_section(tr(PAGE_TITLES[page]), options, initial_cfg.get)
            self._combos.update(combos)
            if "fps" in combos:
                self._add_custom_fps(section, combos["fps"])
            body_layout.addWidget(section)
        body_layout.addStretch()
        self.scroll.setWidget(body)
        layout.addWidget(self.scroll, 1)

        btn_save = QPushButton(tr("Save Graphics Settings"))
        btn_save.clicked.connect(self._emit_save)
        layout.addWidget(btn_save)
        QApplication.instance().focusChanged.connect(self._keep_in_view)

    def _add_custom_fps(self, section: QGroupBox, combo: QComboBox):
        """Frame rate: o item 'Custom' mostra uma caixa com o valor (60 a FRAME_RATE_MAX), gravado em frame_rate."""
        current = combo.currentData()
        custom = current not in ("30", "60", "90", "120")
        if custom:
            combo.removeItem(combo.currentIndex())        # o "144 (no arquivo)" de make_combo vira o Custom abaixo
        combo.addItem(tr("Custom"), CUSTOM_FPS)
        spin = QSpinBox()
        spin.setRange(60, FRAME_RATE_MAX)
        spin.setSuffix(" fps")
        spin.setValue(int(current) if custom else CUSTOM_FPS_DEFAULT)
        spin.setToolTip(tr("Any frame rate from 60 to {max}. With FreeSync / VRR, a few below the monitor's refresh "
                           "(141 on 144 Hz) stays in its range. Experimental above 60; applies at the next start.",
                           max=FRAME_RATE_MAX))
        grid = section.layout()
        row, col, _, _ = grid.getItemPosition(grid.indexOf(combo))
        grid.removeWidget(combo)
        box = QHBoxLayout()
        box.addWidget(combo, 1)
        box.addWidget(spin)
        grid.addLayout(box, row, col)
        if custom:
            combo.setCurrentIndex(combo.count() - 1)
        spin.setVisible(combo.currentData() == CUSTOM_FPS)
        combo.currentIndexChanged.connect(lambda _i: spin.setVisible(combo.currentData() == CUSTOM_FPS))
        self._fps_spin = spin

    def _value_of(self, key: str, combo: QComboBox) -> str:
        value = combo.currentData()
        return str(self._fps_spin.value()) if key == "fps" and value == CUSTOM_FPS and self._fps_spin else value

    def _keep_in_view(self, _old, new):
        """O foco (teclado ou controle) leva a rolagem junto."""
        if new is not None and self.scroll.widget() and self.scroll.widget().isAncestorOf(new):
            self.scroll.ensureWidgetVisible(new, 0, 40)

    def _emit_save(self):
        self.save_requested.emit(GraphicsConfig({key: self._value_of(key, combo) for key, combo in self._combos.items()}))
