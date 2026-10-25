"""Small original pixel-art starter sprites used by Editor Assets."""
from __future__ import annotations

from PySide6.QtCore import QPoint, Qt
from PySide6.QtGui import QColor, QImage, QPainter, QPolygon


def make_potion_template(kind: str = "mana") -> QImage:
    """Return a crisp, transparent 64x80 potion starter in a compact palette.

    It is deliberately drawn at native sprite resolution with antialiasing off,
    so every edge remains editable as a pixel in Editor Assets.
    """
    image = QImage(64, 80, QImage.Format.Format_RGBA8888)
    image.fill(Qt.GlobalColor.transparent)
    painter = QPainter(image)
    painter.setRenderHint(QPainter.RenderHint.Antialiasing, False)

    palettes = {
        "mana": {
            "ink": "#17233F", "shadow": "#303B68", "glass": "#7284B4",
            "glass_hi": "#D9EBF4", "glass_mid": "#9DB7D0", "glass_lo": "#43577F",
            "liquid_dark": "#07519B", "liquid": "#087FC9", "liquid_hi": "#19C8E3",
            "liquid_glow": "#75F4F3", "spark": "#F5FFFF", "cork": "#9A542D",
            "cork_hi": "#E6A35A", "cork_lo": "#693521",
        },
        "health": {
            "ink": "#2C1830", "shadow": "#623052", "glass": "#AB87AA",
            "glass_hi": "#FFF0E8", "glass_mid": "#E5B8CB", "glass_lo": "#744C76",
            "liquid_dark": "#951C45", "liquid": "#D62E58", "liquid_hi": "#F35B72",
            "liquid_glow": "#FFB2A0", "spark": "#FFF8E8", "cork": "#9A542D",
            "cork_hi": "#E6A35A", "cork_lo": "#693521",
        },
    }
    colors = palettes.get(kind, palettes["mana"])
    def color(key: str) -> QColor:
        return QColor(colors[key])
    def polygon(points: list[tuple[int, int]], fill: str, outline: str | None = None) -> None:
        painter.setPen(QColor(colors[outline or fill]))
        painter.setBrush(color(fill))
        painter.drawPolygon(QPolygon([QPoint(x, y) for x, y in points]))
    def rect(x: int, y: int, w: int, h: int, fill: str) -> None:
        painter.fillRect(x, y, w, h, color(fill))

    # Neck and glass body silhouette, each at one-pixel resolution.
    polygon([(25,17),(39,17),(39,25),(45,29),(50,35),(53,44),(54,61),
             (51,68),(46,73),(18,73),(13,68),(10,61),(11,44),(14,35),
             (19,29),(25,25)], "glass_lo", "ink")
    polygon([(25,20),(39,20),(39,27),(46,33),(50,43),(51,61),(48,67),
             (44,70),(20,70),(16,67),(13,61),(14,43),(18,33),(25,27)],
            "glass", "shadow")
    polygon([(18,37),(46,37),(49,44),(49,61),(46,66),(19,66),(16,61),(16,44)],
            "liquid_dark")
    # Uneven surface and two bright bands make the contents read as liquid.
    polygon([(16,47),(20,45),(24,47),(29,48),(34,46),(39,44),(44,45),
             (49,48),(49,61),(46,66),(19,66),(16,61)], "liquid")
    polygon([(16,47),(20,45),(24,47),(29,48),(34,46),(39,44),(44,45),
             (49,48),(47,51),(43,49),(38,48),(34,50),(28,51),(23,50),(19,49)],
            "liquid_hi")
    polygon([(19,56),(24,53),(30,54),(35,58),(38,63),(34,66),(22,65)], "liquid_dark")
    polygon([(20,55),(24,53),(28,54),(25,57),(22,58)], "liquid_glow")

    # Neck ring / shoulder bevels.
    rect(24, 19, 16, 3, "glass_hi")
    rect(22, 22, 20, 3, "shadow")
    rect(23, 23, 18, 2, "glass_mid")
    rect(25, 25, 14, 3, "glass_hi")
    rect(25, 28, 14, 2, "glass_lo")

    # Cork: broad top with stepped highlights and wood grain.
    polygon([(24,5),(40,5),(44,8),(43,18),(40,20),(24,20),(21,18),(20,8)],
            "cork_lo", "ink")
    polygon([(24,7),(40,7),(42,9),(41,16),(39,18),(25,18),(23,16),(22,9)],
            "cork", "cork_hi")
    polygon([(24,6),(40,6),(43,8),(42,11),(22,11),(21,8)], "cork_hi", "cork_lo")
    rect(25, 8, 13, 2, "cork")
    rect(25, 12, 2, 4, "cork_hi")
    rect(30, 12, 1, 5, "cork_lo")
    rect(36, 12, 2, 4, "cork_hi")

    # Faceted glass edges and pixel bubbles.
    rect(16, 39, 2, 20, "glass_hi")
    rect(18, 34, 2, 5, "glass_mid")
    rect(14, 48, 1, 12, "glass_mid")
    rect(46, 39, 2, 6, "glass_mid")
    rect(47, 56, 2, 8, "glass_lo")
    rect(21, 51, 2, 3, "liquid_glow")
    rect(39, 54, 2, 2, "liquid_hi")
    rect(31, 60, 1, 3, "liquid_hi")
    rect(26, 42, 2, 2, "liquid_hi")
    rect(35, 39, 1, 2, "liquid_glow")
    rect(28, 36, 2, 2, "liquid_hi")

    # Four-point pixel sparkles, matching the reference's enchanted-glass feel.
    for cx, cy, size in ((45, 25, 3), (11, 63, 2)):
        rect(cx, cy-size, 1, size*2+1, "spark")
        rect(cx-size, cy, size*2+1, 1, "spark")
        rect(cx-1, cy-1, 3, 3, "glass_hi")
    painter.end()
    return image
