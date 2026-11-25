"""Aba Gráficos: as mesmas opções (e valores) do menu F1 do jogo, montadas a partir de core/options_schema.py."""
from typing import Dict

from PyQt6.QtCore import Qt, pyqtSignal
from PyQt6.QtWidgets import (
    QApplication, QComboBox, QFrame, QGridLayout, QGroupBox, QLabel, QPushButton, QScrollArea, QVBoxLayout, QWidget
)

from core.config import GraphicsConfig
from core.options_schema import PAGE_TITLES, PROFILE, Option, launcher_options

FILE_VALUE = "(no arquivo)"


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
            body_layout.addWidget(self._section(PAGE_TITLES[page], options, initial_cfg))
        body_layout.addStretch()
        self.scroll.setWidget(body)
        layout.addWidget(self.scroll, 1)

        btn_save = QPushButton("Salvar Configurações Gráficas")
        btn_save.clicked.connect(self._emit_save)
        layout.addWidget(btn_save)
        QApplication.instance().focusChanged.connect(self._keep_in_view)

    def _section(self, title: str, options, cfg: GraphicsConfig) -> QGroupBox:
        grp = QGroupBox(title)
        grid = QGridLayout(grp)
        grid.setHorizontalSpacing(16)
        grid.setVerticalSpacing(10)
        grid.setColumnStretch(1, 1)
        grid.setColumnMinimumWidth(0, 260)               # as colunas das duas seções ficam alinhadas
        for row, opt in enumerate(options):
            label = QLabel(opt.label + ":")
            label.setToolTip(opt.help)
            combo = self._combo(opt, cfg.get(opt.key))
            combo.setToolTip(opt.help)
            grid.addWidget(label, row, 0)
            grid.addWidget(combo, row, 1)
            self._combos[opt.key] = combo
        return grp

    @staticmethod
    def _combo(opt: Option, current: str) -> QComboBox:
        combo = QComboBox()
        for choice in opt.choices:
            combo.addItem(choice.label, choice.value)
        index = combo.findData(current)
        if index < 0:                                   # um valor do arquivo que nenhuma opção cobre: mantido como está
            combo.addItem(f"{current} {FILE_VALUE}", current)
            index = combo.count() - 1
        combo.setCurrentIndex(index)
        return combo

    def _keep_in_view(self, _old, new):
        """O foco (teclado ou controle) leva a rolagem junto."""
        if new is not None and self.scroll.widget() and self.scroll.widget().isAncestorOf(new):
            self.scroll.ensureWidgetVisible(new, 0, 40)

    def _emit_save(self):
        self.save_requested.emit(GraphicsConfig({key: combo.currentData() for key, combo in self._combos.items()}))
