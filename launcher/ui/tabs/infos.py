"""Aba 'Infos': estado de jogo, saves e catálogo do mini-SDK em uma página à parte.

Os dados vêm de launcher/core/infos_data.py (stdlib, sem Qt): telemetria key=value
escrita pelo SDK em logs/infos.txt, os SlotData_*.dat de userdata/save e os
metadados de SDK/symbols.toml. Campos sem endereço capturado mostram '—': a
página nunca inventa valores quando o jogo está fechado ou a descoberta é parcial.
"""
from html import escape
from pathlib import Path
from typing import Callable

from PyQt6.QtCore import QTimer
from PyQt6.QtWidgets import (
    QHBoxLayout, QLabel, QPushButton, QTextEdit, QVBoxLayout, QWidget
)

from core.i18n import tr
from core.infos_data import build_sections
from ..theme import THEME_COLORS

POLL_MS = 1000


class InfosTab(QWidget):
    """Página somente leitura, atualizada uma vez por segundo enquanto aberta."""

    def __init__(self, root_dir: Path, telemetry_path: Path,
                 is_running: Callable[[], bool], parent=None):
        super().__init__(parent)
        self.root_dir = root_dir
        self.telemetry_path = telemetry_path
        self.is_running = is_running
        self._build_ui()

        self._timer = QTimer(self)
        self._timer.timeout.connect(self.refresh)
        self._timer.start(POLL_MS)
        self.refresh()

    def _build_ui(self):
        layout = QVBoxLayout(self)

        self.lbl_state = QLabel()
        self.lbl_state.setStyleSheet(f"color: {THEME_COLORS['heading']};")
        layout.addWidget(self.lbl_state)

        row = QHBoxLayout()
        btn_refresh = QPushButton(tr("Refresh"))
        btn_refresh.clicked.connect(self.refresh)
        row.addWidget(btn_refresh)
        row.addStretch(1)
        layout.addLayout(row)

        self.view = QTextEdit()
        self.view.setReadOnly(True)
        layout.addWidget(self.view)

    def refresh(self):
        running = self.is_running()
        self.lbl_state.setText(
            tr("● Game under way — live state from the SDK")
            if running else tr("○ Game closed — saves and catalog only")
        )

        colors = THEME_COLORS
        html = []
        for title, rows in build_sections(self.root_dir, self.telemetry_path, running):
            html.append(f"<h3 style='color:{colors['heading']};'>{escape(tr(title))}</h3>")
            html.append("<table cellpadding='2'>")
            for label, value in rows:
                html.append(
                    f"<tr><td style='color:{colors['console_muted']}; padding-right:20px;'>"
                    f"{escape(tr(label))}</td>"
                    f"<td style='color:{colors['ink']};'><b>{escape(str(value))}</b></td></tr>"
                )
            html.append("</table>")
        self.view.setHtml("".join(html))
