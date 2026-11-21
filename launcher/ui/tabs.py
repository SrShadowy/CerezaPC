"""Abas da interface gráfica do Launcher CerezaPC."""
import os
from pathlib import Path
import subprocess
from PyQt6.QtCore import pyqtSignal
from PyQt6.QtWidgets import (
    QWidget, QVBoxLayout, QHBoxLayout, QPushButton, QLabel,
    QComboBox, QCheckBox, QLineEdit, QFileDialog, QGroupBox, QTextEdit
)
from core.config import GraphicsConfig, ControlsConfig
from .components import StatusCard, ConsoleWidget, select_combo_by_prefix
from .theme import THEME_COLORS


class PlayTab(QWidget):
    """Aba principal de execução e status da instalação."""
    launch_requested = pyqtSignal()
    convert_requested = pyqtSignal(str)

    def __init__(self, default_dump_path: str = "", parent=None):
        super().__init__(parent)
        layout = QVBoxLayout(self)

        self.status_card = StatusCard(parent=self)
        layout.addWidget(self.status_card)

        grp_dump = QGroupBox("Localização do Dump do Jogo (ExeFS / RomFS)")
        dump_layout = QHBoxLayout(grp_dump)
        self.txt_dump = QLineEdit(default_dump_path)
        btn_browse = QPushButton("Procurar...")
        btn_browse.clicked.connect(self._browse_dump)
        btn_convert = QPushButton("Converter NSO -> ELF")
        btn_convert.clicked.connect(lambda: self.convert_requested.emit(self.txt_dump.text().strip()))

        dump_layout.addWidget(self.txt_dump)
        dump_layout.addWidget(btn_browse)
        dump_layout.addWidget(btn_convert)
        layout.addWidget(grp_dump)

        layout.addStretch()

        btn_box = QHBoxLayout()
        btn_box.addStretch()
        self.btn_play = QPushButton("▶ INICIAR JOGO")
        self.btn_play.setObjectName("playBtn")
        self.btn_play.setMinimumWidth(240)
        self.btn_play.clicked.connect(self.launch_requested.emit)
        btn_box.addWidget(self.btn_play)
        btn_box.addStretch()
        layout.addLayout(btn_box)

        layout.addStretch()

    def _browse_dump(self):
        directory = QFileDialog.getExistingDirectory(self, "Selecione a pasta do jogo extraído")
        if directory:
            self.txt_dump.setText(directory)


class GraphicsTab(QWidget):
    """Aba de opções gráficas e renderização Vulkan 1.3."""
    save_requested = pyqtSignal(GraphicsConfig)

    def __init__(self, initial_cfg: GraphicsConfig, parent=None):
        super().__init__(parent)
        layout = QVBoxLayout(self)

        grp = QGroupBox("Configurações Gráficas e Renderização Vulkan")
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


class ControlsTab(QWidget):
    """Aba de controles e mapeamento bimanual."""
    save_requested = pyqtSignal(ControlsConfig)

    def __init__(self, initial_cfg: ControlsConfig, parent=None):
        super().__init__(parent)
        layout = QVBoxLayout(self)

        grp = QGroupBox("Mapeamento Bimanual (Cereza & Cheshire)")
        vbox = QVBoxLayout(grp)
        vbox.setSpacing(10)

        self.chk_gamepad = QCheckBox("Ativar Gamepad (Detecção automática SDL3)")
        self.chk_gamepad.setChecked(initial_cfg.gamepad_enabled)
        vbox.addWidget(self.chk_gamepad)

        self.chk_kbm = QCheckBox("Ativar Teclado e Mouse")
        self.chk_kbm.setChecked(initial_cfg.kbm_enabled)
        vbox.addWidget(self.chk_kbm)

        layout.addWidget(grp)
        layout.addStretch()

        btn_save = QPushButton("Salvar Configurações de Controles")
        btn_save.clicked.connect(self._emit_save)
        layout.addWidget(btn_save)

    def _emit_save(self):
        cfg = ControlsConfig(
            gamepad_enabled=self.chk_gamepad.isChecked(),
            kbm_enabled=self.chk_kbm.isChecked(),
        )
        self.save_requested.emit(cfg)


class ToolsTab(QWidget):
    """Aba de ferramentas de qualidade, auditoria e console de execução."""
    run_tool_requested = pyqtSignal(list)

    def __init__(self, parent=None):
        super().__init__(parent)
        layout = QVBoxLayout(self)

        btn_row = QHBoxLayout()
        btn_sdk_test = QPushButton("Testes de Sanidade SDK")
        btn_sdk_test.clicked.connect(lambda: self.run_tool_requested.emit(["tools/qa/sdk_test.sh"]))

        btn_sdk_build = QPushButton("Build SDK C++20")
        btn_sdk_build.clicked.connect(lambda: self.run_tool_requested.emit(["tools/build/build_sdk.sh"]))

        btn_audit = QPushButton("Auditar Código")
        btn_audit.clicked.connect(lambda: self.run_tool_requested.emit(["tools/qa/audit.sh"]))

        btn_perf = QPushButton("Monitor de Hardware")
        btn_perf.clicked.connect(lambda: self.run_tool_requested.emit(["tools/qa/perf_monitor.sh", "5"]))

        btn_row.addWidget(btn_sdk_test)
        btn_row.addWidget(btn_sdk_build)
        btn_row.addWidget(btn_audit)
        btn_row.addWidget(btn_perf)
        layout.addLayout(btn_row)

        self.console = ConsoleWidget(parent=self)
        layout.addWidget(self.console)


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
        top_row.addWidget(QLabel("Filtrar Nível Mínimo:"))

        self.cmb_level = QComboBox()
        self.cmb_level.addItems(["DEBUG", "INFO", "WARNING", "ERROR"])
        self.cmb_level.setCurrentText("DEBUG")
        top_row.addWidget(self.cmb_level)

        btn_clear = QPushButton("Limpar Tela")
        btn_clear.clicked.connect(self.clear)
        top_row.addWidget(btn_clear)

        btn_open_file = QPushButton("Abrir Arquivo de Log")
        btn_open_file.clicked.connect(self._open_log_file)
        top_row.addWidget(btn_open_file)

        top_row.addStretch()
        layout.addLayout(top_row)

        self.text_edit = QTextEdit()
        self.text_edit.setReadOnly(True)
        self.text_edit.setStyleSheet(
            f"background-color: {THEME_COLORS['bg_console']}; "
            f"color: {THEME_COLORS['text_primary']}; "
            f"font-family: 'Monospace', 'Courier New', monospace; font-size: 12px;"
        )
        layout.addWidget(self.text_edit)

    def append_log_record(self, timestamp: str, level_name: str, message: str):
        selected_level = self.cmb_level.currentText()
        if self.LEVEL_MAP.get(level_name, 20) < self.LEVEL_MAP.get(selected_level, 20):
            return

        color = THEME_COLORS["text_secondary"]
        if level_name == "DEBUG":
            color = THEME_COLORS["text_muted"]
        elif level_name == "INFO":
            color = THEME_COLORS["status_ok"]
        elif level_name == "WARNING":
            color = THEME_COLORS["status_warn"]
        elif level_name in ("ERROR", "CRITICAL"):
            color = THEME_COLORS["status_error"]

        html_msg = f"<span style='color:{color};'>[{timestamp}] [{level_name:7s}] {message}</span>"
        self.text_edit.append(html_msg)
        sb = self.text_edit.verticalScrollBar()
        sb.setValue(sb.maximum())

    def clear(self):
        self.text_edit.clear()

    def _open_log_file(self):
        if self.log_file.exists():
            subprocess.Popen(["xdg-open", str(self.log_file)])
