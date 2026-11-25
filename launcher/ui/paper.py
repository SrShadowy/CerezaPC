"""Fundo de pergaminho com grão de papel, névoa e folhagem aquarelada (desenhados em código)."""
import math
from random import Random

from PyQt6.QtCore import Qt, QPointF, QRectF
from PyQt6.QtGui import (
    QBrush, QColor, QImage, QPainter, QPainterPath, QPen, QPixmap, QRadialGradient
)
from PyQt6.QtWidgets import QWidget

from .theme import THEME_COLORS as C

_GRAIN_SIZE = 128


def _grain_tile() -> QPixmap:
    """Ruído fino de papel (deterministico), repetido sobre o fundo."""
    rnd = Random(7)
    img = QImage(_GRAIN_SIZE, _GRAIN_SIZE, QImage.Format.Format_ARGB32)
    for y in range(_GRAIN_SIZE):
        for x in range(_GRAIN_SIZE):
            v = rnd.randint(70, 120)
            img.setPixel(x, y, (rnd.randint(0, 13) << 24) | (v << 16) | (v << 8) | v)
    return QPixmap.fromImage(img)


def _fog(p: QPainter, cx: float, cy: float, radius: float, color: str, alpha: int):
    grad = QRadialGradient(QPointF(cx, cy), radius)
    col = QColor(color)
    col.setAlpha(alpha)
    grad.setColorAt(0, col)
    col.setAlpha(0)
    grad.setColorAt(1, col)
    p.fillRect(QRectF(cx - radius, cy - radius, 2 * radius, 2 * radius), QBrush(grad))


def _leaf(p: QPainter, x: float, y: float, size: float, angle: float, color: QColor):
    path = QPainterPath(QPointF(0, 0))
    path.quadTo(QPointF(size * 0.5, -size * 0.45), QPointF(size, 0))
    path.quadTo(QPointF(size * 0.5, size * 0.45), QPointF(0, 0))
    p.save()
    p.translate(x, y)
    p.rotate(angle)
    p.fillPath(path, color)
    p.restore()


def _vine(p: QPainter, x: float, y: float, direction: float, length: float, seed: int):
    """Um ramo curvo com folhas, partindo de (x, y) na direção dada (graus)."""
    rnd = Random(seed)
    stem = QColor(C["teal_dark"])
    stem.setAlpha(110)
    pen = QPen(stem, 4)
    pen.setCapStyle(Qt.PenCapStyle.RoundCap)
    pts = [QPointF(x, y)]
    ang, step = math.radians(direction), 14.0
    for _ in range(int(length / step)):
        ang += math.radians(rnd.uniform(-9, 14))
        x += math.cos(ang) * step
        y += math.sin(ang) * step
        pts.append(QPointF(x, y))
    p.setPen(pen)
    for a, b in zip(pts, pts[1:]):
        p.drawLine(a, b)
    p.setPen(Qt.PenStyle.NoPen)
    for i, pt in enumerate(pts[2:], start=2):
        shade = QColor(C["teal"] if i % 2 else C["teal_dark"])
        shade.setAlpha(rnd.randint(90, 150))
        side = 1 if i % 2 else -1
        _leaf(p, pt.x(), pt.y(), rnd.uniform(16, 30), direction + side * rnd.uniform(40, 80) + i * 6, shade)


def paint_paper(w: int, h: int) -> QPixmap:
    """Pergaminho com névoa verde-água e sépia e folhagem nos cantos."""
    pm = QPixmap(w, h)
    pm.fill(QColor(C["bg_base"]))
    p = QPainter(pm)
    p.setRenderHint(QPainter.RenderHint.Antialiasing)
    _fog(p, 0, 0, 320, C["teal"], 90)
    _fog(p, 0, h, 420, C["teal"], 100)
    _fog(p, w, 0, 300, C["teal"], 70)
    _fog(p, w, h, 380, "#b9a59c", 70)
    _vine(p, -10, h - 20, -28, 260, 3)
    _vine(p, 40, h + 10, -62, 190, 4)
    _vine(p, w + 10, 30, 160, 250, 5)
    _vine(p, 150, -10, 40, 90, 6)
    p.fillRect(pm.rect(), QBrush(_grain_tile()))
    p.end()
    return pm


class PaperWidget(QWidget):
    """Fundo da janela: desenhado uma vez por tamanho e guardado em cache."""

    def __init__(self, parent=None):
        super().__init__(parent)
        self._cache = None

    def paintEvent(self, event):
        if self._cache is None or self._cache.size() != self.size():
            self._cache = paint_paper(max(1, self.width()), max(1, self.height()))
        QPainter(self).drawPixmap(0, 0, self._cache)
