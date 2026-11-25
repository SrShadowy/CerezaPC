"""Montagem de formulários de opções (um combo por opção) a partir de core/options_schema.py."""
from typing import Callable, Dict, Iterable, Tuple

from PyQt6.QtWidgets import QComboBox, QGridLayout, QGroupBox, QLabel

from core.i18n import tr
from core.options_schema import Option

LABEL_COLUMN_PX = 260           # as colunas dos rótulos de todas as seções ficam alinhadas


def make_combo(opt: Option, current: str) -> QComboBox:
    """Um combo com as opções; um valor do arquivo que nenhuma cobre é mantido como está."""
    combo = QComboBox()
    for choice in opt.choices:
        combo.addItem(tr(choice.label), choice.value)
    index = combo.findData(current)
    if index < 0:
        combo.addItem(tr("{value} (from file)", value=current), current)
        index = combo.count() - 1
    combo.setCurrentIndex(index)
    return combo


def make_section(title: str, options: Iterable[Option], value_of: Callable[[str], str]) -> Tuple[QGroupBox, Dict[str, QComboBox]]:
    """Um grupo com rótulo + combo por opção; devolve o grupo e os combos por chave."""
    grp = QGroupBox(title)
    grid = QGridLayout(grp)
    grid.setHorizontalSpacing(16)
    grid.setVerticalSpacing(10)
    grid.setColumnStretch(1, 1)
    grid.setColumnMinimumWidth(0, LABEL_COLUMN_PX)
    combos: Dict[str, QComboBox] = {}
    for row, opt in enumerate(options):
        label = QLabel(tr(opt.label) + ":")
        combo = make_combo(opt, value_of(opt.key))
        label.setToolTip(tr(opt.help))
        combo.setToolTip(tr(opt.help))
        grid.addWidget(label, row, 0)
        grid.addWidget(combo, row, 1)
        combos[opt.key] = combo
    return grp, combos
