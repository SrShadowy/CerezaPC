"""Aba Desenvolvimento: grava e repete rotas de teste de QA (tools/qa/route.sh) e lista as já existentes."""
from pathlib import Path
import re
import shlex

from PyQt6.QtCore import pyqtSignal
from PyQt6.QtWidgets import (
    QGroupBox, QHBoxLayout, QLabel, QLineEdit, QListWidget, QPushButton, QVBoxLayout, QWidget
)

from core.i18n import tr

ROUTE_NAME = re.compile(r"^[A-Za-z0-9_.-]+$")     # o mesmo padrão que route.sh aceita


class DevTab(QWidget):
    """Lista as rotas de build/routes/, grava uma nova (com nome) e repete uma existente."""
    run_tool_requested = pyqtSignal(list)

    def __init__(self, routes_dir: Path, parent=None):
        super().__init__(parent)
        self.routes_dir = routes_dir
        layout = QVBoxLayout(self)

        grp_list = QGroupBox(tr("Recorded routes"))
        list_layout = QVBoxLayout(grp_list)
        self.routes = QListWidget()
        list_layout.addWidget(self.routes)
        self.txt_env = QLineEdit()
        self.txt_env.setPlaceholderText(tr("Optional variables for the replay, e.g. CEREZA_EXIT_FRAME=3000"))
        list_layout.addWidget(self.txt_env)
        row = QHBoxLayout()
        btn_play = QPushButton(tr("Replay selected"))
        btn_play.clicked.connect(self._play)
        btn_refresh = QPushButton(tr("Refresh list"))
        btn_refresh.clicked.connect(self.refresh)
        row.addWidget(btn_play)
        row.addWidget(btn_refresh)
        list_layout.addLayout(row)
        layout.addWidget(grp_list)

        grp_new = QGroupBox(tr("New recording"))
        new_layout = QHBoxLayout(grp_new)
        self.txt_name = QLineEdit()
        self.txt_name.setPlaceholderText(tr("Recording name (letters, numbers, _ . -)"))
        btn_record = QPushButton(tr("Record"))
        btn_record.clicked.connect(self._record)
        new_layout.addWidget(self.txt_name)
        new_layout.addWidget(btn_record)
        layout.addWidget(grp_new)

        self.status = QLabel("")
        layout.addWidget(self.status)
        layout.addStretch()
        self.refresh()

    def refresh(self):
        """Uma rota existe quando tem o input.rec gravado."""
        self.routes.clear()
        if self.routes_dir.is_dir():
            names = sorted(p.parent.name for p in self.routes_dir.glob("*/input.rec"))
            self.routes.addItems(names)

    def _record(self):
        name = self.txt_name.text().strip()
        if not ROUTE_NAME.match(name):
            self.status.setText(tr("Invalid name: use letters, numbers, _ . -"))
            return
        if (self.routes_dir / name).exists():
            self.status.setText(tr("The route {name} already exists: choose another name.", name=name))
            return
        self.status.setText(tr("Recording {name}: play, then close the game.", name=name))
        self.run_tool_requested.emit(["tools/qa/route.sh", "record", name])
        self.txt_name.clear()

    def _play(self):
        item = self.routes.currentItem()
        if item is None:
            self.status.setText(tr("Select a recorded route first."))
            return
        self.status.setText(tr("Replaying {name}...", name=item.text()))
        self.run_tool_requested.emit(["tools/qa/route.sh", "play", item.text(), *shlex.split(self.txt_env.text())])
