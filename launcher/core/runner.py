"""Verificação de binários, conversão NSO -> ELF e lançamento do jogo."""
import os
from pathlib import Path
import subprocess
import sys
from typing import Callable, Optional, Tuple

from .i18n import tr
from .launch_options import LaunchOptions, build_launch
from .logger import get_logger

log = get_logger("Runner")


def find_game_binary(root_dir: Path) -> Path:
    """O executável do jogo: no pacote Windows (dist) bin/cereza-game.exe; no repositório build-win/cereza-game.exe no
    Windows e build/cereza-game no Linux / macOS. Sem nenhum, o primeiro candidato (as mensagens dizem qual falta)."""
    if os.name == "nt":
        candidates = (root_dir / "bin" / "cereza-game.exe", root_dir / "build-win" / "cereza-game.exe")
    else:
        candidates = (root_dir / "build" / "cereza-game",)
    for path in candidates:
        if path.exists():
            return path
    return candidates[0]


def open_with_system(path) -> None:
    """Abre um arquivo no programa padrão do sistema (Windows: associação do arquivo; macOS: open; Linux: xdg-open)."""
    if os.name == "nt":
        os.startfile(str(path))
    elif sys.platform == "darwin":
        subprocess.Popen(["open", str(path)])
    else:
        subprocess.Popen(["xdg-open", str(path)])


class GameRunner:
    """Controlador funcional de lançamento e preparação do jogo."""

    def __init__(self, root_dir: Path):
        self.root_dir = root_dir
        self.exefs_dir = self.root_dir / "targets" / "exefs"
        self.main_elf = self.exefs_dir / "main.elf"
        self.cereza_bin = find_game_binary(self.root_dir)
        self.cereza_rel = self.cereza_bin.relative_to(self.root_dir).as_posix()      # for the messages
        self.romfs_dir = self.root_dir / "targets" / "romfs"
        self.game_proc: Optional[subprocess.Popen] = None

    def check_status(self) -> Tuple[bool, str, bool, str]:
        """Retorna tupla indicando presença dos ELFs e do binário nativo com mensagens."""
        if self.main_elf.exists():
            dump_ok = True
            dump_msg = tr("Game dump: ✔ ELFs ready in targets/exefs/")
            log.debug(f"Verificação de dump: {self.main_elf} [PRESENTE]")
        else:
            dump_ok = False
            dump_msg = tr("Game dump: ✘ ELFs not found. Convert the NSOs.")
            log.debug(f"Verificação de dump: {self.main_elf} [AUSENTE]")

        if self.cereza_bin.exists():
            bin_ok = True
            bin_msg = tr("Native binary: ✔ Ready to run ({path}).", path=self.cereza_rel)
            log.debug(f"Verificação de binário: {self.cereza_bin} [PRESENTE]")
        else:
            bin_ok = False
            bin_msg = tr("Native binary: ✘ Waiting for a build ({path}).", path=self.cereza_rel)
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
            err_msg = tr("File 'main' not found in: {path}", path=exefs_src)
            log.error(err_msg)
            return False, err_msg

        conv_script = self.root_dir / "tools" / "extract" / "nso2elf.py"
        self.exefs_dir.mkdir(parents=True, exist_ok=True)

        for module_name in ["rtld", "sdk", "main"]:
            src_nso = exefs_src / module_name
            out_elf = self.exefs_dir / f"{module_name}.elf"
            if src_nso.exists():
                log.info(f"Convertendo módulo NSO: {module_name} -> {out_elf.name}")
                log_callback(tr("Converting {module}...", module=module_name))
                cmd = [sys.executable, str(conv_script), str(src_nso), str(out_elf)]
                res = subprocess.run(cmd, capture_output=True, text=True)
                if res.stdout:
                    log_callback(res.stdout)
                    log.debug(f"[{module_name}] stdout: {res.stdout.strip()}")
                if res.stderr:
                    log_callback(res.stderr)
                    log.warning(f"[{module_name}] stderr: {res.stderr.strip()}")

        if self.main_elf.exists():
            succ_msg = tr("NSO to ELF conversion finished successfully!")
            log.info(succ_msg)
            return True, succ_msg

        fail_msg = tr("Conversion failed: targets/exefs/main.elf was not created.")
        log.error(fail_msg)
        return False, fail_msg

    def is_running(self) -> bool:
        """True enquanto o processo do jogo iniciado por este launcher estiver vivo."""
        return self.game_proc is not None and self.game_proc.poll() is None

    def launch_game(self, opts: Optional[LaunchOptions] = None) -> Tuple[bool, str]:
        """Inicia o executável nativo cereza-game (com as opções de lançamento) gravando logs em logs/."""
        log.info("Solicitação de início de jogo recebida.")
        if not self.cereza_bin.exists():
            msg = tr("The native binary {path} was not found.\nRun: python3 tools/build/build_game.py", path=self.cereza_rel)
            log.error(msg)
            return False, msg

        if not self.main_elf.exists():
            msg = tr("The file targets/exefs/main.elf was not found.\nConvert the game's NSOs to ELF before playing.")
            log.error(msg)
            return False, msg

        if not self.romfs_dir.exists() and not os.environ.get("WT_ROMFS") and not (opts and "WT_ROMFS=" in opts.extra_env):
            msg = f"Pasta targets/romfs não encontrada ou link quebrado ({self.romfs_dir}). Verifique se o disco do dump está montado."
            log.error(msg)
            return False, msg

        logs_dir = self.root_dir / "logs"
        logs_dir.mkdir(parents=True, exist_ok=True)
        game_log = logs_dir / "game.log"

        env = os.environ.copy()
        env["WT_VOLUME"] = "100"
        if os.name != "nt":
            env["WT_OPUS_DLL"] = "libopus.so.0"      # Windows: the runtime's default, libopus-0.dll beside the .exe
        if self.romfs_dir.exists():
            env["WT_ROMFS"] = str(self.romfs_dir)
            log.info(f"Configurado WT_ROMFS={self.romfs_dir}")
        trace_path = logs_dir / "boot_trace.txt"
        env["WT_TRACE"] = str(trace_path)
        log.info(f"Configurado WT_TRACE={trace_path}")
        infos_path = logs_dir / "infos.txt"
        env["CEREZA_INFOS_FILE"] = str(infos_path)
        log.info(f"Configurado CEREZA_INFOS_FILE={infos_path}")

        game_cmd = [str(self.cereza_bin), str(self.main_elf)]
        cmd, extra_env = build_launch(opts or LaunchOptions(), game_cmd)
        env.update(extra_env)
        for key, value in extra_env.items():
            log.info(f"Ambiente de lançamento: {key}={value}")
        log.info(f"Disparando subprocesso: {' '.join(cmd)}")
        log.info(f"Redirecionando stdout/stderr do jogo para: {game_log}")

        try:
            with open(game_log, "w", encoding="utf-8") as log_fp:
                proc = subprocess.Popen(
                    cmd,
                    cwd=str(self.root_dir),
                    env=env,
                    stdout=log_fp,
                    stderr=subprocess.STDOUT
                )
            self.game_proc = proc
            log.info(f"Jogo iniciado com PID: {proc.pid}")
            return True, tr("Game started! PID={pid} | Logs in: {path}", pid=proc.pid, path=game_log)
        except Exception as e:
            err_msg = tr("Failed to start the game process: {error}", error=e)
            log.critical(err_msg)
            return False, err_msg
