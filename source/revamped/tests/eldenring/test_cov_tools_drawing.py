"""The drawing helpers the Elden Ring tools share in their windows: the page
list's delegate, the glyph labels and icons (with an icon font and with the
pictures MO2 draws where there is none), and the theme colours. Everything is
painted into images; no window is shown."""

from __future__ import annotations

import unittest
from unittest import mock

from PyQt6.QtCore import QModelIndex, QRect, Qt
from PyQt6.QtGui import QColor, QImage, QPainter, QPalette, QPixmap
from PyQt6.QtWidgets import QApplication, QLabel, QListWidget, QListWidgetItem, QStyle, QStyleOptionViewItem

from eldenring_mo2_tools import native_profile_tool, save_isolation, startup_tool

WITH_DELEGATE = (save_isolation, startup_tool)
ALL = (save_isolation, startup_tool, native_profile_tool)


def fake_fluent():
    fluent = mock.Mock()
    fluent.glyph_pixmap.side_effect = lambda glyph, size, color: QPixmap(size, size)
    return fluent


class Drawing(unittest.TestCase):
    def setUp(self):
        self.app = QApplication.instance()
        self.saved_palette = self.app.palette()
        self.addCleanup(self.app.setPalette, self.saved_palette)

    def dark(self):
        palette = QPalette(self.saved_palette)
        palette.setColor(QPalette.ColorRole.Window, QColor("#202020"))
        self.app.setPalette(palette)

    def test_theme_colours(self):
        for module in WITH_DELEGATE:
            with self.subTest(module=module.__name__):
                self.dark()
                self.assertEqual(module._theme_kind(), "dark")
                self.assertEqual(module._accent_color(), QColor("#4CC2FF"))
                palette = QPalette(self.saved_palette)
                palette.setColor(QPalette.ColorRole.Window, QColor("#ffffff"))
                self.app.setPalette(palette)
                self.assertEqual(module._theme_kind(), "light")
                self.assertEqual(module._accent_color(), QColor("#005FB8"))

    def test_glyph_label_and_icon_with_pictures(self):
        for module in ALL:
            with self.subTest(module=module.__name__), \
                    mock.patch.object(module, "_glyph_pictures", return_value=True), \
                    mock.patch.object(module, "_fluent", fake_fluent()):
                parent = QLabel()
                if hasattr(module, "_glyph_label"):
                    module._glyph_label(0xE713, parent)
                    module._fluent.set_glyph.assert_called_once()
                icon = module._glyph_icon(0xE713, muted=True)
                self.assertFalse(icon.isNull())
                module._fluent.glyph_pixmap.assert_called_once()

    def paint(self, module, selected, hovered, glyph, pictures):
        widget = QListWidget()
        item = QListWidgetItem("A page with a rather long name that needs to be elided")
        item.setData(Qt.ItemDataRole.UserRole, glyph)
        widget.addItem(item)
        index = widget.model().index(0, 0)
        option = QStyleOptionViewItem()
        option.rect = QRect(0, 0, 180, 40)
        option.palette = self.app.palette()
        option.font = self.app.font()
        state = QStyle.StateFlag.State_None
        if selected:
            state |= QStyle.StateFlag.State_Selected
        if hovered:
            state |= QStyle.StateFlag.State_MouseOver
        option.state = state
        delegate = module._NavigationDelegate()
        self.assertEqual(delegate.sizeHint(option, index).height(), delegate.ItemHeight + 4)
        image = QImage(200, 60, QImage.Format.Format_ARGB32)
        image.fill(0)
        painter = QPainter(image)
        with mock.patch.object(module, "_glyph_pictures", return_value=pictures), \
                mock.patch.object(module, "_fluent", fake_fluent()):
            delegate.paint(painter, option, index)
        painter.end()
        return image, None

    def test_the_page_list_delegate_in_every_state(self):
        for module in WITH_DELEGATE:
            for selected, hovered in ((True, False), (False, True), (False, False)):
                for glyph, pictures in (("", False), ("", True), ("", False)):
                    with self.subTest(module=module.__name__, selected=selected, hovered=hovered,
                                      glyph=bool(glyph), pictures=pictures):
                        image, _ = self.paint(module, selected, hovered, glyph, pictures)
                        self.assertFalse(image.isNull())


class CircularIcon(unittest.TestCase):
    def test_an_icon_that_loads_and_one_that_does_not(self):
        import os
        import tempfile

        path = os.path.join(tempfile.mkdtemp(prefix="er-icon-"), "icon.png")
        image = QImage(24, 24, QImage.Format.Format_ARGB32)
        image.fill(QColor("#336699"))
        image.save(path)
        parent = QLabel()
        for module, args in ((save_isolation, (parent, "icon", path)), (native_profile_tool, (parent, "icon", path))):
            label = module._make_circular_icon(*args)
            self.assertFalse(label.pixmap().isNull())
            self.assertEqual(label.text(), "")
        missing = save_isolation._make_circular_icon(parent, "icon", path + ".gone", fallback="x")
        self.assertEqual(missing.text(), "x")
