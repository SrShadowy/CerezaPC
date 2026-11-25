"""Traduz botões do controle em navegação da interface (foco, abas, confirmar, voltar)."""
from typing import Callable

from PyQt6.QtCore import QEvent, QObject, QPoint, QRect, Qt
from PyQt6.QtGui import QKeyEvent
from PyQt6.QtWidgets import (
    QAbstractItemView, QAbstractScrollArea, QApplication, QComboBox, QWidget
)

from .book_tabs import BookTabs, MenuItem

SCROLL_PX = 36   # pixels por ciclo com o analógico direito no máximo
_KEY_TEXT = {Qt.Key.Key_Space: " ", Qt.Key.Key_Return: "\r"}


def send_key(target: QWidget, key: Qt.Key):
    """Envia um toque de tecla (pressionar e soltar) ao widget."""
    text = _KEY_TEXT.get(key, "")
    for kind in (QEvent.Type.KeyPress, QEvent.Type.KeyRelease):
        QApplication.sendEvent(target, QKeyEvent(kind, key, Qt.KeyboardModifier.NoModifier, text))


class GamepadNavigator(QObject):
    """A confirma, B volta ao menu, LB/RB trocam de seção, Start joga; direcionais movem o foco."""

    def __init__(self, window: QWidget, book: BookTabs, on_play: Callable[[], None], parent=None):
        super().__init__(parent)
        self.window = window
        self.book = book
        self.on_play = on_play

    def handle(self, name: str):
        app = QApplication
        popup = app.activePopupWidget()
        if popup is not None:
            self._in_popup(popup, name)
            return
        modal = app.activeModalWidget()
        if modal is not None:
            self._in_dialog(modal, name)
            return
        if app.activeWindow() is not self.window:
            return                      # o jogo ou outra janela está em foco: ignora
        if name == "start":
            self.on_play()
        elif name in ("lb", "rb"):
            self.book.step(-1 if name == "lb" else 1)
        elif name == "b":
            self.book.focus_menu()
        else:
            self._navigate(name, app.focusWidget())

    def _in_popup(self, popup: QWidget, name: str):
        view = popup.findChild(QAbstractItemView) or popup
        keys = {"up": Qt.Key.Key_Up, "down": Qt.Key.Key_Down, "a": Qt.Key.Key_Return, "b": Qt.Key.Key_Escape}
        if name in keys:
            send_key(view, keys[name])

    def _in_dialog(self, dialog: QWidget, name: str):
        if name == "a":
            send_key(dialog, Qt.Key.Key_Return)
        elif name == "b":
            send_key(dialog, Qt.Key.Key_Escape)

    def _navigate(self, name: str, w):
        if w is None:
            self.book.focus_menu()
        elif isinstance(w, MenuItem):
            if name in ("up", "down"):
                self.book.step(-1 if name == "up" else 1)
            elif name in ("a", "right"):
                self.book.focus_page()
        elif name == "a":
            send_key(w, Qt.Key.Key_Space)       # botão, caixa de marcar; no combo abre a lista
        else:
            self._move(w, name)

    def _move(self, w: QWidget, name: str):
        """Vai ao vizinho mais próximo na direção. Sem vizinho: o combo troca de valor (esq./dir.) ou volta ao menu (esq.)."""
        target = self._neighbor(w, name)
        if target is not None:
            target.setFocus()
        elif isinstance(w, QComboBox) and name in ("left", "right"):
            send_key(w, Qt.Key.Key_Up if name == "left" else Qt.Key.Key_Down)
        elif name == "left":
            self.book.focus_menu()

    def _neighbor(self, w: QWidget, name: str):
        """Controle da página mais perto de w no sentido dado (distância principal + folga lateral)."""
        here = self._rect(w)
        best, best_score = None, None
        for cand in self.book.focusable(self.book.currentWidget()):
            if cand is w:
                continue
            r = self._rect(cand)
            if name in ("up", "down"):
                main = (r.center().y() - here.center().y()) * (1 if name == "down" else -1)
                side = max(0, max(r.left() - here.right(), here.left() - r.right()))
            else:
                main = (r.center().x() - here.center().x()) * (1 if name == "right" else -1)
                side = max(0, max(r.top() - here.bottom(), here.top() - r.bottom()))
            if main < 8:
                continue
            score = main + 12 * side      # quem está na mesma linha/coluna vence quem só está perto
            if best_score is None or score < best_score:
                best, best_score = cand, score
        return best

    @staticmethod
    def _rect(w: QWidget) -> QRect:
        return QRect(w.mapToGlobal(QPoint(0, 0)), w.size())

    def scroll(self, amount: float):
        """Analógico direito: rola o console focado ou o primeiro console da página."""
        area = QApplication.focusWidget()
        if not isinstance(area, QAbstractScrollArea):
            page = self.book.currentWidget()
            areas = [a for a in page.findChildren(QAbstractScrollArea) if a.isVisibleTo(page)] if page else []
            area = areas[0] if areas else None
        if area is not None and QApplication.activeWindow() is self.window:
            bar = area.verticalScrollBar()
            bar.setValue(bar.value() + round(amount * SCROLL_PX))
