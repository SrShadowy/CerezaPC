"""Ponto de entrada oficial do Launcher CerezaPC (Python / PyQt6)."""
from pathlib import Path
import platform
import sys

# Garante que a pasta launcher e a raiz estejam no sys.path
LAUNCHER_DIR = Path(__file__).resolve().parent
ROOT_DIR = LAUNCHER_DIR.parent
if str(LAUNCHER_DIR) not in sys.path:
    sys.path.insert(0, str(LAUNCHER_DIR))
if str(ROOT_DIR) not in sys.path:
    sys.path.insert(1, str(ROOT_DIR))

from PyQt6.QtGui import QFontDatabase
from PyQt6.QtWidgets import QApplication
from core.i18n import install_qt_translator, set_language
from core.launch_options import load_language
from core.logger import setup_logger, get_logger
from ui.theme import BODY_FONT_PX, get_application_stylesheet
from ui.window import MainWindow


def main():
    """Inicializa a aplicação gráfica PyQt6 com tema escuro e layout limpo."""
    logger = setup_logger(ROOT_DIR, level_str="DEBUG")
    logger.info("=== Inicializando CerezaPC Launcher ===")
    logger.info(f"Plataforma do Sistema: {platform.system()} {platform.release()} ({platform.machine()})")
    logger.info(f"Versão Python: {sys.version.split()[0]} | Diretório Raiz: {ROOT_DIR}")

    set_language(load_language(ROOT_DIR / "config"))
    app = QApplication(sys.argv)
    install_qt_translator(app)
    app.setApplicationName("CerezaPC Launcher")
    app.setApplicationDisplayName("CerezaPC")
    font_file = ROOT_DIR / "src" / "runtime" / "third_party" / "Marcellus-pcmenu.ttf"
    if QFontDatabase.addApplicationFont(str(font_file)) < 0:
        logger.warning(f"Fonte Marcellus não carregada ({font_file}); usando serifa do sistema.")
    base_font = app.font()
    base_font.setPixelSize(BODY_FONT_PX)
    app.setFont(base_font)
    app.setStyleSheet(get_application_stylesheet())

    logger.debug("Construindo janela principal do Launcher...")
    window = MainWindow(root_dir=ROOT_DIR)
    window.show()
    logger.info("Janela principal exibida com sucesso.")

    exit_code = app.exec()
    logger.info(f"CerezaPC Launcher encerrado com código: {exit_code}")
    sys.exit(exit_code)


if __name__ == "__main__":
    main()
