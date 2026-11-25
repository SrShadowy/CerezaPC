"""Aba Gráficos: resolução, janela, VRAM e FPS (graphics.ini)."""
from PyQt6.QtCore import pyqtSignal
from PyQt6.QtWidgets import QCheckBox, QComboBox, QGroupBox, QHBoxLayout, QLabel, QPushButton, QVBoxLayout, QWidget

from core.config import GraphicsConfig
from ..components import select_combo_by_prefix


class GraphicsTab(QWidget):
    """Aba de opções gráficas e renderização Vulkan 1.3."""
    save_requested = pyqtSignal(GraphicsConfig)

    def __init__(self, initial_cfg: GraphicsConfig, parent=None):
        super().__init__(parent)
        layout = QVBoxLayout(self)

        grp = QGroupBox("Pinturas e Renderização Vulkan")
        form = QVBoxLayout(grp)
        form.setSpacing(12)

        row_res = QHBoxLayout()
        row_res.addWidget(QLabel("Resolução Interna:"))
        self.cmb_res = QComboBox()
        self.cmb_res.addItems([
            "1.0 (900p Switch Nativo)",
            "1.2 (1080p Full HD)",
            "1.6 (1440p Quad HD)",
            "2.4 (4K Ultra HD)"
        ])
        select_combo_by_prefix(self.cmb_res, initial_cfg.resolution_scale)
        row_res.addWidget(self.cmb_res)
        form.addLayout(row_res)

        row_win = QHBoxLayout()
        row_win.addWidget(QLabel("Modo de Janela:"))
        self.cmb_window = QComboBox()
        self.cmb_window.addItems([
            "borderless (Sem Bordas)",
            "windowed (Janela)",
            "fullscreen (Tela Cheia)"
        ])
        select_combo_by_prefix(self.cmb_window, initial_cfg.window_mode)
        row_win.addWidget(self.cmb_window)
        form.addLayout(row_win)

        row_vram = QHBoxLayout()
        row_vram.addWidget(QLabel("Perfil de VRAM:"))
        self.cmb_vram = QComboBox()
        self.cmb_vram.addItems([
            "auto (Automático)",
            "low_vram (GTX 1050 2GB / Transcodificar ASTC->BC7)",
            "uncompressed (Descompactado / Alta Fidelidade)"
        ])
        select_combo_by_prefix(self.cmb_vram, initial_cfg.vram_profile)
        row_vram.addWidget(self.cmb_vram)
        form.addLayout(row_vram)

        row_fps = QHBoxLayout()
        row_fps.addWidget(QLabel("Trava de FPS:"))
        self.cmb_fps = QComboBox()
        self.cmb_fps.addItems(["30", "60", "120", "unlocked"])
        select_combo_by_prefix(self.cmb_fps, initial_cfg.target_fps)
        self.chk_vsync = QCheckBox("Sincronização Vertical (V-Sync)")
        self.chk_vsync.setChecked(initial_cfg.vsync)
        row_fps.addWidget(self.cmb_fps)
        row_fps.addWidget(self.chk_vsync)
        form.addLayout(row_fps)

        layout.addWidget(grp)
        layout.addStretch()

        btn_save = QPushButton("Salvar Configurações Gráficas")
        btn_save.clicked.connect(self._emit_save)
        layout.addWidget(btn_save)

    def _emit_save(self):
        cfg = GraphicsConfig(
            window_mode=self.cmb_window.currentText().split()[0],
            vsync=self.chk_vsync.isChecked(),
            target_fps=self.cmb_fps.currentText(),
            resolution_scale=self.cmb_res.currentText().split()[0],
            vram_profile=self.cmb_vram.currentText().split()[0],
        )
        self.save_requested.emit(cfg)
