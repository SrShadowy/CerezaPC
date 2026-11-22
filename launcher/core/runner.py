"""Lógica de execução de processos, verificação de binários e rotinas de build/QA."""
import os
from pathlib import Path
import subprocess
import sys
from typing import Callable, Optional, Tuple, List
from PyQt6.QtCore import QObject, QProcess, pyqtSignal

from .logger import get_logger

log = get_logger("Runner")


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
            log.debug(f"Verificação de dump: {self.main_elf} [PRESENTE]")
        else:
            dump_ok = False
            dump_msg = "Dump do Jogo: ⚠️ ELFs não encontrados. Converta os NSOs."
            log.debug(f"Verificação de dump: {self.main_elf} [AUSENTE]")

        if self.cereza_bin.exists():
            bin_ok = True
            bin_msg = "Binário Nativo: ✅ Pronto para execução (build/cereza-game)!"
            log.debug(f"Verificação de binário: {self.cereza_bin} [PRESENTE]")
        else:
            bin_ok = False
            bin_msg = "Binário Nativo: ⚪ Aguardando compilação (build/cereza-game)."
            log.debug(f"Verificação de binário: {self.cereza_bin} [AUSENTE]")

        return dump_ok, dump_msg, bin_ok, bin_msg

    def convert_nso(
        self,
        dump_dir: Path,
        log_callback: Callable[[str], None]
    ) -> Tuple[bool, str]:
        """Converte NSOs da pasta do dump para ELFs em targets/exefs/."""
        log.info(f"Iniciando conversão NSO -> ELF a partir de: {dump_dir}")
        exefs_src = dump_dir / "exefs" if (dump_dir / "exefs").exists() else dump_dir
        main_nso = exefs_src / "main"

        if not main_nso.exists():
            err_msg = f"Arquivo 'main' não encontrado em: {exefs_src}"
            log.error(err_msg)
            return False, err_msg

        conv_script = self.root_dir / "tools" / "extract" / "nso2elf.py"
        self.exefs_dir.mkdir(parents=True, exist_ok=True)

        for module_name in ["rtld", "sdk", "main"]:
            src_nso = exefs_src / module_name
            out_elf = self.exefs_dir / f"{module_name}.elf"
            if src_nso.exists():
                log.info(f"Convertendo módulo NSO: {module_name} -> {out_elf.name}")
                log_callback(f"Convertendo {module_name}...")
                cmd = [sys.executable, str(conv_script), str(src_nso), str(out_elf)]
                res = subprocess.run(cmd, capture_output=True, text=True)
                if res.stdout:
                    log_callback(res.stdout)
                    log.debug(f"[{module_name}] stdout: {res.stdout.strip()}")
                if res.stderr:
                    log_callback(res.stderr)
                    log.warning(f"[{module_name}] stderr: {res.stderr.strip()}")

        if self.main_elf.exists():
            succ_msg = "Conversão de NSO para ELF concluída com sucesso!"
            log.info(succ_msg)
            return True, succ_msg

        fail_msg = "Falha na conversão: targets/exefs/main.elf não foi gerado."
        log.error(fail_msg)
        return False, fail_msg

    def launch_game(self) -> Tuple[bool, str]:
        """Inicia o executável nativo cereza-game gravando logs em logs/."""
        log.info("Solicitação de início de jogo recebida.")
        if not self.cereza_bin.exists():
            msg = (
                "O binário nativo build/cereza-game não foi encontrado.\n"
                "Execute: python3 tools/build/build_game.py"
            )
            log.error(msg)
            return False, msg

        if not self.main_elf.exists():
            msg = (
                "O arquivo targets/exefs/main.elf não foi encontrado.\n"
                "Converta os NSOs do jogo para ELF antes de jogar."
            )
            log.error(msg)
            return False, msg

        logs_dir = self.root_dir / "logs"
        logs_dir.mkdir(parents=True, exist_ok=True)
        game_log = logs_dir / "game.log"

        env = os.environ.copy()
        env["WT_VOLUME"] = "100"
        env["WT_VK_ASTC_BC"] = "0"
        env["WT_OPUS_DLL"] = "libopus.so.0"
        if self.romfs_dir.exists():
            env["WT_ROMFS"] = str(self.romfs_dir)
            log.info(f"Configurado WT_ROMFS={self.romfs_dir}")
        trace_path = logs_dir / "boot_trace.txt"
        env["WT_TRACE"] = str(trace_path)
        log.info(f"Configurado WT_TRACE={trace_path}")

        cmd = [str(self.cereza_bin), str(self.main_elf)]
        log.info(f"Disparando subprocesso: {' '.join(cmd)}")
        log.info(f"Redirecionando stdout/stderr do jogo para: {game_log}")

        try:
            log_fp = open(game_log, "w", encoding="utf-8")
            proc = subprocess.Popen(
                cmd,
                cwd=str(self.root_dir),
                env=env,
                stdout=log_fp,
                stderr=subprocess.STDOUT
            )
            log.info(f"Jogo iniciado com PID: {proc.pid}")
            return True, f"Jogo iniciado com sucesso! PID={proc.pid} | Logs em: {game_log}"
        except Exception as e:
            err_msg = f"Falha ao disparar processo do jogo: {e}"
            log.critical(err_msg)
            return False, err_msg
