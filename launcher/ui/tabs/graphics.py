"""Aba Gráficos: as mesmas opções (e valores) do menu F1 do jogo, montadas a partir de core/options_schema.py."""
from typing import Dict

from PyQt6.QtCore import Qt, pyqtSignal
from PyQt6.QtWidgets import QApplication, QComboBox, QFrame, QPushButton, QScrollArea, QVBoxLayout, QWidget

from core.config import GraphicsConfig
from core.i18n import tr
from core.options_schema import PAGE_TITLES, PROFILE, launcher_options
from ..option_form import make_section


class GraphicsTab(QWidget):
    """Uma seção por página do menu (Tela, Imagem) e o perfil; um combo por opção."""
    save_requested = pyqtSignal(GraphicsConfig)

    def __init__(self, initial_cfg: GraphicsConfig, parent=None):
        super().__init__(parent)
        self._combos: Dict[str, QComboBox] = {}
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
            body_layout.addWidget(section)
        body_layout.addStretch()
        self.scroll.setWidget(body)
        layout.addWidget(self.scroll, 1)

        btn_save = QPushButton(tr("Save Graphics Settings"))
        btn_save.clicked.connect(self._emit_save)
        layout.addWidget(btn_save)
        QApplication.instance().focusChanged.connect(self._keep_in_view)

    def _keep_in_view(self, _old, new):
        """O foco (teclado ou controle) leva a rolagem junto."""
        if new is not None and self.scroll.widget() and self.scroll.widget().isAncestorOf(new):
            self.scroll.ensureWidgetVisible(new, 0, 40)

    def _emit_save(self):
        self.save_requested.emit(GraphicsConfig({key: combo.currentData() for key, combo in self._combos.items()}))
