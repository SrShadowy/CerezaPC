"""Ponto de entrada oficial do Launcher CerezaPC (Python / PyQt6)."""
from pathlib import Path
import sys

# Garante que a pasta launcher e a raiz estejam no sys.path
LAUNCHER_DIR = Path(__file__).resolve().parent
ROOT_DIR = LAUNCHER_DIR.parent
if str(LAUNCHER_DIR) not in sys.path:
    sys.path.insert(0, str(LAUNCHER_DIR))
if str(ROOT_DIR) not in sys.path:
    sys.path.insert(1, str(ROOT_DIR))

from PyQt6.QtWidgets import QApplication
from ui.theme import get_application_stylesheet
from ui.window import MainWindow


def main():
    """Inicializa a aplicação gráfica PyQt6 com tema escuro e layout limpo."""
    app = QApplication(sys.argv)
    app.setApplicationName("CerezaPC Launcher")
    app.setApplicationDisplayName("CerezaPC")
    app.setStyleSheet(get_application_stylesheet())

    window = MainWindow(root_dir=ROOT_DIR)
    window.show()

    sys.exit(app.exec())


if __name__ == "__main__":
    main()
