"""Aba 'Crônica do Jogo': acompanha logs/game.log em tempo real enquanto o jogo roda."""
from collections import deque
from html import escape
from pathlib import Path
import re
import subprocess
from typing import Callable, Deque

from PyQt6.QtCore import QTimer
from PyQt6.QtWidgets import (
    QWidget, QVBoxLayout, QHBoxLayout, QPushButton, QLabel, QComboBox, QCheckBox, QLineEdit, QTextEdit
)

from core.logger import get_logger
from ..theme import THEME_COLORS

log = get_logger("GameLog")

POLL_MS = 300
MAX_LINES = 5000                 # shortcut: 5000 linhas em memória, subir se o jogador pedir mais histórico
MAX_READ_BYTES = 256 * 1024      # por ciclo, para nunca travar a UI com um log gigante
INITIAL_TAIL_BYTES = 256 * 1024  # ao abrir o launcher, mostra só o fim de um log antigo

_ERROR_RE = re.compile(r"\b(FATAL|CRITICAL|ERROR|PANIC|ABORT|SEGMENTATION|VK_ERROR)\b", re.I)
_WARN_RE = re.compile(r"\b(WARN|WARNING)\b", re.I)
_DEBUG_RE = re.compile(r"\b(DEBUG|TRACE)\b", re.I)

# Filtro de nível: texto do combo -> classes de linha mostradas.
_FILTERS = {
    "Tudo": {"debug", "info", "warn", "error"},
    "Sem ruído (INFO+)": {"info", "warn", "error"},
    "Avisos e erros": {"warn", "error"},
    "Só erros": {"error"},
}


def classify(line: str) -> str:
    """Classifica uma linha de log em error | warn | debug | info."""
    if _ERROR_RE.search(line):
        return "error"
    if _WARN_RE.search(line):
        return "warn"
    if _DEBUG_RE.search(line):
        return "debug"
    return "info"


def format_line(line: str, kind: str) -> str:
    """HTML de uma linha: erro em vermelho e negrito, aviso em azul-ardósia, debug apagado."""
    text = escape(line) or "&nbsp;"
    c = THEME_COLORS
    if kind == "error":
        return f"<span style='color:{c['status_error']};'><b>{text}</b></span>"
    if kind == "warn":
        return f"<span style='color:{c['heading']};'><b>{text}</b></span>"
    if kind == "debug":
        return f"<span style='color:{c['console_muted']};'>{text}</span>"
    return text


class GameLogTab(QWidget):
    """Lê o final de logs/game.log de forma incremental e o exibe com filtros."""

    def __init__(self, log_path: Path, is_running: Callable[[], bool], parent=None):
        super().__init__(parent)
        self.log_path = log_path
        self.is_running = is_running
        self._offset = -1                 # -1: primeira leitura (pega só o final)
        self._partial = ""                # última linha ainda sem '\n'
        self._lines: Deque[str] = deque(maxlen=MAX_LINES)
        self._build_ui()

        self._timer = QTimer(self)
        self._timer.timeout.connect(self._poll)
        self._timer.start(POLL_MS)

    def _build_ui(self):
        layout = QVBoxLayout(self)

        self.lbl_state = QLabel("○ O jogo repousa.")
        self.lbl_state.setStyleSheet(f"color: {THEME_COLORS['heading']};")
        layout.addWidget(self.lbl_state)

        row = QHBoxLayout()
        self.cmb_level = QComboBox()
        self.cmb_level.addItems(list(_FILTERS))
        self.cmb_level.currentIndexChanged.connect(self._render_all)
        self.txt_filter = QLineEdit()
        self.txt_filter.setPlaceholderText("Procurar no texto...")
        self.txt_filter.textChanged.connect(self._render_all)
        self.chk_follow = QCheckBox("Acompanhar")
        self.chk_follow.setChecked(True)
        self.chk_pause = QCheckBox("Pausar")
        btn_clear = QPushButton("Limpar")
        btn_clear.clicked.connect(self.clear)
        btn_open = QPushButton("Abrir arquivo")
        btn_open.clicked.connect(self._open_file)
        for widget in (self.cmb_level, self.txt_filter, self.chk_follow, self.chk_pause, btn_clear, btn_open):
            row.addWidget(widget)
        row.setStretch(1, 1)
        layout.addLayout(row)

        self.view = QTextEdit()
        self.view.setReadOnly(True)
        self.view.setLineWrapMode(QTextEdit.LineWrapMode.NoWrap)
        self.view.document().setMaximumBlockCount(MAX_LINES)
        layout.addWidget(self.view)

    def reset(self):
        """Recomeça do zero (novo lançamento: o jogo recria o arquivo)."""
        self._offset = 0
        self._partial = ""
        self._lines.clear()
        self.view.clear()

    def clear(self):
        """Limpa a tela e ignora o que já existe no arquivo."""
        self._lines.clear()
        self.view.clear()
        self._offset = self.log_path.stat().st_size if self.log_path.exists() else 0
        self._partial = ""

    def _poll(self):
        running = self.is_running()
        self.lbl_state.setText("● O jogo está em curso..." if running else "○ O jogo repousa.")
        if self.chk_pause.isChecked():
            return
        try:
            size = self.log_path.stat().st_size
        except OSError:
            return
        if self._offset < 0:
            self._offset = max(0, size - INITIAL_TAIL_BYTES)
        elif size < self._offset:
            log.debug("game.log foi recriado; relendo do início.")
            self.reset()
        if size == self._offset:
            return
        with open(self.log_path, "rb") as fp:
            fp.seek(self._offset)
            chunk = fp.read(MAX_READ_BYTES)
        self._offset += len(chunk)
        self._ingest(chunk.decode("utf-8", errors="replace"))

    def _ingest(self, text: str):
        pieces = (self._partial + text).split("\n")
        self._partial = pieces.pop()           # o que sobra não terminou em '\n'
        shown = []
        for raw in pieces:
            line = raw.rstrip("\r")
            self._lines.append(line)
            if self._visible(line):
                shown.append(format_line(line, classify(line)))
        if shown:
            self.view.append("<br>".join(shown))
            if self.chk_follow.isChecked():
                bar = self.view.verticalScrollBar()
                bar.setValue(bar.maximum())

    def _visible(self, line: str) -> bool:
        if classify(line) not in _FILTERS[self.cmb_level.currentText()]:
            return False
        needle = self.txt_filter.text().strip().lower()
        return not needle or needle in line.lower()

    def _render_all(self, *_):
        """Reaplica filtros sobre o histórico guardado."""
        self.view.setUpdatesEnabled(False)
        self.view.clear()
        html = [format_line(l, classify(l)) for l in self._lines if self._visible(l)]
        if html:
            self.view.append("<br>".join(html))
        self.view.setUpdatesEnabled(True)
        bar = self.view.verticalScrollBar()
        bar.setValue(bar.maximum())

    def _open_file(self):
        if self.log_path.exists():
            subprocess.Popen(["xdg-open", str(self.log_path)])
