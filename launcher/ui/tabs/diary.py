"""Aba Diário: o que o próprio launcher anotou (logs/launcher.log), com filtro de nível."""
from pathlib import Path

from PyQt6.QtWidgets import QComboBox, QHBoxLayout, QLabel, QPushButton, QTextEdit, QVBoxLayout, QWidget

from core.i18n import tr
from core.runner import open_with_system
from ..theme import THEME_COLORS


class LogsTab(QWidget):
    """Aba de monitoramento de logs do sistema e do launcher com níveis."""

    LEVEL_MAP = {
        "DEBUG": 10,
        "INFO": 20,
        "WARNING": 30,
        "ERROR": 40,
        "CRITICAL": 50,
    }

    def __init__(self, root_dir: Path, parent=None):
        super().__init__(parent)
        self.root_dir = root_dir
        self.log_file = self.root_dir / "logs" / "launcher.log"
        self._build_ui()

    def _build_ui(self):
        layout = QVBoxLayout(self)

        top_row = QHBoxLayout()
        top_row.addWidget(QLabel(tr("Minimum level:")))

        self.cmb_level = QComboBox()
        self.cmb_level.addItems(["DEBUG", "INFO", "WARNING", "ERROR"])
        self.cmb_level.setCurrentText("DEBUG")
        top_row.addWidget(self.cmb_level)

        btn_clear = QPushButton(tr("Clear Screen"))
        btn_clear.clicked.connect(self.clear)
        top_row.addWidget(btn_clear)

        btn_open_file = QPushButton(tr("Open file"))
        btn_open_file.clicked.connect(self._open_log_file)
        top_row.addWidget(btn_open_file)

        top_row.addStretch()
        layout.addLayout(top_row)

        self.text_edit = QTextEdit()
        self.text_edit.setReadOnly(True)
        self.text_edit.setStyleSheet(
            f"background-color: {THEME_COLORS['bg_console']}; "
            f"color: {THEME_COLORS['console_text']};"
        )
        layout.addWidget(self.text_edit)

    def append_log_record(self, timestamp: str, level_name: str, message: str):
        selected_level = self.cmb_level.currentText()
        if self.LEVEL_MAP.get(level_name, 20) < self.LEVEL_MAP.get(selected_level, 20):
            return

        text = f"[{timestamp}] [{level_name:7s}] {message}".replace("&", "&amp;").replace("<", "&lt;")
        if level_name in ("ERROR", "CRITICAL"):
            html_msg = f"<span style='color:{THEME_COLORS['status_error']};'><b>{text}</b></span>"
        elif level_name == "WARNING":
            html_msg = f"<span style='color:{THEME_COLORS['heading']};'><b>{text}</b></span>"
        elif level_name == "DEBUG":
            html_msg = f"<span style='color:{THEME_COLORS['console_muted']};'>{text}</span>"
        else:
            html_msg = text
        self.text_edit.append(html_msg)
        sb = self.text_edit.verticalScrollBar()
        sb.setValue(sb.maximum())

    def clear(self):
        self.text_edit.clear()

    def _open_log_file(self):
        if self.log_file.exists():
            open_with_system(self.log_file)
