"""Folha de estilos global (QSS) montada a partir da paleta."""
from .palette import MONO, SERIF, THEME_COLORS


def get_application_stylesheet() -> str:
    """Gera a folha de estilos global do aplicativo em Qt Style Sheet (QSS)."""
    c = THEME_COLORS
    return f"""
        QWidget {{
            background: transparent;
            color: {c['ink']};
            font-family: {SERIF};
        }}
        QMainWindow {{ background-color: {c['bg_base']}; }}
        QDialog, QMessageBox {{ background-color: {c['bg_base']}; }}
        QToolTip {{
            background-color: {c['brush']};
            color: #ffffff;
            border: none;
            padding: 5px 8px;
        }}

        QGroupBox {{
            border: 1px solid {c['border_subtle']};
            border-radius: 12px;
            margin-top: 18px;
            padding: 20px 14px 14px 14px;
            background-color: rgba(246, 242, 238, 150);
        }}
        QGroupBox::title {{
            subcontrol-origin: margin;
            subcontrol-position: top left;
            left: 16px;
            padding: 0 8px;
            color: {c['heading']};
            font-size: 17px;
        }}

        QPushButton {{
            background-color: {c['brush']};
            color: #ffffff;
            border: 2px solid {c['brush']};
            border-radius: 15px;
            padding: 6px 20px;
        }}
        QPushButton:hover {{ background-color: {c['brush_hover']}; border-color: {c['brush_hover']}; }}
        QPushButton:focus {{ background-color: {c['brush_dark']}; border-color: {c['teal_dark']}; }}
        QPushButton:pressed {{ background-color: {c['brush_dark']}; }}
        QPushButton:disabled {{ background-color: {c['bg_elevated']}; border-color: {c['bg_elevated']}; color: {c['text_muted']}; }}

        QComboBox, QLineEdit, QSpinBox {{
            background-color: {c['bg_input']};
            border: 1px solid {c['border_card']};
            border-radius: 8px;
            padding: 5px 10px;
            color: {c['ink']};
            selection-background-color: {c['brush']};
            selection-color: #ffffff;
        }}
        QComboBox:focus, QLineEdit:focus {{ border: 2px solid {c['brush']}; padding: 4px 9px; }}
        QComboBox::drop-down {{ border: none; width: 26px; }}
        QComboBox QAbstractItemView {{
            background-color: {c['bg_input']};
            color: {c['ink']};
            border: 1px solid {c['border_card']};
            selection-background-color: {c['brush']};
            selection-color: #ffffff;
            outline: none;
        }}

        QCheckBox {{ spacing: 10px; }}
        QCheckBox:disabled {{ color: {c['text_muted']}; }}
        QCheckBox:focus {{ color: {c['heading']}; }}
        QCheckBox::indicator {{
            width: 16px; height: 16px;
            border-radius: 9px;
            border: 2px solid {c['border_card']};
            background-color: {c['bg_elevated']};
        }}
        QCheckBox::indicator:checked {{ background-color: {c['brush']}; border-color: {c['brush']}; }}
        QCheckBox::indicator:focus {{ border-color: {c['brush']}; }}
        QCheckBox::indicator:disabled {{ border-color: {c['border_subtle']}; background-color: {c['bg_base']}; }}

        QTextEdit, QPlainTextEdit {{
            background-color: {c['bg_console']};
            border: 1px solid {c['border_card']};
            border-radius: 10px;
            color: {c['console_text']};
            font-family: {MONO};
            font-size: 12px;
            padding: 8px;
            selection-background-color: {c['brush']};
            selection-color: #ffffff;
        }}
        QTextEdit:focus, QPlainTextEdit:focus {{ border: 2px solid {c['brush']}; padding: 7px; }}

        QStatusBar {{ background: transparent; }}
        QStatusBar QLabel {{ color: {c['text_muted']}; font-size: 14px; padding: 0 16px; }}
        QScrollBar:vertical {{ border: none; background: transparent; width: 10px; }}
        QScrollBar::handle:vertical {{ background: {c['border_card']}; min-height: 24px; border-radius: 5px; }}
        QScrollBar::handle:vertical:hover {{ background: {c['brush']}; }}
        QScrollBar:horizontal {{ border: none; background: transparent; height: 10px; }}
        QScrollBar::handle:horizontal {{ background: {c['border_card']}; min-width: 24px; border-radius: 5px; }}
        QScrollBar::handle:horizontal:hover {{ background: {c['brush']}; }}
        QScrollBar::add-line, QScrollBar::sub-line {{ height: 0; width: 0; }}
    """
