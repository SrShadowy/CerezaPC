"""Pincelada irregular dos menus do jogo: contorno, fonte espaçada e o botão principal."""
import math
from random import Random

from PyQt6.QtCore import Qt, QPointF
from PyQt6.QtGui import QColor, QFont, QPainter, QPainterPath, QPen
from PyQt6.QtWidgets import QPushButton

from .theme import THEME_COLORS as C


def brush_path(w: float, h: float, seed: int = 1) -> QPainterPath:
    """Contorno de pincelada: bordas levemente irregulares e a ponta direita mais áspera."""
    rnd = Random(seed)
    pad, r = 2.0, h / 2
    tip = w - r - 8              # a ponta áspera avança até 7 px além daqui, sem sair do widget
    pts = []
    x = r
    while x < tip:
        pts.append(QPointF(x, pad + rnd.uniform(0, 2.4)))
        x += rnd.uniform(10, 18)
    for k in range(7):
        a = -math.pi / 2 + k * math.pi / 6
        rough = rnd.uniform(-2, 7) if k in (2, 3, 4) else rnd.uniform(-1, 2)
        pts.append(QPointF(tip + math.cos(a) * (r - pad + rough), r + math.sin(a) * (r - pad)))
    x = tip
    while x > r:
        pts.append(QPointF(x, h - pad - rnd.uniform(0, 2.4)))
        x -= rnd.uniform(10, 18)
    for k in range(7):
        a = math.pi / 2 + k * math.pi / 6
        pts.append(QPointF(r + math.cos(a) * (r - pad + rnd.uniform(-1, 1.5)), r + math.sin(a) * (r - pad)))
    mid = lambda a, b: QPointF((a.x() + b.x()) / 2, (a.y() + b.y()) / 2)
    path = QPainterPath(mid(pts[-1], pts[0]))
    for i, pt in enumerate(pts):
        path.quadTo(pt, mid(pt, pts[(i + 1) % len(pts)]))
    path.closeSubpath()
    return path


def spaced_font(base: QFont, spacing: float = 1.2, size_px: int = 0) -> QFont:
    """Cópia da fonte com letras espaçadas, como nos menus do jogo."""
    font = QFont(base)
    font.setLetterSpacing(QFont.SpacingType.AbsoluteSpacing, spacing)
    if size_px:
        font.setPixelSize(size_px)
    return font


class BrushButton(QPushButton):
    """Botão principal desenhado como pincelada azul-ardósia."""

    def __init__(self, text: str, parent=None):
        super().__init__(text, parent)
        self.setCursor(Qt.CursorShape.PointingHandCursor)
        self.setMinimumSize(300, 62)
        self.setFont(spaced_font(self.font(), 3.0, 21))

    def paintEvent(self, event):
        p = QPainter(self)
        p.setRenderHint(QPainter.RenderHint.Antialiasing)
        if self.underMouse() or self.hasFocus():
            color = C["brush_hover"] if not self.hasFocus() else C["brush_dark"]
        else:
            color = C["brush"]
        p.fillPath(brush_path(self.width(), self.height(), seed=11), QColor(color))
        if self.hasFocus():
            ring = QPen(QColor(C["teal_dark"]), 2)
            p.setPen(ring)
            p.drawPath(brush_path(self.width() - 2, self.height() - 2, seed=11).translated(1, 1))
        p.setPen(QColor("#ffffff"))
        p.setFont(self.font())
        p.drawText(self.rect(), Qt.AlignmentFlag.AlignCenter, self.text())
