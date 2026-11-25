"""Navegação em livro: menu vertical à esquerda (pincelada na seleção) e páginas à direita."""
from typing import List

from PyQt6.QtCore import Qt, QPointF, QRectF, pyqtSignal
from PyQt6.QtGui import QColor, QPainter, QPen
from PyQt6.QtWidgets import (
    QAbstractButton, QHBoxLayout, QLabel, QLineEdit, QPlainTextEdit, QSizePolicy,
    QStackedWidget, QVBoxLayout, QWidget
)

from .brush import brush_path, spaced_font
from .theme import THEME_COLORS as C

MENU_WIDTH = 320
ITEM_HEIGHT = 50


class MenuItem(QAbstractButton):
    """Uma entrada do menu: bolinha + texto; selecionada vira pincelada com a bolinha branca."""
    step_requested = pyqtSignal(int)      # -1 sobe, +1 desce
    enter_requested = pyqtSignal()        # confirmar / ir para a página

    def __init__(self, text: str, seed: int, parent=None):
        super().__init__(parent)
        self.setText(text)
        self.setCheckable(True)
        self.setFocusPolicy(Qt.FocusPolicy.StrongFocus)
        self.setCursor(Qt.CursorShape.PointingHandCursor)
        self.setFixedHeight(ITEM_HEIGHT)
        self.setSizePolicy(QSizePolicy.Policy.Expanding, QSizePolicy.Policy.Fixed)
        self._seed = seed
        self.setFont(spaced_font(self.font(), 1.3, 17))

    def keyPressEvent(self, event):
        key = event.key()
        if key == Qt.Key.Key_Up:
            self.step_requested.emit(-1)
        elif key == Qt.Key.Key_Down:
            self.step_requested.emit(1)
        elif key in (Qt.Key.Key_Right, Qt.Key.Key_Return, Qt.Key.Key_Enter, Qt.Key.Key_Space):
            self.enter_requested.emit()
        else:
            super().keyPressEvent(event)

    def paintEvent(self, event):
        p = QPainter(self)
        p.setRenderHint(QPainter.RenderHint.Antialiasing)
        w, h = self.width(), self.height()
        selected = self.isChecked()
        if selected:
            p.fillPath(brush_path(w - 8, h - 6, self._seed).translated(2, 3), QColor(C["brush"]))
        elif self.hasFocus() or self.underMouse():
            soft = QColor(C["brush"])
            soft.setAlpha(34)
            p.fillPath(brush_path(w - 8, h - 6, self._seed).translated(2, 3), soft)
        cx, cy, r = 34.0, h / 2, 9.0
        if selected:
            p.setPen(Qt.PenStyle.NoPen)
            p.setBrush(QColor("#ffffff"))
            p.drawEllipse(QPointF(cx, cy), r, r)
            p.setBrush(QColor(C["brush"]))
            p.drawEllipse(QPointF(cx, cy), 3.5, 3.5)
        else:
            p.setPen(QPen(QColor(C["border_card"]), 2))
            p.setBrush(QColor(C["bg_elevated"]))
            p.drawEllipse(QPointF(cx, cy), r - 1, r - 1)
        p.setFont(self.font())
        p.setPen(QColor("#ffffff") if selected else QColor(C["ink"]))
        p.drawText(QRectF(56, 0, w - 70, h), Qt.AlignmentFlag.AlignVCenter | Qt.AlignmentFlag.AlignLeft, self.text())


class BookTabs(QWidget):
    """API parecida com a do QTabWidget (addTab, setCurrentWidget...) com o visual do menu do jogo."""
    current_changed = pyqtSignal(int)

    def __init__(self, parent=None):
        super().__init__(parent)
        self._items: List[MenuItem] = []
        self._titles: List[str] = []
        self._descs: List[str] = []

        root = QHBoxLayout(self)
        root.setContentsMargins(0, 0, 0, 0)
        root.setSpacing(0)

        left = QWidget()
        left.setFixedWidth(MENU_WIDTH)
        self._left = QVBoxLayout(left)
        self._left.setContentsMargins(18, 24, 6, 18)
        self._left.setSpacing(2)
        self._menu = QVBoxLayout()
        self._menu.setSpacing(4)
        self._left.addLayout(self._menu)
        self._left.addStretch()
        root.addWidget(left)

        right = QVBoxLayout()
        right.setContentsMargins(16, 30, 36, 14)
        self.lbl_title = QLabel()
        self.lbl_title.setFont(spaced_font(self.font(), 2.0, 28))
        self.lbl_title.setStyleSheet(f"color: {C['ink']};")
        self.lbl_desc = QLabel()
        self.lbl_desc.setFont(spaced_font(self.font(), 0.8, 15))
        self.lbl_desc.setStyleSheet(f"color: {C['heading']};")
        self.stack = QStackedWidget()
        right.addWidget(self.lbl_title)
        right.addWidget(self.lbl_desc)
        right.addSpacing(10)
        right.addWidget(self.stack, 1)
        root.addLayout(right, 1)

    def set_header(self, widget: QWidget):
        """Coloca o cabeçalho (título do jogo) acima do menu."""
        self._left.insertWidget(0, widget)
        self._left.insertSpacing(1, 16)

    def addTab(self, page: QWidget, label: str, description: str = "") -> int:
        index = len(self._items)
        item = MenuItem(label, seed=index * 7 + 3)
        item.clicked.connect(lambda _=False, i=index: self.setCurrentIndex(i))
        item.step_requested.connect(self.step)
        item.enter_requested.connect(self.focus_page)
        self._menu.addWidget(item)
        self._items.append(item)
        self._titles.append(label)
        self._descs.append(description)
        self.stack.addWidget(page)
        if index == 0:
            self.setCurrentIndex(0)
        return index

    def count(self) -> int:
        return len(self._items)

    def currentIndex(self) -> int:
        return self.stack.currentIndex()

    def currentWidget(self) -> QWidget:
        return self.stack.currentWidget()

    def setCurrentWidget(self, page: QWidget):
        self.setCurrentIndex(self.stack.indexOf(page))

    def setCurrentIndex(self, index: int):
        if not 0 <= index < len(self._items):
            return
        self.stack.setCurrentIndex(index)
        for i, item in enumerate(self._items):
            item.setChecked(i == index)
        self.lbl_title.setText(self._titles[index])
        self.lbl_desc.setText(self._descs[index])
        self.current_changed.emit(index)

    def step(self, delta: int):
        """Move a seleção do menu (sem passar das pontas) e leva o foco junto."""
        index = max(0, min(self.count() - 1, self.currentIndex() + delta))
        self.setCurrentIndex(index)
        self._items[index].setFocus()

    def focus_menu(self):
        self._items[self.currentIndex()].setFocus()

    def focusable(self, page: QWidget) -> List[QWidget]:
        """Controles de uma página que aceitam foco, na ordem de criação."""
        return [
            w for w in page.findChildren(QWidget)
            if w.isVisibleTo(page) and w.isEnabled() and bool(w.focusPolicy() & Qt.FocusPolicy.TabFocus)
        ]

    def focus_page(self):
        """Foca o primeiro controle útil da página: o marcado 'padFirst', senão o primeiro que não seja campo de texto."""
        focusable = self.focusable(self.currentWidget())
        first = [w for w in focusable if w.property("padFirst")]
        plain = [w for w in focusable if not isinstance(w, (QLineEdit, QPlainTextEdit))]
        target = (first or plain or focusable or [None])[0]
        if target is not None:
            target.setFocus()
