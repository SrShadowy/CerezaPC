"""Aba Jogar: estado da instalação, dump do jogo e o botão Iniciar."""
from pathlib import Path

from PyQt6.QtCore import Qt, pyqtSignal
from PyQt6.QtGui import QPainter, QPixmap
from PyQt6.QtWidgets import QFileDialog, QGroupBox, QHBoxLayout, QLineEdit, QPushButton, QVBoxLayout, QWidget

from core.i18n import tr
from ..brush import BrushButton
from ..components import StatusCard

COVER_OPACITY = 0.22     # 0 = invisível, 1 = opaca


class PlayTab(QWidget):
    """Aba principal de execução e status da instalação."""
    launch_requested = pyqtSignal()
    convert_requested = pyqtSignal(str)

    def __init__(self, default_dump_path: str = "", parent=None):
        super().__init__(parent)
        layout = QVBoxLayout(self)

        self._cover = QPixmap(str(Path(__file__).resolve().parents[2] / "resources" / "thumbnail.jpg"))

        self.status_card = StatusCard(parent=self)
        layout.addWidget(self.status_card)

        grp_dump = QGroupBox(tr("Where the Game Dump rests (ExeFS / RomFS)"))
        dump_layout = QHBoxLayout(grp_dump)
        self.txt_dump = QLineEdit(default_dump_path)
        btn_browse = QPushButton(tr("Browse..."))
        btn_browse.clicked.connect(self._browse_dump)
        btn_convert = QPushButton(tr("Convert NSO -> ELF"))
        btn_convert.clicked.connect(lambda: self.convert_requested.emit(self.txt_dump.text().strip()))

        dump_layout.addWidget(self.txt_dump)
        dump_layout.addWidget(btn_browse)
        dump_layout.addWidget(btn_convert)
        layout.addWidget(grp_dump)

        layout.addStretch()

        btn_box = QHBoxLayout()
        btn_box.addStretch()
        self.btn_play = BrushButton(tr("START"))
        self.btn_play.setProperty("padFirst", True)
        self.btn_play.clicked.connect(self.launch_requested.emit)
        btn_box.addWidget(self.btn_play)
        btn_box.addStretch()
        layout.addLayout(btn_box)

        layout.addStretch()

    def paintEvent(self, event):
        """A capa como fundo da aba, preenchendo e cortando o excesso, com transparência."""
        if self._cover.isNull():
            return
        scaled = self._cover.scaled(self.size(), Qt.AspectRatioMode.KeepAspectRatioByExpanding,
                                    Qt.TransformationMode.SmoothTransformation)
        painter = QPainter(self)
        painter.setOpacity(COVER_OPACITY)
        painter.drawPixmap(int((self.width() - scaled.width()) / 2), int((self.height() - scaled.height()) / 2), scaled)

    def _browse_dump(self):
        directory = QFileDialog.getExistingDirectory(self, tr("Select the extracted game folder"))
        if directory:
            self.txt_dump.setText(directory)
