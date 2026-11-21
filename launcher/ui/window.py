"""Janela principal do Launcher conectando a interface visual à lógica de execução."""
from pathlib import Path
from PyQt6.QtWidgets import (
    QMainWindow, QWidget, QVBoxLayout, QTabWidget, QMessageBox, QStatusBar, QLabel
)

from core.config import ConfigManager, GraphicsConfig, ControlsConfig
from core.runner import GameRunner, ScriptProcessRunner
from core.logger import get_logger, get_qt_bridge
from .components import HeaderWidget
from .tabs import PlayTab, GraphicsTab, ControlsTab, ToolsTab, LogsTab
from .theme import WINDOW_MIN_WIDTH, WINDOW_MIN_HEIGHT, THEME_COLORS

log = get_logger("UI")


class MainWindow(QMainWindow):
    """Janela principal do Launcher CerezaPC."""

    def __init__(self, root_dir: Path):
        super().__init__()
        self.root_dir = root_dir
        self.cfg = ConfigManager(self.root_dir)
        self.runner = GameRunner(self.root_dir)
        self.proc_runner = ScriptProcessRunner(self)

        self.setWindowTitle("CerezaPC — Launcher")
        self.setMinimumSize(WINDOW_MIN_WIDTH, WINDOW_MIN_HEIGHT)

        self._build_ui()
        self._connect_signals()
        self.refresh_status()
        log.info("Interface gráfica inicializada e pronta para interação.")

    def _build_ui(self):
        central_widget = QWidget()
        self.setCentralWidget(central_widget)
        main_layout = QVBoxLayout(central_widget)

        self.header = HeaderWidget(parent=self)
        main_layout.addWidget(self.header)

        self.tabs = QTabWidget()
        default_dump = "/run/media/shadowy/SSD Kingspec/Bayonetta Origins/0100CF5010FEC000"
        self.tab_play = PlayTab(default_dump_path=default_dump, parent=self)
        self.tab_gfx = GraphicsTab(self.cfg.load_graphics(), parent=self)
        self.tab_ctrl = ControlsTab(self.cfg.load_controllers(), parent=self)
        self.tab_tools = ToolsTab(parent=self)
        self.tab_logs = LogsTab(root_dir=self.root_dir, parent=self)

        self.tabs.addTab(self.tab_play, "Jogar")
        self.tabs.addTab(self.tab_gfx, "Gráficos")
        self.tabs.addTab(self.tab_ctrl, "Controles")
        self.tabs.addTab(self.tab_tools, "Ferramentas & QA")
        self.tabs.addTab(self.tab_logs, "Logs do Sistema")

        main_layout.addWidget(self.tabs)

        # Barra de status no rodapé
        self.status_bar = QStatusBar()
        self.status_bar.setStyleSheet(f"color: {THEME_COLORS['text_muted']};")
        self.lbl_status = QLabel("Pronto")
        self.status_bar.addWidget(self.lbl_status)
        self.setStatusBar(self.status_bar)

    def _connect_signals(self):
        self.tab_play.launch_requested.connect(self._on_launch_game)
        self.tab_play.convert_requested.connect(self._on_convert_nso)
        self.tab_gfx.save_requested.connect(self._on_save_graphics)
        self.tab_ctrl.save_requested.connect(self._on_save_controls)
        self.tab_tools.run_tool_requested.connect(self._on_run_tool)

        self.proc_runner.stdout_received.connect(self.tab_tools.console.append_text)
        self.proc_runner.stderr_received.connect(self.tab_tools.console.append_error)

        # Conexão da ponte de log com a aba de logs e barra de status
        bridge = get_qt_bridge()
        bridge.log_received.connect(self._handle_incoming_log)

    def _handle_incoming_log(self, timestamp: str, level: str, msg: str):
        self.tab_logs.append_log_record(timestamp, level, msg)
        if level in ("INFO", "WARNING", "ERROR", "CRITICAL"):
            self.lbl_status.setText(f"[{timestamp}] [{level}] {msg}")

    def refresh_status(self):
        dump_ok, dump_msg, bin_ok, bin_msg = self.runner.check_status()
        self.tab_play.status_card.set_dump_status(dump_ok, dump_msg)
        self.tab_play.status_card.set_bin_status(bin_ok, bin_msg)

    def _on_launch_game(self):
        log.info("Usuário clicou em 'INICIAR JOGO'")
        ok, msg = self.runner.launch_game()
        if not ok:
            QMessageBox.warning(self, "Aviso", msg)
        else:
            self.tab_tools.console.append_text("▶ Jogo iniciado em processo nativo (Vulkan 1.3).")
            self.tabs.setCurrentWidget(self.tab_logs)

    def _on_convert_nso(self, dump_path_str: str):
        log.info(f"Usuário solicitou conversão de dump em: '{dump_path_str}'")
        if not dump_path_str:
            QMessageBox.critical(self, "Erro", "Informe a pasta do dump do jogo.")
            return

        dump_path = Path(dump_path_str)
        self.tab_tools.console.clear()
        self.tabs.setCurrentWidget(self.tab_tools)
        self.tab_tools.console.append_text("Iniciando extração e conversão NSO -> ELF...\n")

        ok, msg = self.runner.convert_nso(dump_path, self.tab_tools.console.append_text)
        self.refresh_status()

        if ok:
            QMessageBox.information(self, "Concluído", msg)
        else:
            QMessageBox.critical(self, "Erro", msg)

    def _on_save_graphics(self, cfg: GraphicsConfig):
        log.info("Usuário salvou configurações gráficas.")
        self.cfg.save_graphics(cfg)
        QMessageBox.information(self, "Sucesso", "Configurações gráficas salvas com sucesso!")

    def _on_save_controls(self, cfg: ControlsConfig):
        log.info("Usuário salvou configurações de controles.")
        self.cfg.save_controllers(cfg)
        QMessageBox.information(self, "Sucesso", "Configurações de controles salvas com sucesso!")

    def _on_run_tool(self, cmd_args: list):
        log.info(f"Usuário executou ferramenta de QA: {' '.join(cmd_args)}")
        self.tab_tools.console.clear()
        self.tabs.setCurrentWidget(self.tab_tools)
        self.tab_tools.console.append_text(f"Executando: {' '.join(cmd_args)}...\n")
        self.proc_runner.run_script(self.root_dir, cmd_args)
