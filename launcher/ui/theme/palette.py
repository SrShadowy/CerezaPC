"""Paleta, fontes e medidas do tema (sem lógica de estilo)."""

THEME_COLORS = {
    "bg_base": "#e9e4df",        # pergaminho
    "bg_surface": "#efebe6",
    "bg_elevated": "#e0d9d6",
    "bg_input": "#f6f2ee",
    "bg_console": "#f4f0eb",     # folha clara com tinta escura
    "border_subtle": "#d3c9c6",
    "border_card": "#b9aeb0",
    "ink": "#5b4f50",
    "text_primary": "#5b4f50",
    "text_secondary": "#706061",
    "text_muted": "#9a8f90",
    "heading": "#58687f",        # títulos em azul-ardósia
    "brush": "#51657e",          # pincelada da seleção
    "brush_hover": "#61799a",
    "brush_dark": "#3f5168",
    "teal": "#8bb8ae",           # folhagem aquarelada
    "teal_dark": "#5f9a96",
    "red": "#d4503e",            # acento vermelho (o "Auto" do jogo)
    "console_text": "#4a3f41",
    "console_muted": "#a29798",
    "status_ok": "#4d8a82",
    "status_warn": "#8a6d3b",
    "status_error": "#c0412f",
}

# Marcellus é a fonte dos menus do jogo (OFL, já no repositório); o resto cai em serifas do sistema.
SERIF = "'Marcellus', 'Noto Serif', 'Liberation Serif', 'DejaVu Serif', serif"
MONO = "'JetBrains Mono', 'Fira Code', 'DejaVu Sans Mono', monospace"

BODY_FONT_PX = 15          # tamanho base; não vai no QSS para não anular os títulos (setFont)
WINDOW_MIN_WIDTH = 980
WINDOW_MIN_HEIGHT = 660
