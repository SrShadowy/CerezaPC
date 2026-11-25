"""Janela principal do Launcher conectando a interface visual à lógica de execução."""
from pathlib import Path
from PyQt6.QtWidgets import (
    QMainWindow, QVBoxLayout, QMessageBox, QStatusBar, QLabel
)

from core.config import ConfigManager, GraphicsConfig, ControlsConfig
from core.launch_options import LaunchOptions, load_launch_options, save_launch_options
from core.runner import GameRunner
from core.script_runner import ScriptProcessRunner
from core.gamepad import GamepadPoller
from core.logger import get_logger, get_qt_bridge
from .book_tabs import BookTabs
from .components import HeaderWidget
from .gamepad_nav import GamepadNavigator
from .paper import PaperWidget
from .tabs import ControlsTab, GameLogTab, GraphicsTab, LaunchTab, LogsTab, PlayTab, ToolsTab
from .theme import WINDOW_MIN_HEIGHT, WINDOW_MIN_WIDTH

log = get_logger("UI")


class MainWindow(QMainWindow):
    """Janela principal do Launcher CerezaPC."""

    def __init__(self, root_dir: Path):
        super().__init__()
        self.root_dir = root_dir
        self.cfg = ConfigManager(self.root_dir)
        self.runner = GameRunner(self.root_dir)
        self.proc_runner = ScriptProcessRunner(self)

        self.setWindowTitle("CerezaPC — O Livro de Cereza")
        self.setMinimumSize(WINDOW_MIN_WIDTH, WINDOW_MIN_HEIGHT)

        self._build_ui()
        self._connect_signals()
        self.refresh_status()
        log.info("Interface gráfica inicializada e pronta para interação.")

    def _build_ui(self):
        central_widget = PaperWidget()
        self.setCentralWidget(central_widget)
        main_layout = QVBoxLayout(central_widget)
        main_layout.setContentsMargins(0, 0, 0, 0)

        self.tabs = BookTabs()
        self.tabs.set_header(HeaderWidget())
        default_dump = "/run/media/shadowy/SSD Kingspec/Bayonetta Origins/0100CF5010FEC000"
        self.tab_play = PlayTab(default_dump_path=default_dump, parent=self)
        self.tab_gfx = GraphicsTab(self.cfg.load_graphics(), parent=self)
        self.tab_ctrl = ControlsTab(self.cfg.load_controllers(), parent=self)
        self.tab_launch = LaunchTab(load_launch_options(self.cfg.config_dir), parent=self)
        self.tab_game_log = GameLogTab(self.root_dir / "logs" / "game.log", self.runner.is_running, parent=self)
        self.tab_tools = ToolsTab(parent=self)
        self.tab_logs = LogsTab(root_dir=self.root_dir, parent=self)

        self.tabs.addTab(self.tab_play, "Jogar", "Prepare o reino e comece a jornada.")
        self.tabs.addTab(self.tab_gfx, "Gráficos", "Ajuste a pintura do mundo.")
        self.tabs.addTab(self.tab_ctrl, "Controles", "Duas mãos, duas almas.")
        self.tabs.addTab(self.tab_launch, "Preparativos", "Companheiros de jornada e variáveis de ambiente.")
        self.tabs.addTab(self.tab_game_log, "Crônica do Jogo", "O que o jogo conta, em tempo real.")
        self.tabs.addTab(self.tab_tools, "Ferramentas", "Testes e auditoria do projeto.")
        self.tabs.addTab(self.tab_logs, "Diário", "O que o launcher anotou.")

        main_layout.addWidget(self.tabs)

        # Barra de status no rodapé; as dicas do controle só aparecem com um controle conectado.
        self.status_bar = QStatusBar()
        self.lbl_status = QLabel("Pronto")
        self.lbl_pad_hint = QLabel("")
        self.status_bar.addWidget(self.lbl_status, 1)
        self.status_bar.addPermanentWidget(self.lbl_pad_hint)
        self.setStatusBar(self.status_bar)

        self.gamepad = GamepadPoller(self)
        self.pad_nav = GamepadNavigator(self, self.tabs, self._on_launch_game, parent=self)
        self.gamepad.button.connect(self.pad_nav.handle)
        self.gamepad.scrolled.connect(self.pad_nav.scroll)
        self.gamepad.connected_changed.connect(self._on_pad_connected)

    def _on_pad_connected(self, connected: bool, name: str):
        self.lbl_pad_hint.setText("A Confirmar   B Voltar   LB/RB Seções   Start Jogar" if connected else "")
        if connected:
            self.tabs.focus_menu()

    def closeEvent(self, event):
        self.gamepad.close()
        super().closeEvent(event)

    def _connect_signals(self):
        self.tab_play.launch_requested.connect(self._on_launch_game)
        self.tab_play.convert_requested.connect(self._on_convert_nso)
        self.tab_gfx.save_requested.connect(self._on_save_graphics)
        self.tab_ctrl.save_requested.connect(self._on_save_controls)
        self.tab_launch.save_requested.connect(self._on_save_launch)
        self.tab_tools.run_tool_requested.connect(self._on_run_tool)

        self.proc_runner.stdout_received.connect(self.tab_tools.console.append_text)
        self.proc_runner.stderr_received.connect(self.tab_tools.console.append_error)

        # Conexão da ponte de log com a aba de logs e barra de status
        bridge = get_qt_bridge()
        bridge.log_received.connect(self._handle_incoming_log)

    def _handle_incoming_log(self, timestamp: str, level: str, msg: str):
        self.tab_logs.append_log_record(timestamp, level, msg)
        if level in ("INFO", "WARNING", "ERROR", "CRITICAL"):
            self.lbl_status.setText(f"{timestamp} · {msg.split('] ', 3)[-1]}")

    def refresh_status(self):
        dump_ok, dump_msg, bin_ok, bin_msg = self.runner.check_status()
        self.tab_play.status_card.set_dump_status(dump_ok, dump_msg)
        self.tab_play.status_card.set_bin_status(bin_ok, bin_msg)

    def _on_launch_game(self):
        log.info("Usuário clicou em 'INICIAR JOGO'")
        opts = self.tab_launch.collect()
        save_launch_options(self.cfg.config_dir, opts)
        ok, msg = self.runner.launch_game(opts)
        self.tab_game_log.reset()
        if not ok:
            QMessageBox.warning(self, "Aviso", msg)
        else:
            self.tab_tools.console.append_text("✦ Jogo iniciado em processo nativo (Vulkan 1.3).")
            self.tabs.setCurrentWidget(self.tab_game_log)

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

    def _on_save_launch(self, opts: LaunchOptions):
        log.info("Usuário salvou preparativos de lançamento.")
        save_launch_options(self.cfg.config_dir, opts)
        QMessageBox.information(self, "Sucesso", "Preparativos de lançamento salvos com sucesso!")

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
