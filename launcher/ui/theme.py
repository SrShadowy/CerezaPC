"""Definição de tema visual, paleta de cores e folhas de estilo (QSS) para o Launcher."""

THEME_COLORS = {
    "bg_base": "#16151d",
    "bg_surface": "#1e1b29",
    "bg_elevated": "#242033",
    "bg_input": "#252136",
    "bg_console": "#121017",
    "border_subtle": "#312b45",
    "border_focus": "#5d448a",
    "border_card": "#3c3454",
    "text_primary": "#e4e2ed",
    "text_secondary": "#a59fb8",
    "text_muted": "#908caa",
    "accent_primary": "#7033a8",
    "accent_hover": "#833cc4",
    "accent_purple": "#c4a7e7",
    "accent_rose": "#ebbcba",
    "status_ok": "#a6da95",
    "status_warn": "#eed49f",
    "status_error": "#ed8796",
}

WINDOW_MIN_WIDTH = 780
WINDOW_MIN_HEIGHT = 560


def get_application_stylesheet() -> str:
    """Gera a folha de estilos global do aplicativo em Qt Style Sheet (QSS)."""
    c = THEME_COLORS
    return f"""
        QMainWindow, QWidget {{
            background-color: {c['bg_base']};
            color: {c['text_primary']};
            font-family: 'Segoe UI', 'Ubuntu', 'Helvetica Neue', sans-serif;
            font-size: 13px;
        }}
        QTabWidget::pane {{
            border: 1px solid {c['border_subtle']};
            background-color: {c['bg_surface']};
            border-radius: 6px;
        }}
        QTabBar::tab {{
            background-color: {c['bg_elevated']};
            color: {c['text_secondary']};
            padding: 10px 22px;
            margin-right: 4px;
            border-top-left-radius: 6px;
            border-top-right-radius: 6px;
            font-weight: bold;
        }}
        QTabBar::tab:selected {{
            background-color: #4b3670;
            color: #ffffff;
            border-bottom: 2px solid {c['accent_purple']};
        }}
        QGroupBox {{
            border: 1px solid {c['border_card']};
            border-radius: 6px;
            margin-top: 14px;
            padding-top: 16px;
            font-weight: bold;
            color: {c['accent_purple']};
        }}
        QPushButton {{
            background-color: #3e2e5c;
            border: 1px solid {c['border_focus']};
            color: #ffffff;
            padding: 8px 18px;
            border-radius: 5px;
            font-weight: bold;
        }}
        QPushButton:hover {{
            background-color: #553e7d;
            border-color: #7b5bb5;
        }}
        QPushButton:pressed {{
            background-color: #32254a;
        }}
        QPushButton#playBtn {{
            background-color: {c['accent_primary']};
            border: 2px solid #9c55e6;
            padding: 14px 28px;
            font-size: 15px;
            border-radius: 6px;
        }}
        QPushButton#playBtn:hover {{
            background-color: {c['accent_hover']};
            border-color: #b57bf2;
        }}
        QComboBox, QLineEdit {{
            background-color: {c['bg_input']};
            border: 1px solid #443c5e;
            border-radius: 4px;
            padding: 6px 10px;
            color: #ffffff;
        }}
        QComboBox:focus, QLineEdit:focus {{
            border: 1px solid {c['accent_purple']};
        }}
        QComboBox::drop-down {{
            border: none;
            width: 24px;
        }}
        QCheckBox {{
            color: {c['text_primary']};
            spacing: 8px;
        }}
        QCheckBox::indicator {{
            width: 18px;
            height: 18px;
            border-radius: 3px;
            border: 1px solid #5d448a;
            background-color: {c['bg_input']};
        }}
        QCheckBox::indicator:checked {{
            background-color: #7033a8;
            border-color: {c['accent_purple']};
        }}
        QTextEdit {{
            background-color: {c['bg_console']};
            border: 1px solid {c['border_subtle']};
            border-radius: 4px;
            color: #8be9fd;
            font-family: 'JetBrains Mono', 'Fira Code', 'Monospace', monospace;
            font-size: 12px;
            padding: 8px;
        }}
        QScrollBar:vertical {{
            border: none;
            background: {c['bg_base']};
            width: 10px;
            border-radius: 5px;
        }}
        QScrollBar::handle:vertical {{
            background: #3e3852;
            min-height: 20px;
            border-radius: 5px;
        }}
        QScrollBar::handle:vertical:hover {{
            background: #5c5278;
        }}
    """
