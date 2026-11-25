"""Componentes visuais reutilizáveis (tema livro de histórias) para o Launcher CerezaPC."""
from html import escape
from pathlib import Path
from PyQt6.QtCore import Qt, QSize, QRectF
from PyQt6.QtGui import QImageReader, QPainter, QPainterPath, QPixmap
from PyQt6.QtWidgets import (
    QWidget, QVBoxLayout, QLabel, QGroupBox, QTextEdit, QComboBox
)
from core.i18n import tr
from .brush import spaced_font
from .theme import THEME_COLORS

class HeaderWidget(QWidget):
    """Título do jogo no alto do menu lateral, em letras espaçadas como na tela de título."""

    def __init__(self, parent=None):
        super().__init__(parent)
        layout = QVBoxLayout(self)
        layout.setContentsMargins(10, 0, 0, 0)
        layout.setSpacing(0)

        series = QLabel("BAYONETTA ORIGINS")
        series.setFont(spaced_font(self.font(), 3.0, 13))
        series.setStyleSheet(f"color: {THEME_COLORS['heading']};")

        title = QLabel("Cereza")
        title.setFont(spaced_font(self.font(), 2.0, 40))
        title.setStyleSheet(f"color: {THEME_COLORS['ink']};")

        sub = QLabel("and the Lost Demon")
        sub.setFont(spaced_font(self.font(), 1.5, 19))
        sub.setStyleSheet(f"color: {THEME_COLORS['text_secondary']};")

        edition = QLabel(tr("PC edition · Vulkan 1.3"))
        edition.setFont(spaced_font(self.font(), 1.0, 13))
        edition.setStyleSheet(f"color: {THEME_COLORS['text_muted']};")

        for widget in (series, title, sub, edition):
            layout.addWidget(widget)


class CoverWidget(QLabel):
    """Ilustração da capa com cantos suaves, se a imagem local existir (arquivo fora do git)."""

    def __init__(self, image_path: Path, height: int = 200, parent=None):
        super().__init__(parent)
        self.setAlignment(Qt.AlignmentFlag.AlignCenter)
        if not image_path.exists():
            self.hide()
            return
        reader = QImageReader(str(image_path))
        size = reader.size()
        if size.isValid():
            reader.setScaledSize(QSize(int(height * size.width() / size.height()), height))
        image = reader.read()
        if image.isNull():
            self.hide()
            return
        self.setPixmap(self._rounded(QPixmap.fromImage(image), 16))

    @staticmethod
    def _rounded(src: QPixmap, radius: int) -> QPixmap:
        out = QPixmap(src.size())
        out.fill(Qt.GlobalColor.transparent)
        painter = QPainter(out)
        painter.setRenderHint(QPainter.RenderHint.Antialiasing)
        clip = QPainterPath()
        clip.addRoundedRect(QRectF(src.rect()), radius, radius)
        painter.setClipPath(clip)
        painter.drawPixmap(0, 0, src)
        painter.end()
        return out


class StatusCard(QGroupBox):
    """Cartão de estado da instalação e binários."""

    def __init__(self, title=None, parent=None):
        super().__init__(title or tr("State of the Realm"), parent)
        layout = QVBoxLayout(self)
        layout.setSpacing(6)

        self.lbl_dump = QLabel(tr("Game dump: checking..."))
        self.lbl_bin = QLabel(tr("Native binary: checking..."))
        layout.addWidget(self.lbl_dump)
        layout.addWidget(self.lbl_bin)

    def set_dump_status(self, ok: bool, message: str):
        self._style(self.lbl_dump, ok, message)

    def set_bin_status(self, ok: bool, message: str):
        self._style(self.lbl_bin, ok, message)

    @staticmethod
    def _style(label: QLabel, ok: bool, message: str):
        label.setText(message)
        if ok:
            label.setStyleSheet(f"color: {THEME_COLORS['status_ok']};")
        else:
            label.setStyleSheet(f"color: {THEME_COLORS['status_warn']};")


class ConsoleWidget(QWidget):
    """Console de saída de texto para ferramentas e builds (página escura)."""

    def __init__(self, title=None, parent=None):
        super().__init__(parent)
        layout = QVBoxLayout(self)
        layout.setContentsMargins(0, 5, 0, 0)

        title = tr("Notes in the margin:") if title is None else title
        if title:
            lbl_title = QLabel(title)
            lbl_title.setStyleSheet(f"color: {THEME_COLORS['heading']};")
            layout.addWidget(lbl_title)

        self.text_edit = QTextEdit()
        self.text_edit.setReadOnly(True)
        layout.addWidget(self.text_edit)

    def append_text(self, text: str):
        self.text_edit.append(escape(text))
        self._scroll_to_bottom()

    def append_error(self, text: str):
        self.text_edit.append(f"<span style='color:{THEME_COLORS['status_error']};'><b>{escape(text)}</b></span>")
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
