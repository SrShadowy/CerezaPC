"""Janela principal do Launcher conectando a interface visual à lógica de execução."""
from pathlib import Path
import sys

from PyQt6.QtCore import QProcess
from PyQt6.QtWidgets import (
    QMainWindow, QVBoxLayout, QMessageBox, QStatusBar, QLabel
)

from core.config import ConfigManager, GraphicsConfig, ControlsConfig
from core.i18n import language, tr
from core.launch_options import LaunchOptions, load_launch_options, save_language, save_launch_options
from core.runner import GameRunner
from core.script_runner import ScriptProcessRunner
from core.gamepad import GamepadPoller
from core.logger import get_logger, get_qt_bridge
from .book_tabs import BookTabs
from .components import HeaderWidget
from .gamepad_nav import GamepadNavigator
from .paper import PaperWidget
from .tabs import ControlsTab, DevTab, GameLogTab, GraphicsTab, InfosTab, LaunchTab, LogsTab, PlayTab, ToolsTab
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

        self.setWindowTitle(tr("CerezaPC — The Book of Cereza"))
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
        self.tab_infos = InfosTab(self.root_dir, self.root_dir / "logs" / "infos.txt",
                                  self.runner.is_running, parent=self)
        self.tab_tools = ToolsTab(parent=self)
        self.tab_dev = DevTab(self.root_dir / "build" / "routes", parent=self)
        self.tab_logs = LogsTab(root_dir=self.root_dir, parent=self)

        self.tabs.addTab(self.tab_play, tr("Play"), tr("Prepare the realm and begin the journey."))
        self.tabs.addTab(self.tab_gfx, tr("Graphics"), tr("Adjust the painting of the world."))
        self.tabs.addTab(self.tab_ctrl, tr("Controls"), tr("Two hands, two souls."))
        self.tabs.addTab(self.tab_launch, tr("Preparations"), tr("Travel companions, environment variables and language."))
        self.tabs.addTab(self.tab_game_log, tr("Game Chronicle"), tr("What the game tells, in real time."))
        self.tabs.addTab(self.tab_infos, tr("Infos"),
                         tr("Life, items, chapter, map, saves and the addresses the SDK discovered."))
        if (self.root_dir / "tools" / "qa").is_dir():      # the repository; the Windows package has no QA tools
            self.tabs.addTab(self.tab_tools, tr("Tools"), tr("Project tests and audit."))
            self.tabs.addTab(self.tab_dev, tr("Development"), tr("Record and replay QA test routes."))
        self.tabs.addTab(self.tab_logs, tr("Diary"), tr("What the launcher wrote down."))

        main_layout.addWidget(self.tabs)

        # Barra de status no rodapé; as dicas do controle só aparecem com um controle conectado.
        self.status_bar = QStatusBar()
        self.lbl_status = QLabel(tr("Ready"))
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
        self.lbl_pad_hint.setText(tr("A Confirm   B Back   LB/RB Sections   Start Play") if connected else "")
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
        self.tab_launch.language_changed.connect(self._on_language_changed)
        self.tab_tools.run_tool_requested.connect(self._on_run_tool)
        self.tab_dev.run_tool_requested.connect(self._on_run_tool)
        self.proc_runner.finished.connect(lambda _code: self.tab_dev.refresh())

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
            QMessageBox.warning(self, tr("Warning"), msg)
        else:
            self.tab_tools.console.append_text(tr("✦ Game started as a native process (Vulkan 1.3)."))
            self.tabs.setCurrentWidget(self.tab_game_log)

    def _on_convert_nso(self, dump_path_str: str):
        log.info(f"Usuário solicitou conversão de dump em: '{dump_path_str}'")
        if not dump_path_str:
            QMessageBox.critical(self, tr("Error"), tr("Enter the game dump folder."))
            return

        dump_path = Path(dump_path_str)
        self.tab_tools.console.clear()
        self.tabs.setCurrentWidget(self.tab_tools)
        self.tab_tools.console.append_text(tr("Starting NSO -> ELF extraction and conversion...") + "\n")

        ok, msg = self.runner.convert_nso(dump_path, self.tab_tools.console.append_text)
        self.refresh_status()

        if ok:
            QMessageBox.information(self, tr("Done"), msg)
        else:
            QMessageBox.critical(self, tr("Error"), msg)

    def _on_save_graphics(self, cfg: GraphicsConfig):
        log.info("Usuário salvou configurações gráficas.")
        self.cfg.save_graphics(cfg)
        QMessageBox.information(self, tr("Success"), tr("Graphics settings saved!"))

    def _on_save_launch(self, opts: LaunchOptions):
        log.info("Usuário salvou preparativos de lançamento.")
        save_launch_options(self.cfg.config_dir, opts)
        QMessageBox.information(self, tr("Success"), tr("Launch preparations saved!"))

    def _on_save_controls(self, cfg: ControlsConfig):
        log.info("Usuário salvou configurações de controles.")
        self.cfg.save_controllers(cfg)
        QMessageBox.information(self, tr("Success"), tr("Controls settings saved!"))

    def _on_run_tool(self, cmd_args: list):
        log.info(f"Usuário executou ferramenta de QA: {' '.join(cmd_args)}")
        self.tab_tools.console.clear()
        self.tabs.setCurrentWidget(self.tab_tools)
        self.tab_tools.console.append_text(tr("Running: {command}...", command=" ".join(cmd_args)) + "\n")
        self.proc_runner.run_script(self.root_dir, cmd_args)

    def _on_language_changed(self, code: str):
        """Grava o idioma; a interface já montada só troca ao reabrir o launcher (oferece reabrir agora)."""
        log.info(f"Usuário escolheu o idioma da interface: {code}")
        save_language(self.cfg.config_dir, code)
        if code == language():
            return
        answer = QMessageBox.question(
            self, tr("Language"), tr("The new language applies when the launcher restarts. Restart now?")
        )
        if answer == QMessageBox.StandardButton.Yes:
            self._restart()

    def _restart(self):
        """Abre uma nova instância do launcher (mesmo comando) e fecha esta; um jogo em execução continua rodando."""
        ok, _pid = QProcess.startDetached(sys.executable, sys.argv, str(Path.cwd()))
        if not ok:
            log.error("Falha ao reabrir o launcher para trocar o idioma.")
            QMessageBox.warning(self, tr("Warning"), tr("Could not restart the launcher. Close and open it again."))
            return
        log.info("Launcher reaberto para trocar o idioma; encerrando esta instância.")
        self.close()
