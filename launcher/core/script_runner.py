"""Executa scripts bash do projeto (testes, build, auditoria) de forma assíncrona."""
from pathlib import Path
from typing import List, Optional

from PyQt6.QtCore import QObject, QProcess, pyqtSignal

from .logger import get_logger

log = get_logger("ScriptRunner")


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
            log.warning("Encerrando processo anterior em execução antes de iniciar novo script.")
            self.process.kill()

        self.process = QProcess(self)
        self.process.readyReadStandardOutput.connect(self._handle_stdout)
        self.process.readyReadStandardError.connect(self._handle_stderr)
        self.process.finished.connect(self._handle_finished)

        script_path = str(root_dir / cmd_args[0])
        args = [script_path] + cmd_args[1:]
        log.info(f"Executando script assíncrono: bash {' '.join(args)}")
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
        if exit_code == 0:
            log.info(f"Processo finalizado com sucesso (código {exit_code}).")
        else:
            log.warning(f"Processo finalizado com código de encerramento: {exit_code}")
        self.finished.emit(exit_code)
