"""Headless regression for pixel-art authoring controls in Editor Assets."""
import os
import sys
import tempfile
from pathlib import Path

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "app"))

from PySide6.QtCore import QPoint, QRect, Qt
from PySide6.QtGui import QColor, QImage, QPainter
from PySide6.QtWidgets import QApplication
from widgets.pixel_art_templates import make_potion_template
from widgets.asset_editor import AssetCanvas, AssetEditorDialog

app = QApplication.instance() or QApplication([])

image = make_potion_template("mana")
assert image.size().width() == 64 and image.size().height() == 80
assert image.pixelColor(0, 0).alpha() == 0
assert image.pixelColor(32, 54).alpha() > 0
assert image.pixelColor(32, 54) != image.pixelColor(32, 26)
colors = {image.pixelColor(x, y).rgba() for y in range(80) for x in range(64) if image.pixelColor(x, y).alpha()}
assert 12 <= len(colors) <= 20

canvas = AssetCanvas()
canvas.new_image(64, 32)
canvas.brush_color = QColor("#ff00ff")
canvas.symmetry_x = True
canvas._draw_segment(QPoint(8, 12), QPoint(10, 12))
for x in (8, 9, 10, 53, 54, 55):
    assert canvas.image.pixelColor(x, 12) == QColor("#ff00ff")

canvas = AssetCanvas()
canvas.new_image(32, 32)
canvas.brush_color = QColor("#00ccff")
canvas.filled_shapes = True
canvas._commit_frame_shape("shape_ellipse", QPoint(6, 6), QPoint(25, 25))
assert canvas.image.pixelColor(15, 15) == QColor("#00ccff")
assert canvas.image.pixelColor(1, 1).alpha() == 0

with tempfile.TemporaryDirectory() as tmp:
    editor = AssetEditorDialog(tmp)
    editor.create_potion_template()
    assert editor.canvas.image.size().width() == 64 and editor.canvas.image.size().height() == 80
    assert editor.pixel_mode_bits == 16
    assert editor.asset_name.text() == "potion_mana_pixel.png"
    assert len(editor.palette_buttons) == 16
    assert editor.symmetry_checkbox.text() == "Đối xứng trái / phải"
    editor.undo()
    assert editor.canvas.image.size().width() == 256
    editor.redo()
    assert editor.canvas.image.size().width() == 64
    preview = QImage(256, 320, QImage.Format.Format_RGBA8888)
    preview.fill(QColor("#29303A"))
    painter = QPainter(preview)
    painter.setRenderHint(QPainter.RenderHint.SmoothPixmapTransform, False)
    painter.drawImage(QRect(0, 0, 256, 320), editor.canvas.image)
    painter.end()
    preview_path = ROOT / "tmp" / "potion_pixel_art_preview.png"
    preview_path.parent.mkdir(parents=True, exist_ok=True)
    assert preview.save(str(preview_path))
    editor.deleteLater()

with tempfile.TemporaryDirectory() as tmp:
    editor = AssetEditorDialog(tmp)
    editor.create_potion_template()
    editor.save_and_apply()
    assert editor.saved_path is not None and editor.saved_path.is_file()
    reloaded = QImage(str(editor.saved_path))
    assert reloaded.size().width() == 64 and reloaded.size().height() == 80
    metadata = editor.saved_path.with_name("potion_mana_pixel.asset.dtfe")
    assert metadata.is_file()
    editor.deleteLater()

print("PASS: 64x80 potion palette art, alpha, symmetric pixel strokes, filled geometry, palette controls, undo/redo, PNG + metadata save/reload")
print(preview_path)
