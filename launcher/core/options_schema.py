"""Opções que o jogo tem de verdade hoje, na mesma ordem e com os mesmos valores do menu F1 (src/runtime/pcmenu.c).

Esta lista é a fonte do launcher: a aba Gráficos é montada a partir dela. Uma opção que o motor (cvk) ainda não tem
(FSR 3, DLSS, geração de quadros, HDR, film grain) fica de fora; entra aqui e em `k_tabs` do pcmenu.c quando existir.
`tools/qa/options_sync.py` compara as duas listas (chaves, páginas e valores) e falha se divergirem.
"""
from dataclasses import dataclass
from typing import Dict, List, Tuple


@dataclass(frozen=True)
class Choice:
    value: str      # o texto gravado no graphics.ini
    label: str      # o texto mostrado no launcher


@dataclass(frozen=True)
class Option:
    key: str                    # chave do graphics.ini ('size' grava width e height)
    label: str
    page: str                   # display | graphics | input (as páginas do menu F1)
    choices: Tuple[Choice, ...]
    default: str
    help: str = ""


def _c(*pairs: Tuple[str, str]) -> Tuple[Choice, ...]:
    return tuple(Choice(v, l) for v, l in pairs)


PAGE_TITLES = {"display": "Tela", "graphics": "Imagem", "input": "Controles"}

OPTIONS: Tuple[Option, ...] = (
    # ---- Tela
    Option("window", "Modo de janela", "display",
           _c(("windowed", "Janela"), ("borderless", "Sem bordas"), ("fullscreen", "Tela cheia")), "windowed",
           "Sem bordas e tela cheia cobrem o monitor onde a janela está."),
    Option("size", "Tamanho da janela", "display",
           _c(("1280x720", "1280 × 720"), ("1600x900", "1600 × 900"), ("1920x1080", "1920 × 1080"),
              ("2560x1440", "2560 × 1440"), ("3840x2160", "3840 × 2160")), "1280x720",
           "O tamanho no modo janela. O jogo é desenhado na resolução interna e mostrado neste tamanho."),
    Option("vsync", "Sincronia vertical", "display",
           _c(("auto", "Automática"), ("display", "Taxa do monitor"), ("clock", "Relógio interno"), ("off", "Desligada"),
              ("on", "Ligada (FIFO)"), ("mailbox", "Mailbox")), "auto",
           "Automática: trava em monitor de 60/120/240 Hz; senão usa o relógio interno de 60 Hz."),
    Option("cutscene_fps", "Quadros nas cenas", "display", _c(("30", "30 fps"), ("60", "60 fps")), "30",
           "Título, menus e cenas a 30 fps como no console, ou a 60 como no jogo."),
    Option("frame_rate", "Taxa de quadros (experimental)", "display",
           _c(("60", "60 fps"), ("90", "90 fps"), ("120", "120 fps")), "60",
           "Acima de 60 é experimental: alguns efeitos e contagens podem rodar mais rápido. Vale no próximo início."),
    Option("aspect", "Ajuste da imagem", "display", _c(("keep", "Manter proporção"), ("stretch", "Esticar")), "keep",
           "Manter: barras pretas numa janela de outro formato. Esticar: preenche a janela."),
    Option("aspect_ratio", "Proporção", "display", _c(("16:9", "Fixa 16:9"), ("auto", "Livre (formato da janela)")), "16:9",
           "Livre mostra mais nas laterais (ou em cima e embaixo). Vale no próximo início."),
    Option("hud_area", "Layout da interface", "display", _c(("screen", "Bordas da tela"), ("16:9", "Centralizada")), "screen",
           "Com proporção mais larga que 16:9: interface nas bordas da tela ou numa área 16:9 no centro."),
    # ---- Imagem
    Option("resolution_scale", "Resolução interna", "graphics",
           _c(("0.4", "360p"), ("0.5", "450p"), ("0.6", "540p"), ("0.75", "675p"), ("0.8", "720p"), ("1.0", "900p (original)"),
              ("1.2", "1080p"), ("1.6", "1440p"), ("2.0", "1800p"), ("2.4", "2160p"), ("3.0", "2700p")), "1.0",
           "O tamanho em que o jogo é desenhado. Vale no próximo início."),
    Option("scaling_filter", "Filtro de escala", "graphics",
           _c(("bilinear", "Bilinear"), ("nearest", "Nearest"), ("bicubic", "Bicúbico"), ("zero_tangent", "Zero tangent"),
              ("bspline", "B-spline"), ("mitchell", "Mitchell"), ("gaussian", "Gaussiano"), ("lanczos", "Lanczos"),
              ("area", "Area"), ("fsr1", "FSR 1")), "bilinear",
           "Como a imagem do jogo é ampliada até a janela. FSR 1 usa EASU e nitidez RCAS."),
    Option("sharpness", "Nitidez", "graphics",
           _c(("0", "Desligada"), ("20", "20 %"), ("40", "40 %"), ("60", "60 %"), ("80", "80 %"), ("100", "100 %")), "0",
           "Nitidez RCAS da AMD, quando o filtro de escala é FSR 1."),
    Option("antialiasing", "Anti-aliasing", "graphics", _c(("off", "Desligado"), ("fxaa", "FXAA"), ("smaa", "SMAA 1x")), "off",
           "Suaviza serrilhados na resolução do jogo, antes de ampliar. FXAA é leve; SMAA é mais nítido."),
    Option("model_lod", "Detalhe dos modelos", "graphics", _c(("game", "Do jogo"), ("highest", "Máximo")), "game",
           "Máximo: modelos mantêm o detalhe mais fino a qualquer distância."),
    # ---- Controles (o menu F1 tem só esta; button_prompts, swap_confirm e o rebind por personagem são do Bayonetta 3 e não fazem nada no Cereza)
    Option("layout", "Botões de face", "input",
           _c(("auto", "Automático"), ("positional", "Posição (como no Switch)"), ("labels", "Letra impressa")), "auto",
           "Posição: o botão da direita age como A. Letra impressa: o botão marcado A (Cross no PlayStation)."),
)

# Só do launcher: um perfil que fixa escala, filtro e sincronia para GPUs fracas (profile = low no graphics.ini).
PROFILE = Option("profile", "Perfil", "graphics", _c(("custom", "Personalizado"), ("low", "Baixo consumo")), "custom",
                 "Baixo consumo fixa a resolução, a sincronia e o filtro para GPUs fracas.")

# Chaves que versões antigas do launcher gravaram no fim do graphics.ini e que o jogo não lê.
LEGACY_KEYS = ("window_mode", "target_fps", "vram_profile")
# Chaves de recursos que o motor ainda não tem: se estiverem ligadas no arquivo, o launcher as desliga ao salvar.
UNSUPPORTED_OFF = {"upscaler": "off", "frame_generation": "off"}

BY_KEY: Dict[str, Option] = {o.key: o for o in OPTIONS}

# Aba Controles do launcher: [general] do controllers.ini (o que o jogo lê em nnpad_sdl.c). 'layout' é o mesmo do menu F1.
CONTROLLER_OPTIONS: Tuple[Option, ...] = (
    Option("input", "Dispositivos de entrada", "input",
           _c(("both", "Teclado e controle"), ("keyboard", "Só teclado e mouse"), ("controller", "Só controle")), "both",
           "Só controle ignora o teclado e o mouse; só teclado ignora os controles."),
    BY_KEY["layout"],
    Option("rumble", "Vibração", "input", _c(("on", "Ligada"), ("off", "Desligada")), "on", "Vibração dos controles."),
    Option("deadzone", "Zona morta dos direcionais", "input",
           _c(("0.05", "5 %"), ("0.10", "10 % (padrão)"), ("0.15", "15 %"), ("0.20", "20 %"), ("0.25", "25 %")), "0.10",
           "Quanto o direcional precisa se mover antes de contar. Aumente se o personagem anda sozinho."),
)


def launcher_options(page: str) -> List[Option]:
    """As opções de uma página que o launcher edita (a página de controles tem aba própria)."""
    return [o for o in OPTIONS if o.page == page]
