"""Idioma da interface do launcher: um arquivo JSON por idioma em launcher/locales/ (en.json é o padrão).

O texto da interface é escrito em inglês no código e passa por `tr()`; cada arquivo traduz pelo texto em inglês:

    {"language": "Português (Brasil)", "strings": {"Save Graphics Settings": "Salvar Configurações Gráficas"}}

O que faltar no arquivo aparece em inglês. Para um idioma novo basta copiar en.json para <código>.json e traduzir os
valores; o seletor da aba Preparativos o encontra sozinho. O idioma é escolhido no boot e vale para a sessão inteira.
Os logs (logs/launcher.log) ficam como estão: são para quem desenvolve.
"""
import json
from pathlib import Path
from typing import Dict

from .logger import get_logger

log = get_logger("i18n")

DEFAULT_LANGUAGE = "en"
LOCALES_DIR = Path(__file__).resolve().parents[1] / "locales"


def _read_locale(path: Path) -> dict:
    """Um arquivo de idioma; arquivo quebrado vira vazio (com aviso) para não impedir o launcher de abrir."""
    try:
        data = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, ValueError) as exc:
        log.warning(f"Arquivo de idioma ignorado ({path.name}): {exc}")
        return {}
    if not isinstance(data, dict) or not isinstance(data.get("strings", {}), dict):
        log.warning(f"Arquivo de idioma ignorado ({path.name}): formato inesperado.")
        return {}
    return data


def _find_languages() -> Dict[str, str]:
    """Código (nome do arquivo) -> nome mostrado no seletor, no próprio idioma; o inglês sempre existe."""
    found = {DEFAULT_LANGUAGE: "English"}
    for path in sorted(LOCALES_DIR.glob("*.json")):
        data = _read_locale(path)
        if data:
            found[path.stem] = str(data.get("language", path.stem))
    return found


LANGUAGES: Dict[str, str] = _find_languages()

_current = DEFAULT_LANGUAGE
_strings: Dict[str, str] = {}


def set_language(code: str) -> str:
    """Escolhe o idioma da sessão; um código desconhecido cai no inglês. Devolve o código em uso."""
    global _current, _strings
    if code not in LANGUAGES:
        log.warning(f"Idioma desconhecido '{code}'; usando '{DEFAULT_LANGUAGE}'.")
        code = DEFAULT_LANGUAGE
    _current = code
    _strings = _read_locale(LOCALES_DIR / f"{code}.json").get("strings", {})
    log.info(f"Idioma da interface: {code} ({LANGUAGES[code]}, {len(_strings)} textos)")
    return code


def language() -> str:
    """O código do idioma em uso (o nome do arquivo em locales/, ex.: en, pt_BR)."""
    return _current


def tr(text: str, **fields) -> str:
    """O texto no idioma em uso; `fields` preenche os {campos} do texto (como str.format)."""
    out = _strings.get(text) or text
    if fields:
        return out.format(**fields)
    return out


def install_qt_translator(app) -> None:
    """Traduz também os textos do próprio Qt (botões Sim/Não, diálogo de arquivos), se a tradução estiver instalada."""
    if _current == DEFAULT_LANGUAGE:
        return
    from PyQt6.QtCore import QLibraryInfo, QTranslator

    translator = QTranslator(app)
    folder = QLibraryInfo.path(QLibraryInfo.LibraryPath.TranslationsPath)
    if translator.load(f"qtbase_{_current}", folder):
        app.installTranslator(translator)
        log.debug(f"Tradução do Qt carregada: qtbase_{_current} ({folder})")
    else:
        log.debug(f"Tradução do Qt qtbase_{_current} não encontrada em {folder}; botões do Qt ficam em inglês.")
