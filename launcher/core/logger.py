"""launcher/core/logger.py — Sistema de logs unificado com níveis para o Launcher CerezaPC."""
import logging
import os
from pathlib import Path
import sys
from typing import Optional
from PyQt6.QtCore import QObject, pyqtSignal


class QtLogBridge(QObject):
    """Ponte de comunicação para emitir sinais Qt quando um log for gerado."""
    log_received = pyqtSignal(str, str, str)  # timestamp, level, formatted_message


_qt_bridge: Optional[QtLogBridge] = None


def get_qt_bridge() -> QtLogBridge:
    """Retorna a instância global da ponte Qt para conexão com a interface gráfica."""
    global _qt_bridge
    if _qt_bridge is None:
        _qt_bridge = QtLogBridge()
    return _qt_bridge


class QtLogHandler(logging.Handler):
    """Handler customizado que encaminha registros de log para o QtLogBridge."""

    def __init__(self, bridge: QtLogBridge):
        super().__init__()
        self.bridge = bridge

    def emit(self, record: logging.LogRecord):
        try:
            msg = self.format(record)
            level = record.levelname
            timestamp = self.formatter.formatTime(record, "%H:%M:%S") if self.formatter else ""
            self.bridge.log_received.emit(timestamp, level, msg)
        except Exception:
            self.handleError(record)


def setup_logger(root_dir: Path, level_str: str = "INFO") -> logging.Logger:
    """Configura o logger raiz do launcher com saída para console, arquivo e Qt."""
    logs_dir = root_dir / "logs"
    logs_dir.mkdir(parents=True, exist_ok=True)
    log_file = logs_dir / "launcher.log"

    logger = logging.getLogger("CerezaPC")
    numeric_level = getattr(logging, level_str.upper(), logging.INFO)
    logger.setLevel(numeric_level)

    # Evita duplicação de handlers caso a função seja chamada múltiplas vezes
    if logger.handlers:
        return logger

    formatter = logging.Formatter(
        fmt="[%(asctime)s] [%(levelname)-7s] [%(name)s] %(message)s",
        datefmt="%Y-%m-%d %H:%M:%S"
    )

    # Handler 1: Console (stdout)
    console_handler = logging.StreamHandler(sys.stdout)
    console_handler.setLevel(numeric_level)
    console_handler.setFormatter(formatter)
    logger.addHandler(console_handler)

    # Handler 2: Arquivo persistente (logs/launcher.log)
    try:
        file_handler = logging.FileHandler(str(log_file), encoding="utf-8", mode="a")
        file_handler.setLevel(logging.DEBUG)  # Arquivo grava sempre a partir de DEBUG
        file_handler.setFormatter(formatter)
        logger.addHandler(file_handler)
    except IOError as e:
        print(f"Aviso: Não foi possível criar arquivo de log em {log_file}: {e}", file=sys.stderr)

    # Handler 3: Ponte Qt para UI
    qt_handler = QtLogHandler(get_qt_bridge())
    qt_handler.setLevel(numeric_level)
    qt_handler.setFormatter(formatter)
    logger.addHandler(qt_handler)

    logger.debug(f"Sistema de logging inicializado. Nível base: {level_str}. Arquivo: {log_file}")
    return logger


def get_logger(module_name: str = "Core") -> logging.Logger:
    """Retorna um logger filho com prefixo CerezaPC.<module_name>."""
    return logging.getLogger(f"CerezaPC.{module_name}")
