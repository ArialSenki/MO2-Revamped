"""DDSPreview, the plugin and the window around the texture: settings, the
checks that refuse damaged files, the descriptions, the channel and
background buttons (the OpenGL view replaced by a plain widget)."""

from __future__ import annotations

import struct
import unittest
from unittest import mock

import ddsrig
import DDSPreview as plugin_module
from DDS import DDSDefinitions as D
from DDS import DDSView
from DDS.DDSFile import DDSFile
from DDSPreview import (ColourChannels, DDSOptions, DDSPreview, DDSPreviewWidget, CantShow, apply_channels,
                        background_name, channel_tooltip, check_data, check_header, checker_colours, describe,
                        failure_widget)
from PyQt6.QtCore import QSize
from PyQt6.QtGui import QColor, QMatrix4x4, QPalette, QVector4D
from PyQt6.QtWidgets import QApplication, QLabel, QToolButton, QWidget

F = D.DXGI_FORMAT


class FakeView(QWidget):
    """What DDSWidget is in these tests: a plain widget."""

    def __init__(self, dds_file, options, log_gl, checker):
        super().__init__()
        self.args = (dds_file, options, log_gl, checker)
        self.updates = 0

    def update(self) -> None:
        self.updates += 1


class FakeOrganizer:
    def __init__(self, **settings):
        self.settings = dict(settings)

    def pluginSetting(self, plugin, key):
        return self.settings.get(key)

    def setPluginSetting(self, plugin, key, value):
        self.settings[key] = value


def loaded(**kwargs) -> DDSFile:
    kwargs.setdefault("payload", bytes(8))
    file = DDSFile(ddsrig.make_dds(**kwargs), "x.dds")
    file.load()
    return file


def texts(widget) -> str:
    return " ".join(label.text() for label in widget.findChildren(QLabel))


class Options(unittest.TestCase):
    def test_defaults_and_setters(self) -> None:
        options = DDSOptions()
        self.assertEqual(options.getBackgroundColour(), QColor(0, 0, 0, 0))
        self.assertEqual(options.getChannelMatrix(), QMatrix4x4())
        self.assertEqual(options.getChannelOffset(), QVector4D())
        options.setBackgroundColour(QColor(1, 2, 3))
        self.assertEqual(options.getBackgroundColour(), QColor(1, 2, 3))

    def test_bad_colours(self) -> None:
        options = DDSOptions()
        for bad in (QColor(), "red", None, 5):
            with self.subTest(bad=bad), self.assertRaises(TypeError):
                options.setBackgroundColour(bad)

    def test_channels(self) -> None:
        options = DDSOptions()
        apply_channels(options, ColourChannels.RGB)
        self.assertEqual(options.getChannelOffset(), QVector4D(0, 0, 0, 1))
        self.assertEqual(options.getChannelMatrix()[3, 3], 0)
        apply_channels(options, ColourChannels.G)
        self.assertEqual(options.getChannelMatrix().row(0), QVector4D(0, 1, 0, 0))
        self.assertEqual(options.getChannelMatrix().row(2), QVector4D(0, 1, 0, 0))
        self.assertEqual(options.getChannelMatrix().row(3), QVector4D(0, 0, 0, 0))
        apply_channels(options, ColourChannels.A)
        self.assertEqual(options.getChannelMatrix().row(1), QVector4D(0, 0, 0, 1))
        apply_channels(options, ColourChannels.RGBA)
        self.assertEqual(options.getChannelMatrix(), QMatrix4x4())
        self.assertEqual(options.getChannelOffset(), QVector4D())

    def test_texts(self) -> None:
        for channels in ColourChannels:
            self.assertTrue(channel_tooltip(channels))
        for key in ("checker", "black", "white"):
            self.assertTrue(background_name(key))

    def test_checker_colours(self) -> None:
        app = QApplication.instance()
        saved = app.palette()
        try:
            dark = QPalette(saved)
            dark.setColor(QPalette.ColorRole.Window, QColor("#202020"))
            app.setPalette(dark)
            self.assertEqual(checker_colours()[0], QColor("#404040"))
            light = QPalette(saved)
            light.setColor(QPalette.ColorRole.Window, QColor("#F0F0F0"))
            app.setPalette(light)
            self.assertEqual(checker_colours()[0], QColor("#FFFFFF"))
        finally:
            app.setPalette(saved)
        with mock.patch.object(QApplication, "instance", return_value=None):
            self.assertEqual(checker_colours()[0], QColor("#FFFFFF"))


class Checks(unittest.TestCase):
    def test_describe(self) -> None:
        self.assertEqual(describe(loaded(fourcc=b"DX10", dxgi=F.DXGI_FORMAT_BC7_UNORM, payload=bytes(16))),
                         "BC7_UNORM · 4 × 4 · 2D texture · no mipmaps")
        self.assertEqual(describe(loaded(mips=3, payload=bytes(24))), "BC1_UNORM · 4 × 4 · 2D texture · 3 mip levels")
        self.assertIn("Cubemap", describe(loaded(caps2=ddsrig.CUBEMAP | ddsrig.FACES[0])))
        rgb = loaded(pf_flags=ddsrig.DDPF_RGB, bits=24, masks=(0xFF, 0xFF00, 0xFF0000, 0), payload=bytes(48))
        self.assertTrue(describe(rgb).startswith("Uncompressed"))

    def test_describe_unknown_four_cc(self) -> None:
        file = loaded()
        file.header.ddspf.dwFourCC = b"ABCD"
        self.assertTrue(describe(file).startswith("ABCD"))

    def test_header_checks(self) -> None:
        good = ddsrig.make_dds(payload=bytes(8))
        check_header(good)
        bad = [
            b"",
            good[:100],
            b"PNG " + good[4:],
            ddsrig.make_dds(0, 4),
            ddsrig.make_dds(4, 0),
            ddsrig.make_dds(16385, 4),
            ddsrig.make_dds(4, 16385),
            ddsrig.make_dds(4, 4, mips=16),
            ddsrig.make_dds(4, 4, mips=4),
            ddsrig.make_dds(4, 4, mips=0, flags=ddsrig.DDSD_BASE | ddsrig.DDSD_MIPMAPCOUNT),
        ]
        for data in bad:
            with self.subTest(size=len(data)), self.assertRaises(CantShow):
                check_header(data)
        # the count means nothing without its flag
        loose = bytearray(ddsrig.make_dds(4, 4, mips=0))
        struct.pack_into("<I", loose, 28, 99)
        check_header(bytes(loose))
        check_header(ddsrig.make_dds(16384, 16384, mips=15))

    def test_data_checks(self) -> None:
        check_data(loaded())
        check_data(loaded(mips=2, width=4, height=4, payload=bytes(16)))
        check_data(loaded(fourcc=b"DX10", dxgi=F.DXGI_FORMAT_BC7_UNORM, payload=bytes(16)))
        check_data(loaded(pf_flags=ddsrig.DDPF_RGB, bits=24, masks=(0xFF, 0xFF00, 0xFF0000, 0),
                          payload=bytes(48)))
        faces = ddsrig.CUBEMAP | ddsrig.FACES[0] | ddsrig.FACES[1]
        check_data(loaded(caps2=faces, payload=bytes(16)))

    def test_data_that_is_cut_short(self) -> None:
        # A file read already rejects incomplete chunks. Check the preview's
        # final consistency check separately, after a successful read.
        for file in (loaded(), loaded(mips=2, payload=bytes(16)),
                     loaded(caps2=ddsrig.CUBEMAP | ddsrig.FACES[0] | ddsrig.FACES[1], payload=bytes(16))):
            file.data[-1] = file.data[-1][:-1]
            with self.assertRaises(CantShow):
                check_data(file)
            file.data.pop()
            with self.assertRaises(CantShow):
                check_data(file)
        empty = loaded()
        empty.data = []
        with self.assertRaises(CantShow):
            check_data(empty)

    def test_a_format_without_an_opengl_format(self) -> None:
        file = loaded(fourcc=b"DX10", dxgi=F.DXGI_FORMAT_NV12, payload=bytes(64))
        with self.assertRaises(CantShow):
            check_data(file)

    def test_failure_widget(self) -> None:
        widget = failure_widget("because")
        self.assertIn("because", texts(widget))
        self.assertIn("can't be shown", texts(widget))


class PluginTest(unittest.TestCase):
    def setUp(self) -> None:
        patch = mock.patch.object(DDSView, "DDSWidget", FakeView)
        patch.start()
        self.addCleanup(patch.stop)

    def plugin(self, **settings) -> DDSPreview:
        plugin = DDSPreview()
        self.assertTrue(plugin.init(FakeOrganizer(**settings)))
        return plugin

    def test_init_reads_the_settings(self) -> None:
        plugin = self.plugin(**{"background r": 10, "background g": 20, "background b": 30,
                                "background a": 255, "channels": "G"})
        self.assertEqual(plugin.options.getBackgroundColour(), QColor(10, 20, 30, 255))
        self.assertIs(plugin.channels, ColourChannels.G)
        self.assertEqual(plugin.options.getChannelMatrix().row(0), QVector4D(0, 1, 0, 0))

    def test_init_with_settings_that_are_bad(self) -> None:
        for settings in ({}, {"background r": "x", "background g": 0, "background b": 0, "background a": 0},
                         {"background r": 999, "background g": 0, "background b": 0, "background a": 0}):
            with self.subTest(settings=settings):
                plugin = self.plugin(**settings, channels="nonsense")
                self.assertEqual(plugin.options.getBackgroundColour(), QColor(0, 0, 0, 0))
                self.assertIs(plugin.channels, ColourChannels.RGBA)

    def test_setters_save(self) -> None:
        plugin = self.plugin()
        plugin.set_channels(ColourChannels.B)
        plugin.set_background(QColor(1, 2, 3, 4))
        saved = plugin._organizer.settings
        self.assertEqual((saved["channels"], saved["background r"], saved["background g"], saved["background b"],
                          saved["background a"]), ("B", 1, 2, 3, 4))
        self.assertEqual(plugin.options.getBackgroundColour(), QColor(1, 2, 3, 4))

    def test_metadata(self) -> None:
        plugin = DDSPreview()
        self.assertEqual(plugin.name(), "DDS Preview Plugin")
        self.assertEqual(plugin.supportedExtensions(), {"dds"})
        self.assertTrue(plugin.supportsArchives())
        for text in (plugin.localizedName(), plugin.author(), plugin.description()):
            self.assertTrue(text)
        self.assertTrue(plugin.version().canonicalString().startswith("2.0.0"))
        keys = [setting.key for setting in plugin.settings()]
        self.assertEqual(keys, ["log gl errors", "background r", "background g", "background b", "background a",
                                "channels"])
        self.assertIsInstance(plugin_module.createPlugin(), DDSPreview)

    def test_data_preview(self) -> None:
        plugin = self.plugin()
        widget = plugin.genDataPreview(ddsrig.make_dds(4, 4, payload=bytes(8)), "x.dds", QSize(100, 100))
        self.assertIsInstance(widget, DDSPreviewWidget)
        self.assertFalse(widget._view.args[2])
        self.assertIs(widget._view.args[3], checker_colours)

    def test_file_preview_with_a_unicode_path(self) -> None:
        import shutil
        import tempfile
        from pathlib import Path

        folder = Path(tempfile.mkdtemp(prefix="dds-")) / "texturas ñandú"
        folder.mkdir()
        try:
            path = folder / "piel 日本.dds"
            path.write_bytes(ddsrig.make_dds(4, 4, payload=bytes(8)))
            plugin = self.plugin(**{"log gl errors": True})
            widget = plugin.genFilePreview(str(path), QSize(100, 100))
            self.assertIsInstance(widget, DDSPreviewWidget)
            self.assertTrue(widget._view.args[2])
        finally:
            shutil.rmtree(folder.parent, ignore_errors=True)

    def test_files_that_cannot_be_shown(self) -> None:
        plugin = self.plugin()
        cases = [
            (b"", "not a DDS"),
            (ddsrig.make_dds(0, 4, payload=bytes(8)), "no texture has"),
            (ddsrig.make_dds(4, 4, payload=bytes(3)), "cut short"),
            (ddsrig.make_dds(4, 4, fourcc=b"ABCD", payload=bytes(8)), "damaged"),
            (ddsrig.make_dds(4, 4, fourcc=b"DX10", dxgi=F.DXGI_FORMAT_NV12, payload=bytes(64)), "format"),
        ]
        for data, expected in cases:
            with self.subTest(expected=expected):
                widget = plugin.genDataPreview(data, "x.dds", QSize(100, 100))
                self.assertIn(expected, texts(widget))

    def test_a_missing_file(self) -> None:
        widget = self.plugin().genFilePreview("Z:/not/here/x.dds", QSize(10, 10))
        self.assertIn("damaged", texts(widget))


class WidgetTest(unittest.TestCase):
    def setUp(self) -> None:
        patch = mock.patch.object(DDSView, "DDSWidget", FakeView)
        patch.start()
        self.addCleanup(patch.stop)
        self.plugin = DDSPreview()
        self.plugin.init(FakeOrganizer())
        self.widget = DDSPreviewWidget(self.plugin, loaded(), False)

    def buttons(self, group) -> list[QToolButton]:
        return group.buttons()

    def test_built_with_its_choices(self) -> None:
        self.assertEqual(len(self.buttons(self.widget._channels)), 6)
        self.assertEqual(len(self.buttons(self.widget._backgrounds)), 4)
        self.assertIn("BC1_UNORM", texts(self.widget))
        checked = [b.property("channels") for b in self.buttons(self.widget._channels) if b.isChecked()]
        self.assertEqual(checked, ["RGBA"])
        self.assertTrue(self.buttons(self.widget._backgrounds)[0].isChecked())

    def test_channel_button(self) -> None:
        button = next(b for b in self.buttons(self.widget._channels) if b.property("channels") == "R")
        button.click()
        self.assertIs(self.plugin.channels, ColourChannels.R)
        self.assertEqual(self.widget._view.updates, 1)
        self.assertTrue(button.isChecked())

    def test_background_presets(self) -> None:
        black = self.buttons(self.widget._backgrounds)[1]
        black.click()
        self.assertEqual(self.plugin.options.getBackgroundColour(), QColor(0, 0, 0, 255))
        self.assertTrue(black.isChecked())
        self.assertEqual(self.widget._view.updates, 1)

    def test_custom_background(self) -> None:
        custom = self.widget._custom
        with mock.patch.object(plugin_module.QColorDialog, "getColor", return_value=QColor(9, 8, 7, 255)):
            custom.click()
        self.assertEqual(self.plugin.options.getBackgroundColour(), QColor(9, 8, 7, 255))
        self.assertTrue(custom.isChecked())

    def test_custom_background_cancelled(self) -> None:
        before = self.plugin.options.getBackgroundColour()
        with mock.patch.object(plugin_module.QColorDialog, "getColor", return_value=QColor()):
            self.widget._custom.click()
        self.assertEqual(self.plugin.options.getBackgroundColour(), before)
        self.assertEqual(self.widget._view.updates, 0)
        # the preset that is still current stays checked
        self.assertTrue(self.buttons(self.widget._backgrounds)[0].isChecked())

    def test_show_syncs_with_the_plugin(self) -> None:
        self.plugin.set_channels(ColourChannels.A)
        self.plugin.set_background(QColor(255, 255, 255, 255))
        self.widget.show = None
        from PyQt6.QtGui import QShowEvent

        self.widget.showEvent(QShowEvent())
        checked = [b.property("channels") for b in self.buttons(self.widget._channels) if b.isChecked()]
        self.assertEqual(checked, ["A"])
        self.assertTrue(self.buttons(self.widget._backgrounds)[2].isChecked())


if __name__ == "__main__":
    unittest.main()
