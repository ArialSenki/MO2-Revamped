"""revamped_fluent, the Fluent building blocks of the Python plugins: glyphs from
the icon font and from MO2's pictures (a fake image reader stands in for the
resources only MO2's executable has), cards, rows, dialogs, the page list."""

from __future__ import annotations

import io
import os
import unittest
from contextlib import redirect_stderr
from unittest import mock

import revamped_fluent as fluent
from PyQt6.QtCore import QEvent, QModelIndex, QRect, QSize, Qt
from PyQt6.QtGui import (QColor, QFontDatabase, QImage, QKeyEvent, QPainter, QPalette, QPixmap, QStandardItem,
                         QStandardItemModel)
from PyQt6.QtWidgets import (QApplication, QCheckBox, QComboBox, QFrame, QLabel, QLineEdit, QPushButton,
                             QStyleOptionViewItem, QWidget)


def fake_reader(shape: str | None):
    """A QImageReader that draws: "full" fills the square, "inner" a small
    shape in the middle, "blank" nothing, None gives a null image."""

    class Reader:
        paths: list = []

        def __init__(self, path, fmt=b""):
            self.path = path
            self.size = QSize(16, 16)
            Reader.paths.append(path)

        def setScaledSize(self, size) -> None:
            self.size = size

        def read(self) -> QImage:
            if shape is None:
                return QImage()
            image = QImage(self.size, QImage.Format.Format_ARGB32)
            image.fill(Qt.GlobalColor.transparent)
            painter = QPainter(image)
            w, h = self.size.width(), self.size.height()
            if shape == "full":
                painter.fillRect(0, 0, w, h, Qt.GlobalColor.black)
            elif shape == "inner":
                painter.fillRect(w // 4, h // 4, w // 2, h // 2, Qt.GlobalColor.black)
            elif shape == "wide":
                # reaches the left and right edges, not the top
                painter.fillRect(0, h // 4, w, h // 2, Qt.GlobalColor.black)
            painter.end()
            return image

    return Reader


class Clean(unittest.TestCase):
    def setUp(self) -> None:
        fluent._GLYPH_SCALES.clear()
        fluent._GLYPH_PICTURES.clear()
        fluent._GLYPHS_MISSING.clear()
        self.app = QApplication.instance()

    def font(self, present: bool):
        patch = mock.patch.object(fluent, "has_glyph_font", return_value=present)
        patch.start()
        self.addCleanup(patch.stop)

    def reader(self, shape):
        patch = mock.patch("PyQt6.QtGui.QImageReader", fake_reader(shape))
        patch.start()
        self.addCleanup(patch.stop)


class Glyphs(Clean):
    def test_font(self) -> None:
        font = fluent.glyph_font(18)
        self.assertEqual(font.pixelSize(), 18)
        self.assertEqual(list(font.families()), fluent.GLYPH_FAMILIES)

    def test_has_glyph_font(self) -> None:
        with mock.patch.dict(os.environ, {"MO2R_GLYPH_SVG": "1"}):
            self.assertFalse(fluent.has_glyph_font())
        with mock.patch.dict(os.environ, {"MO2R_GLYPH_SVG": "0"}):
            with mock.patch.object(QFontDatabase, "families", return_value=["Arial", "segoe fluent icons"]):
                self.assertTrue(fluent.has_glyph_font())
            with mock.patch.object(QFontDatabase, "families", return_value=["Arial"]):
                self.assertFalse(fluent.has_glyph_font())

    def test_scale_of_a_picture(self) -> None:
        self.reader("inner")
        self.assertEqual(fluent._glyph_scale(0xE710), 1.25)
        self.reader("full")
        self.assertAlmostEqual(fluent._glyph_scale(0xE711), 1.0, delta=0.02)
        self.reader("wide")
        self.assertAlmostEqual(fluent._glyph_scale(0xE712), 1.0, delta=0.02)
        self.reader("blank")
        self.assertEqual(fluent._glyph_scale(0xE713), 1.25)
        self.reader(None)
        self.assertEqual(fluent._glyph_scale(0xE714), 1.25)
        # measured once
        self.reader("full")
        self.assertEqual(fluent._glyph_scale(0xE710), 1.25)

    def test_pixmap_from_the_font(self) -> None:
        self.font(True)
        pixmap = fluent.glyph_pixmap(0xE710, 16, QColor("#FF0000"))
        self.assertEqual((pixmap.width(), pixmap.height()), (32, 32))
        self.assertEqual(pixmap.devicePixelRatio(), 2.0)
        self.assertEqual(fluent._GLYPH_PICTURES, {})

    def test_pixmap_from_the_picture_is_cached(self) -> None:
        self.font(False)
        self.reader("inner")
        first = fluent.glyph_pixmap(0xE710, 16, QColor("#00FF00"))
        self.assertEqual(first.width(), 32)
        self.assertEqual(len(fluent._GLYPH_PICTURES), 1)
        self.assertIs(fluent.glyph_pixmap(0xE710, 16, QColor("#00FF00")), first)
        image = first.toImage()
        self.assertEqual(QColor(image.pixelColor(16, 16)).green(), 255)
        self.assertEqual(image.pixelColor(1, 1).alpha(), 0)

    def test_missing_picture_is_said_once(self) -> None:
        self.font(False)
        self.reader(None)
        captured = io.StringIO()
        with redirect_stderr(captured):
            fluent.glyph_pixmap(0xE7BA, 16, QColor("#000000"))
            fluent.glyph_pixmap(0xE7BA, 20, QColor("#000000"))
        self.assertEqual(captured.getvalue().count("E7BA"), 1)

    def test_picture_cache_is_bounded(self) -> None:
        self.font(False)
        self.reader("inner")
        for size in range(4, 4 + 260):
            fluent.glyph_pixmap(0xE710, size, QColor("#000000"), 1.0)
        self.assertLessEqual(len(fluent._GLYPH_PICTURES), 257)
        self.assertLess(len(fluent._GLYPH_PICTURES), 260)

    def pixmap_painter(self):
        pixmap = QPixmap(64, 64)
        pixmap.fill(Qt.GlobalColor.white)
        return pixmap, QPainter(pixmap)

    def test_draw_glyph_with_the_font(self) -> None:
        self.font(True)
        pixmap, painter = self.pixmap_painter()
        painter.setPen(QColor("#123456"))
        fluent.draw_glyph(painter, fluent.QRectF(0, 0, 40, 40), 0xE710, QColor("#000000"))
        self.assertEqual(painter.pen().color(), QColor("#123456"))
        painter.end()

    def test_draw_glyph_with_the_picture(self) -> None:
        self.font(False)
        self.reader("full")
        pixmap, painter = self.pixmap_painter()
        fluent.draw_glyph(painter, fluent.QRectF(0, 0, 40, 40), 0xE710, QColor("#000000"))
        painter.end()
        self.assertNotEqual(pixmap.toImage().pixelColor(20, 20), QColor("#FFFFFF"))
        painter = mock.MagicMock()
        painter.device.return_value = None
        fluent.draw_glyph(painter, fluent.QRectF(0, 0, 40, 40), 0xE710, QColor("#000000"))
        painter.drawPixmap.assert_called_once()

    def test_muted_color(self) -> None:
        saved = self.app.palette()
        try:
            dark = QPalette(saved)
            dark.setColor(QPalette.ColorRole.Window, QColor("#202020"))
            self.app.setPalette(dark)
            self.assertEqual(fluent.muted_color(), QColor("#C5C5C5"))
            self.assertEqual(fluent.accent_color(), QColor("#4CC2FF"))
            light = QPalette(saved)
            light.setColor(QPalette.ColorRole.Window, QColor("#F8F8F8"))
            self.app.setPalette(light)
            self.assertEqual(fluent.muted_color(), QColor("#5D5D5D"))
            self.assertEqual(fluent.accent_color(), QColor("#005FB8"))
        finally:
            self.app.setPalette(saved)
        with mock.patch.object(QApplication, "instance", return_value=None):
            self.assertEqual(fluent.muted_color(), QColor("#5D5D5D"))
            self.assertEqual(fluent.accent_color(), QColor("#005FB8"))

    def test_label_ink(self) -> None:
        plain = QLabel("x")
        self.assertEqual(fluent._label_ink(plain), fluent.muted_color())
        styled = QLabel("x")
        styled.setStyleSheet("QLabel { color: #AB0000; }")
        self.assertEqual(fluent._label_ink(styled), QColor("#AB0000"))

    def test_set_glyph_with_the_font(self) -> None:
        self.font(True)
        label = QLabel()
        fluent.set_glyph(label, 0xE710)
        self.assertEqual(label.text(), chr(0xE710))
        self.assertEqual(label.styleSheet(), "")
        fluent.set_glyph(label, 0xE711, QColor("#FF0000"), 20)
        self.assertIn("#ff0000", label.styleSheet())
        self.assertEqual(label.font().pixelSize(), 20)

    def test_set_glyph_with_the_picture(self) -> None:
        self.font(False)
        self.reader("inner")
        label = QLabel("old")
        fluent.set_glyph(label, 0xE710)
        self.assertEqual(label.text(), "")
        self.assertFalse(label.pixmap().isNull())
        fluent.set_glyph(label, 0xE710, QColor("#0000FF"))
        self.assertFalse(label.pixmap().isNull())

    def test_glyph_label(self) -> None:
        self.font(True)
        label = fluent.glyph_label(0xE710)
        self.assertEqual(label.text(), chr(0xE710))
        self.assertEqual(label.objectName(), "instanceRowGlyph")
        self.assertEqual(label.width(), 24)
        self.font(False)
        self.reader("inner")
        label = fluent.glyph_label(0xE710)
        self.assertEqual(label.text(), "")
        self.assertFalse(label.pixmap().isNull())

    def test_glyph_icon(self) -> None:
        self.font(True)
        self.assertFalse(fluent.glyph_icon(0xE710).isNull())
        self.assertFalse(fluent.glyph_icon(0xE710, muted=True).isNull())
        with mock.patch.object(QApplication, "instance", return_value=None):
            self.assertFalse(fluent.glyph_icon(0xE710).isNull())


class Widgets(Clean):
    def setUp(self) -> None:
        super().setUp()
        self.font(True)

    def test_switch(self) -> None:
        box = fluent.make_switch(QCheckBox("text"), "Title", "About")
        self.assertEqual(box.text(), "")
        self.assertEqual(box.accessibleName(), "Title")
        self.assertEqual(box.accessibleDescription(), "About")
        self.assertTrue(box.property("fluentSwitch"))

    def test_card(self) -> None:
        plain = fluent.card()
        self.assertEqual(plain.layout().count(), 0)
        titled = fluent.card("Heading")
        self.assertEqual(titled.layout().itemAt(0).widget().text(), "Heading")
        self.assertTrue(titled.property("fluentCard"))

    def test_enter_presses_the_button(self) -> None:
        button = fluent.content_button("Browse", 0xE710)
        self.assertFalse(button.autoDefault())
        self.assertFalse(button.icon().isNull())
        clicked = []
        button.clicked.connect(lambda: clicked.append(1))
        for key in (Qt.Key.Key_Return, Qt.Key.Key_Enter):
            QApplication.sendEvent(button, QKeyEvent(QEvent.Type.KeyPress, key, Qt.KeyboardModifier.NoModifier))
        QApplication.sendEvent(button, QKeyEvent(QEvent.Type.KeyPress, Qt.Key.Key_A, Qt.KeyboardModifier.NoModifier))
        self.assertEqual(len(clicked), 2)
        button.setEnabled(False)
        filter_ = button.findChild(fluent._EnterPressesItself)
        key = QKeyEvent(QEvent.Type.KeyPress, Qt.Key.Key_Return, Qt.KeyboardModifier.NoModifier)
        self.assertFalse(filter_.eventFilter(button, key))
        self.assertFalse(filter_.eventFilter(QLabel(), key))
        self.assertTrue(fluent.content_button("Plain").icon().isNull())

    def test_setting_row(self) -> None:
        owner = fluent.card()
        combo, box, field = QComboBox(), QCheckBox(), QLineEdit()
        row = fluent.SettingRow(owner, 0xE710, "Title", "Description", [combo, box, field])
        self.assertEqual(row.title.text(), "Title")
        self.assertFalse(row.description.isHidden() and not row.description.text())
        self.assertEqual(combo.accessibleName(), "Title")
        self.assertEqual(combo.minimumWidth(), 220)
        self.assertTrue(box.property("fluentSwitch"))
        self.assertIs(row.parent(), owner)
        self.assertEqual(owner.layout().count(), 1)
        row.setProblem("Wrong")
        self.assertEqual(combo.accessibleDescription(), "Description\nWrong")
        self.assertFalse(row.problem.isHidden())
        row.setProblem("")
        self.assertTrue(row.problem.isHidden())
        self.assertEqual(field.accessibleDescription(), "Description")
        row.setDescription("")
        self.assertTrue(row.description.isHidden())
        row.setDescription("New")
        self.assertEqual(row.description.text(), "New")

    def test_setting_row_without_a_description(self) -> None:
        owner = fluent.card()
        row = fluent.SettingRow(owner, 0xE710, "Title")
        self.assertTrue(row.description.isHidden())
        row.setProblem("Bad")
        self.assertEqual(row._controls, [])

    def test_content_dialog(self) -> None:
        dialog = fluent.ContentDialog(None, "myDialog", "Title <b>", "Some text")
        self.assertEqual(dialog.objectName(), "myDialog")
        self.assertEqual(dialog.windowTitle(), "Title <b>")
        self.assertEqual(dialog.accessibleDescription(), "Some text")
        self.assertFalse(dialog.text.isHidden())
        first = dialog.addButton("OK", primary=True)
        second = dialog.addButton("Also primary", primary=True)
        third = dialog.addButton("Cancel")
        fourth = dialog.addButton("Forced", default=True)
        self.assertTrue(first.isDefault())
        self.assertFalse(second.isDefault())
        self.assertFalse(third.isDefault())
        self.assertFalse(fourth.isDefault())
        self.assertTrue(first.property("fluentPrimary"))
        self.assertFalse(third.property("fluentPrimary"))
        bare = fluent.ContentDialog(None, "bare", "Only a title")
        self.assertTrue(bare.text.isHidden())
        # not primary, but asked to be the default
        lone = bare.addButton("Go", default=True)
        self.assertTrue(lone.isDefault())

    def test_note(self) -> None:
        label = fluent.note("Hint")
        self.assertEqual(label.objectName(), "fluentSettingDescription")
        self.assertTrue(label.wordWrap())


class Navigation(Clean):
    def setUp(self) -> None:
        super().setUp()
        self.font(True)

    def paint(self, model: QStandardItemModel, row: int, state) -> QPixmap:
        delegate = fluent.NavigationDelegate()
        option = QStyleOptionViewItem()
        option.rect = QRect(0, 0, 200, 40)
        option.state = state
        option.palette = QPalette()
        option.palette.setColor(QPalette.ColorGroup.Active, QPalette.ColorRole.WindowText, QColor('#000000'))
        pixmap = QPixmap(200, 40)
        pixmap.fill(Qt.GlobalColor.white)
        painter = QPainter(pixmap)
        delegate.paint(painter, option, model.index(row, 0))
        painter.end()
        return pixmap

    def test_paint_states(self) -> None:
        model = QStandardItemModel()
        with_glyph = QStandardItem("A rather long page name that does not fit in the list")
        with_glyph.setData(chr(0xE713), Qt.ItemDataRole.UserRole)
        model.appendRow(with_glyph)
        model.appendRow(QStandardItem("No glyph"))
        model.appendRow(QStandardItem())
        from PyQt6.QtWidgets import QStyle

        plain = self.paint(model, 1, QStyle.StateFlag.State_None).toImage()
        selected = self.paint(model, 0, QStyle.StateFlag.State_Selected).toImage()
        hovered = self.paint(model, 1, QStyle.StateFlag.State_MouseOver).toImage()
        self.paint(model, 2, QStyle.StateFlag.State_None)
        self.assertNotEqual(selected, plain)
        self.assertNotEqual(hovered, plain)

    def test_size_hint(self) -> None:
        delegate = fluent.NavigationDelegate()
        hint = delegate.sizeHint(QStyleOptionViewItem(), QModelIndex())
        self.assertEqual(hint.height(), fluent.NavigationDelegate.ItemHeight + 4)

    def test_list(self) -> None:
        nav = fluent.navigation_list(None, 180)
        self.assertEqual(nav.width(), 180)
        self.assertEqual(nav.objectName(), "fluentNav")
        self.assertIsInstance(nav.itemDelegate(), fluent.NavigationDelegate)
        self.assertEqual(fluent.navigation_list().width(), 232)


if __name__ == "__main__":
    unittest.main()
