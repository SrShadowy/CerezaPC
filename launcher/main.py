"""Launcher gráfico oficial em Python/PyQt6 para o CerezaPC."""
import os
import subprocess
import sys
from pathlib import Path

from PyQt6.QtCore import Qt, QProcess
from PyQt6.QtGui import QFont
from PyQt6.QtWidgets import (
    QApplication, QMainWindow, QWidget, QVBoxLayout, QHBoxLayout,
    QTabWidget, QPushButton, QLabel, QComboBox, QCheckBox,
    QLineEdit, QFileDialog, QTextEdit, QGroupBox, QMessageBox
)

from config_manager import ConfigManager

ROOT_DIR = Path(__file__).resolve().parent.parent


class CerezaLauncher(QMainWindow):
    """Janela principal do Launcher CerezaPC."""

    def __init__(self):
        super().__init__()
        self.root_dir = ROOT_DIR
        self.cfg = ConfigManager(self.root_dir)
        self.process = None

        self.setWindowTitle("CerezaPC — Launcher")
        self.setMinimumSize(780, 560)
        self._apply_dark_theme()

        central_widget = QWidget()
        self.setCentralWidget(central_widget)
        self.main_layout = QVBoxLayout(central_widget)

        self._build_header()
        self._build_tabs()
        self.main_layout.addWidget(self.tabs)
        self._refresh_game_status()

    def _apply_dark_theme(self):
        self.setStyleSheet("""
            QMainWindow, QWidget {
                background-color: #16151d;
                color: #e4e2ed;
                font-family: 'Segoe UI', 'Ubuntu', sans-serif;
            }
            QTabWidget::pane {
                border: 1px solid #312b45;
                background-color: #1e1b29;
                border-radius: 6px;
            }
            QTabBar::tab {
                background-color: #242033;
                color: #a59fb8;
                padding: 10px 22px;
                margin-right: 4px;
                border-top-left-radius: 6px;
                border-top-right-radius: 6px;
                font-weight: bold;
            }
            QTabBar::tab:selected {
                background-color: #4b3670;
                color: #ffffff;
            }
            QGroupBox {
                border: 1px solid #3c3454;
                border-radius: 6px;
                margin-top: 12px;
                padding-top: 14px;
                font-weight: bold;
                color: #c4a7e7;
            }
            QPushButton {
                background-color: #3e2e5c;
                border: 1px solid #5d448a;
                color: #ffffff;
                padding: 8px 16px;
                border-radius: 5px;
                font-weight: bold;
            }
            QPushButton:hover {
                background-color: #553e7d;
                border-color: #7b5bb5;
            }
            QPushButton#playBtn {
                background-color: #7033a8;
                border: 2px solid #9c55e6;
                padding: 12px 24px;
                font-size: 15px;
            }
            QPushButton#playBtn:hover {
                background-color: #833cc4;
            }
            QComboBox, QLineEdit {
                background-color: #252136;
                border: 1px solid #443c5e;
                border-radius: 4px;
                padding: 5px;
                color: #ffffff;
            }
            QTextEdit {
                background-color: #121017;
                border: 1px solid #2a2538;
                border-radius: 4px;
                color: #8be9fd;
                font-family: 'Monospace', monospace;
            }
        """)

    def _build_header(self):
        header_layout = QHBoxLayout()
        title_label = QLabel("Bayonetta Origins: Cereza and the Lost Demon")
        title_font = QFont()
        title_font.setPointSize(16)
        title_font.setBold(True)
        title_label.setFont(title_font)
        title_label.setStyleSheet("color: #ebbcba;")

        sub_label = QLabel("PC Native Port (Vulkan 1.3 / SDL3)")
        sub_label.setStyleSheet("color: #908caa; font-style: italic;")

        vbox = QVBoxLayout()
        vbox.addWidget(title_label)
        vbox.addWidget(sub_label)
        header_layout.addLayout(vbox)
        header_layout.addStretch()
        self.main_layout.addLayout(header_layout)

    def _build_tabs(self):
        self.tabs = QTabWidget()
        self.tab_play = QWidget()
        self.tab_gfx = QWidget()
        self.tab_ctrl = QWidget()
        self.tab_tools = QWidget()

        self._setup_play_tab()
        self._setup_gfx_tab()
        self._setup_ctrl_tab()
        self._setup_tools_tab()

        self.tabs.addTab(self.tab_play, "Jogar")
        self.tabs.addTab(self.tab_gfx, "Gráficos")
        self.tabs.addTab(self.tab_ctrl, "Controles")
        self.tabs.addTab(self.tab_tools, "Ferramentas & QA")

    def _setup_play_tab(self):
        layout = QVBoxLayout(self.tab_play)

        grp_status = QGroupBox("Estado da Instalação")
        stat_layout = QVBoxLayout(grp_status)
        self.lbl_dump_status = QLabel("Dump do Jogo: Verificando...")
        self.lbl_bin_status = QLabel("Binário Nativo: Verificando...")
        stat_layout.addWidget(self.lbl_dump_status)
        stat_layout.addWidget(self.lbl_bin_status)
        layout.addWidget(grp_status)

        grp_dump = QGroupBox("Localização do Dump do Jogo (ExeFS / RomFS)")
        dump_layout = QHBoxLayout(grp_dump)
        self.txt_dump_path = QLineEdit("/run/media/shadowy/SSD Kingspec/Bayonetta Origins/0100CF5010FEC000")
        btn_browse = QPushButton("Procurar...")
        btn_browse.clicked.connect(self._browse_dump)
        btn_convert = QPushButton("Converter NSO -> ELF")
        btn_convert.clicked.connect(self._run_nso2elf)
        dump_layout.addWidget(self.txt_dump_path)
        dump_layout.addWidget(btn_browse)
        dump_layout.addWidget(btn_convert)
        layout.addWidget(grp_dump)

        layout.addStretch()

        btn_layout = QHBoxLayout()
        btn_layout.addStretch()
        self.btn_play = QPushButton("▶ INICIAR JOGO")
        self.btn_play.setObjectName("playBtn")
        self.btn_play.setMinimumWidth(220)
        self.btn_play.clicked.connect(self._launch_game)
        btn_layout.addWidget(self.btn_play)
        btn_layout.addStretch()
        layout.addLayout(btn_layout)
        layout.addStretch()

    def _setup_gfx_tab(self):
        layout = QVBoxLayout(self.tab_gfx)
        cfg = self.cfg.load_graphics()

        grp = QGroupBox("Configurações Gráficas e Renderização Vulkan")
        form = QVBoxLayout(grp)

        row1 = QHBoxLayout()
        row1.addWidget(QLabel("Resolução Interna:"))
        self.cmb_res = QComboBox()
        self.cmb_res.addItems(["1.0 (900p Switch Nativo)", "1.2 (1080p Full HD)", "1.6 (1440p Quad HD)", "2.4 (4K Ultra HD)"])
        self._select_by_start(self.cmb_res, cfg["resolution_scale"])
        row1.addWidget(self.cmb_res)
        form.addLayout(row1)

        row2 = QHBoxLayout()
        row2.addWidget(QLabel("Modo de Janela:"))
        self.cmb_window = QComboBox()
        self.cmb_window.addItems(["borderless (Sem Bordas)", "windowed (Janela)", "fullscreen (Tela Cheia)"])
        self._select_by_start(self.cmb_window, cfg["window_mode"])
        row2.addWidget(self.cmb_window)
        form.addLayout(row2)

        row3 = QHBoxLayout()
        row3.addWidget(QLabel("Perfil de VRAM:"))
        self.cmb_vram = QComboBox()
        self.cmb_vram.addItems([
            "auto (Automático)",
            "low_vram (GTX 1050 2GB / Transcodificar ASTC->BC7)",
            "uncompressed (Descompactado / Alta Fidelidade)"
        ])
        self._select_by_start(self.cmb_vram, cfg["vram_profile"])
        row3.addWidget(self.cmb_vram)
        form.addLayout(row3)

        row4 = QHBoxLayout()
        row4.addWidget(QLabel("Trava de FPS:"))
        self.cmb_fps = QComboBox()
        self.cmb_fps.addItems(["30", "60", "120", "unlocked"])
        self._select_by_start(self.cmb_fps, cfg["target_fps"])
        self.chk_vsync = QCheckBox("Sincronização Vertical (V-Sync)")
        self.chk_vsync.setChecked(cfg["vsync"] == "true")
        row4.addWidget(self.cmb_fps)
        row4.addWidget(self.chk_vsync)
        form.addLayout(row4)

        layout.addWidget(grp)
        layout.addStretch()

        btn_save_gfx = QPushButton("Salvar Configurações Gráficas")
        btn_save_gfx.clicked.connect(self._save_gfx)
        layout.addWidget(btn_save_gfx)

    def _setup_ctrl_tab(self):
        layout = QVBoxLayout(self.tab_ctrl)
        cfg = self.cfg.load_controllers()

        grp = QGroupBox("Mapeamento Bimanual (Cereza & Cheshire)")
        vbox = QVBoxLayout(grp)

        self.chk_gamepad = QCheckBox("Ativar Gamepad (Detecção automática SDL3)")
        self.chk_gamepad.setChecked(cfg["gamepad_enabled"] == "true")
        vbox.addWidget(self.chk_gamepad)

        self.chk_kbm = QCheckBox("Ativar Teclado e Mouse")
        self.chk_kbm.setChecked(cfg["kbm_enabled"] == "true")
        vbox.addWidget(self.chk_kbm)

        layout.addWidget(grp)
        layout.addStretch()

        btn_save_ctrl = QPushButton("Salvar Configurações de Controles")
        btn_save_ctrl.clicked.connect(self._save_ctrl)
        layout.addWidget(btn_save_ctrl)

    def _setup_tools_tab(self):
        layout = QVBoxLayout(self.tab_tools)

        btn_bar = QHBoxLayout()
        btn_audit = QPushButton("Auditar Código (audit.sh)")
        btn_audit.clicked.connect(lambda: self._run_script(["tools/qa/audit.sh"]))
        btn_perf = QPushButton("Monitor de Hardware (perf_monitor.sh)")
        btn_perf.clicked.connect(lambda: self._run_script(["tools/qa/perf_monitor.sh", "5"]))
        btn_bar.addWidget(btn_audit)
        btn_bar.addWidget(btn_perf)
        layout.addLayout(btn_bar)

        layout.addWidget(QLabel("Saída de Logs e Ferramentas:"))
        self.txt_console = QTextEdit()
        self.txt_console.setReadOnly(True)
        layout.addWidget(self.txt_console)

    def _select_by_start(self, cmb: QComboBox, val: str):
        for i in range(cmb.count()):
            if cmb.itemText(i).startswith(val):
                cmb.setCurrentIndex(i)
                return

    def _refresh_game_status(self):
        main_elf = self.root_dir / "targets" / "exefs" / "main.elf"
        cereza_bin = self.root_dir / "build" / "cereza-game"

        if main_elf.exists():
            self.lbl_dump_status.setText("Dump do Jogo: ✅ ELFs extraídos e prontos em targets/exefs/")
            self.lbl_dump_status.setStyleSheet("color: #a6da95;")
        else:
            self.lbl_dump_status.setText("Dump do Jogo: ⚠️ ELFs não encontrados. Execute a conversão NSO -> ELF.")
            self.lbl_dump_status.setStyleSheet("color: #eed49f;")

        if cereza_bin.exists():
            self.lbl_bin_status.setText("Binário Nativo: ✅ Pronto para execução (build/cereza-game)!")
            self.lbl_bin_status.setStyleSheet("color: #a6da95;")
        else:
            self.lbl_bin_status.setText("Binário Nativo: ⚪ Aguardando compilação (build/cereza-game).")
            self.lbl_bin_status.setStyleSheet("color: #908caa;")

    def _browse_dump(self):
        d = QFileDialog.getExistingDirectory(self, "Selecione a pasta do jogo extraído")
        if d:
            self.txt_dump_path.setText(d)

    def _save_gfx(self):
        settings = {
            "resolution_scale": self.cmb_res.currentText().split()[0],
            "window_mode": self.cmb_window.currentText().split()[0],
            "vram_profile": self.cmb_vram.currentText().split()[0],
            "target_fps": self.cmb_fps.currentText(),
            "vsync": "true" if self.chk_vsync.isChecked() else "false",
        }
        self.cfg.save_graphics(settings)
        QMessageBox.information(self, "Sucesso", "Configurações gráficas salvas com sucesso!")

    def _save_ctrl(self):
        settings = {
            "gamepad_enabled": "true" if self.chk_gamepad.isChecked() else "false",
            "kbm_enabled": "true" if self.chk_kbm.isChecked() else "false",
        }
        self.cfg.save_controllers(settings)
        QMessageBox.information(self, "Sucesso", "Configurações de controles salvas com sucesso!")

    def _run_script(self, cmd_args):
        self.txt_console.clear()
        self.tabs.setCurrentWidget(self.tab_tools)
        cmd = [str(self.root_dir / cmd_args[0])] + cmd_args[1:]
        self.process = QProcess(self)
        self.process.readyReadStandardOutput.connect(self._handle_stdout)
        self.process.readyReadStandardError.connect(self._handle_stderr)
        self.process.start("bash", cmd)

    def _handle_stdout(self):
        data = self.process.readAllStandardOutput().data().decode("utf-8", errors="replace")
        self.txt_console.append(data)

    def _handle_stderr(self):
        data = self.process.readAllStandardError().data().decode("utf-8", errors="replace")
        self.txt_console.append(f"<span style='color:#ed8796'>{data}</span>")

    def _run_nso2elf(self):
        dump_dir = Path(self.txt_dump_path.text())
        exefs = dump_dir / "exefs" if (dump_dir / "exefs").exists() else dump_dir
        conv_script = self.root_dir / "tools" / "extract" / "nso2elf.py"

        if not (exefs / "main").exists():
            QMessageBox.critical(self, "Erro", f"Arquivo 'main' não encontrado em: {exefs}")
            return

        self.txt_console.clear()
        self.tabs.setCurrentWidget(self.tab_tools)
        self.txt_console.append("Iniciando conversão NSO -> ELF...\n")

        for f in ["rtld", "sdk", "main"]:
            src_nso = exefs / f
            out_elf = self.root_dir / "targets" / "exefs" / f"{f}.elf"
            if src_nso.exists():
                self.txt_console.append(f"Convertendo {f}...")
                res = subprocess.run([sys.executable, str(conv_script), str(src_nso), str(out_elf)],
                                     capture_output=True, text=True)
                self.txt_console.append(res.stdout)
                if res.stderr:
                    self.txt_console.append(res.stderr)

        self._refresh_game_status()
        QMessageBox.information(self, "Concluído", "Conversão de NSO para ELF concluída!")

    def _launch_game(self):
        cereza_bin = self.root_dir / "build" / "cereza-game"
        main_elf = self.root_dir / "targets" / "exefs" / "main.elf"
        if not cereza_bin.exists():
            QMessageBox.warning(
                self, "Aviso",
                "O binário nativo build/cereza-game ainda não foi compilado.\n"
                "Execute: python3 tools/build/build_game.py"
            )
            return
        if not main_elf.exists():
            QMessageBox.warning(
                self, "Aviso",
                "O arquivo targets/exefs/main.elf não foi encontrado.\n"
                "Converta os NSOs do jogo para ELF antes de jogar."
            )
            return

        env = os.environ.copy()
        romfs_dir = self.root_dir / "targets" / "romfs"
        if romfs_dir.exists():
            env["WT_ROMFS"] = str(romfs_dir)

        self.txt_console.clear()
        self.txt_console.append("Iniciando Bayonetta Origins: Cereza and the Lost Demon...\n")
        cmd = [str(cereza_bin), str(main_elf)]
        subprocess.Popen(cmd, cwd=str(self.root_dir), env=env)


def main():
    app = QApplication(sys.argv)
    launcher = CerezaLauncher()
    launcher.show()
    sys.exit(app.exec())


if __name__ == "__main__":
    main()
