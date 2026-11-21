"""Componentes visuais reutilizáveis para o Launcher CerezaPC."""
from PyQt6.QtCore import Qt
from PyQt6.QtGui import QFont
from PyQt6.QtWidgets import (
    QWidget, QVBoxLayout, QHBoxLayout, QLabel, QGroupBox, QTextEdit, QComboBox
)
from .theme import THEME_COLORS


class HeaderWidget(QWidget):
    """Cabeçalho visual com o título e subtítulo do projeto."""

    def __init__(self, parent=None):
        super().__init__(parent)
        layout = QHBoxLayout(self)
        layout.setContentsMargins(0, 0, 0, 10)

        vbox = QVBoxLayout()
        title_label = QLabel("Bayonetta Origins: Cereza and the Lost Demon")
        title_font = QFont()
        title_font.setPointSize(16)
        title_font.setBold(True)
        title_label.setFont(title_font)
        title_label.setStyleSheet(f"color: {THEME_COLORS['accent_rose']};")

        sub_label = QLabel("PC Native Port (Vulkan 1.3 / SDL3)")
        sub_label.setStyleSheet(f"color: {THEME_COLORS['text_muted']}; font-style: italic;")

        vbox.addWidget(title_label)
        vbox.addWidget(sub_label)
        layout.addLayout(vbox)
        layout.addStretch()


class StatusCard(QGroupBox):
    """Cartão de estado da instalação e binários."""

    def __init__(self, title="Estado da Instalação", parent=None):
        super().__init__(title, parent)
        layout = QVBoxLayout(self)
        layout.setSpacing(6)

        self.lbl_dump = QLabel("Dump do Jogo: Verificando...")
        self.lbl_bin = QLabel("Binário Nativo: Verificando...")

        layout.addWidget(self.lbl_dump)
        layout.addWidget(self.lbl_bin)

    def set_dump_status(self, ok: bool, message: str):
        color = THEME_COLORS["status_ok"] if ok else THEME_COLORS["status_warn"]
        self.lbl_dump.setText(message)
        self.lbl_dump.setStyleSheet(f"color: {color};")

    def set_bin_status(self, ok: bool, message: str):
        color = THEME_COLORS["status_ok"] if ok else THEME_COLORS["text_muted"]
        self.lbl_bin.setText(message)
        self.lbl_bin.setStyleSheet(f"color: {color};")


class ConsoleWidget(QWidget):
    """Console de saída de texto para ferramentas, builds e logs."""

    def __init__(self, title="Saída de Logs e Ferramentas:", parent=None):
        super().__init__(parent)
        layout = QVBoxLayout(self)
        layout.setContentsMargins(0, 5, 0, 0)

        if title:
            lbl_title = QLabel(title)
            lbl_title.setStyleSheet(f"color: {THEME_COLORS['accent_purple']}; font-weight: bold;")
            layout.addWidget(lbl_title)

        self.text_edit = QTextEdit()
        self.text_edit.setReadOnly(True)
        layout.addWidget(self.text_edit)

    def append_text(self, text: str):
        self.text_edit.append(text)
        self._scroll_to_bottom()

    def append_error(self, text: str):
        color = THEME_COLORS["status_error"]
        self.text_edit.append(f"<span style='color:{color}'>{text}</span>")
        self._scroll_to_bottom()

    def clear(self):
        self.text_edit.clear()

    def _scroll_to_bottom(self):
        sb = self.text_edit.verticalScrollBar()
        sb.setValue(sb.maximum())


def select_combo_by_prefix(combo: QComboBox, prefix: str) -> None:
    """Seleciona o item do QComboBox cujo texto começa com o prefixo dado."""
    for idx in range(combo.count()):
        if combo.itemText(idx).startswith(prefix):
            combo.setCurrentIndex(idx)
            return
