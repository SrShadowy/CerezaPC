"""Lógica de execução de processos, verificação de binários e rotinas de build/QA."""
import os
import subprocess
import sys
from pathlib import Path
from typing import Callable, Optional, Tuple, List
from PyQt6.QtCore import QObject, QProcess, pyqtSignal


class ScriptProcessRunner(QObject):
    """Executa scripts bash de forma assíncrona emitindo sinais de stdout e stderr."""
    stdout_received = pyqtSignal(str)
    stderr_received = pyqtSignal(str)
    finished = pyqtSignal(int)

    def __init__(self, parent: Optional[QObject] = None):
        super().__init__(parent)
        self.process: Optional[QProcess] = None

    def run_script(self, root_dir: Path, cmd_args: List[str]) -> None:
        """Inicia um script em segundo plano emitindo saídas em tempo real."""
        if self.process and self.process.state() == QProcess.ProcessState.Running:
            self.process.kill()

        self.process = QProcess(self)
        self.process.readyReadStandardOutput.connect(self._handle_stdout)
        self.process.readyReadStandardError.connect(self._handle_stderr)
        self.process.finished.connect(self._handle_finished)

        script_path = str(root_dir / cmd_args[0])
        args = [script_path] + cmd_args[1:]
        self.process.start("bash", args)

    def _handle_stdout(self):
        if not self.process:
            return
        data = self.process.readAllStandardOutput().data().decode("utf-8", errors="replace")
        self.stdout_received.emit(data)

    def _handle_stderr(self):
        if not self.process:
            return
        data = self.process.readAllStandardError().data().decode("utf-8", errors="replace")
        self.stderr_received.emit(data)

    def _handle_finished(self, exit_code: int):
        self.finished.emit(exit_code)


class GameRunner:
    """Controlador funcional de lançamento e preparação do jogo."""

    def __init__(self, root_dir: Path):
        self.root_dir = root_dir
        self.exefs_dir = self.root_dir / "targets" / "exefs"
        self.main_elf = self.exefs_dir / "main.elf"
        self.cereza_bin = self.root_dir / "build" / "cereza-game"
        self.romfs_dir = self.root_dir / "targets" / "romfs"

    def check_status(self) -> Tuple[bool, str, bool, str]:
        """Retorna tupla indicando presença dos ELFs e do binário nativo com mensagens."""
        if self.main_elf.exists():
            dump_ok = True
            dump_msg = "Dump do Jogo: ✅ ELFs prontos em targets/exefs/"
        else:
            dump_ok = False
            dump_msg = "Dump do Jogo: ⚠️ ELFs não encontrados. Converta os NSOs."

        if self.cereza_bin.exists():
            bin_ok = True
            bin_msg = "Binário Nativo: ✅ Pronto para execução (build/cereza-game)!"
        else:
            bin_ok = False
            bin_msg = "Binário Nativo: ⚪ Aguardando compilação (build/cereza-game)."

        return dump_ok, dump_msg, bin_ok, bin_msg

    def convert_nso(
        self,
        dump_dir: Path,
        log_callback: Callable[[str], None]
    ) -> Tuple[bool, str]:
        """Converte NSOs da pasta do dump para ELFs em targets/exefs/."""
        exefs_src = dump_dir / "exefs" if (dump_dir / "exefs").exists() else dump_dir
        main_nso = exefs_src / "main"

        if not main_nso.exists():
            return False, f"Arquivo 'main' não encontrado em: {exefs_src}"

        conv_script = self.root_dir / "tools" / "extract" / "nso2elf.py"
        self.exefs_dir.mkdir(parents=True, exist_ok=True)

        for module_name in ["rtld", "sdk", "main"]:
            src_nso = exefs_src / module_name
            out_elf = self.exefs_dir / f"{module_name}.elf"
            if src_nso.exists():
                log_callback(f"Convertendo {module_name}...")
                cmd = [sys.executable, str(conv_script), str(src_nso), str(out_elf)]
                res = subprocess.run(cmd, capture_output=True, text=True)
                if res.stdout:
                    log_callback(res.stdout)
                if res.stderr:
                    log_callback(res.stderr)

        if self.main_elf.exists():
            return True, "Conversão de NSO para ELF concluída com sucesso!"
        return False, "Falha na conversão: targets/exefs/main.elf não foi gerado."

    def launch_game(self) -> Tuple[bool, str]:
        """Inicia o executável nativo cereza-game gravando logs em logs/."""
        if not self.cereza_bin.exists():
            return False, (
                "O binário nativo build/cereza-game não foi encontrado.\n"
                "Execute: python3 tools/build/build_game.py"
            )

        if not self.main_elf.exists():
            return False, (
                "O arquivo targets/exefs/main.elf não foi encontrado.\n"
                "Converta os NSOs do jogo para ELF antes de jogar."
            )

        logs_dir = self.root_dir / "logs"
        logs_dir.mkdir(parents=True, exist_ok=True)
        game_log = logs_dir / "game.log"

        env = os.environ.copy()
        if self.romfs_dir.exists():
            env["WT_ROMFS"] = str(self.romfs_dir)
        env["WT_TRACE"] = str(logs_dir / "boot_trace.txt")

        log_fp = open(game_log, "w", encoding="utf-8")
        cmd = [str(self.cereza_bin), str(self.main_elf)]
        subprocess.Popen(cmd, cwd=str(self.root_dir), env=env, stdout=log_fp, stderr=subprocess.STDOUT)
        return True, f"Jogo iniciado com sucesso! Logs gravados em: {game_log}"
