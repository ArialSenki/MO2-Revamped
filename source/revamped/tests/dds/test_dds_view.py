"""DDSWidget, the OpenGL view: its set-up, resize, paint and clean-up, with
the OpenGL classes replaced by mocks (no context is made, nothing is shown)."""

from __future__ import annotations

import unittest
from unittest import mock

import ddsrig
from DDS import DDSFile as file_module
from DDS import DDSView as view_module
from PyQt6.QtGui import QColor

from DDS.DDSFile import DDSFile

NAMES = ("QOpenGLVersionFunctionsFactory", "QOpenGLContext", "QOpenGLShaderProgram", "QOpenGLVertexArrayObject",
         "QOpenGLBuffer", "QOpenGLShader")


class Options:
    def __init__(self, colour):
        self.colour = colour

    def getBackgroundColour(self):
        return self.colour

    def getChannelMatrix(self):
        return "matrix"

    def getChannelOffset(self):
        return "offset"


def dds_file(cubemap=False, sampler="F") -> DDSFile:
    caps2 = ddsrig.CUBEMAP | ddsrig.FACES[0] if cubemap else 0
    file = DDSFile(ddsrig.make_dds(4, 4, caps2=caps2, payload=bytes(8)), "x.dds")
    file.load()
    file.glFormat.samplerType = sampler
    return file


class ViewTest(unittest.TestCase):
    def setUp(self) -> None:
        self.patches = {}
        for name in NAMES:
            patch = mock.patch.object(view_module, name, mock.MagicMock())
            self.patches[name] = patch.start()
            self.addCleanup(patch.stop)
        self.context = self.patches["QOpenGLContext"].currentContext.return_value
        self.gl = self.patches["QOpenGLVersionFunctionsFactory"].get.return_value
        self.views: list = []

    def tearDown(self) -> None:
        for view in self.views:
            view.clean = True

    def make(self, file=None, colour=QColor(1, 2, 3, 4), debug=False, checker=None):
        view = view_module.DDSWidget(file or dds_file(), Options(colour), debug, checker)
        self.views.append(view)
        return view

    def test_plain_widget(self) -> None:
        view = self.make()
        self.assertTrue(view.clean)
        self.assertIsNone(view.logger)
        self.assertEqual(view.tr("Texture"), "Texture")

    def test_debug_context_makes_a_logger(self) -> None:
        view = self.make(debug=True)
        self.assertIsNotNone(view.logger)

    def test_initialize_float_texture(self) -> None:
        view = self.make()
        file = view.ddsFile
        file.asQOpenGLTexture = mock.Mock(return_value="texture")
        view.initializeGL()
        self.assertEqual(view.texture, "texture")
        self.assertFalse(view.clean)
        shader = self.patches["QOpenGLShaderProgram"].return_value
        sources = [call.args[1] for call in shader.addShaderFromSourceCode.call_args_list]
        self.assertIn(view_module.fragmentShaderFloat, sources)
        self.assertIn(view_module.vertexShader2D, sources)
        self.context.aboutToBeDestroyed.connect.assert_called_once()

    def test_initialize_integer_textures(self) -> None:
        for sampler, expected in (("UI", view_module.fragmentShaderUInt), ("I", view_module.fragmentShaderSInt)):
            with self.subTest(sampler=sampler):
                view = self.make(dds_file(sampler=sampler))
                view.ddsFile.asQOpenGLTexture = mock.Mock(return_value=None)
                self.patches["QOpenGLShaderProgram"].reset_mock()
                view.initializeGL()
                shader = self.patches["QOpenGLShaderProgram"].return_value
                sources = [call.args[1] for call in shader.addShaderFromSourceCode.call_args_list]
                self.assertIn(expected, sources)
                self.assertIsNone(view.texture)

    def test_initialize_cubemap(self) -> None:
        for seamless in (True, False):
            with self.subTest(seamless=seamless):
                self.context.hasExtension.return_value = seamless
                self.gl.reset_mock()
                view = self.make(dds_file(cubemap=True))
                view.ddsFile.asQOpenGLTexture = mock.Mock(return_value="cube")
                view.initializeGL()
                self.assertEqual(self.gl.glEnable.called, seamless)
                shader = self.patches["QOpenGLShaderProgram"].return_value
                sources = [call.args[1] for call in shader.addShaderFromSourceCode.call_args_list]
                self.assertIn(view_module.fragmentShaderCube, sources)

    def test_initialize_with_a_logger(self) -> None:
        view = self.make()
        view.ddsFile.asQOpenGLTexture = mock.Mock(return_value=None)
        view.logger = mock.MagicMock()
        view.initializeGL()
        view.logger.initialize.assert_called_once()
        view.logger.startLogging.assert_called_once()
        callback = view.logger.messageLogged.connect.call_args.args[0]
        message = mock.Mock()
        message.message.return_value = "oops"
        with mock.patch.object(view_module, "qDebug") as debug:
            callback(message)
        debug.assert_called_once_with("OpenGL debug message: oops")

    def test_resize(self) -> None:
        view = self.make()
        view.program = mock.MagicMock()
        view.texture = mock.Mock()
        view.texture.width.return_value = 200
        view.texture.height.return_value = 100
        view.resizeGL(100, 100)
        view.program.setUniformValue.assert_called_with("aspectRatioRatio", 2.0)
        view.texture = None
        view.resizeGL(50, 100)
        view.program.setUniformValue.assert_called_with("aspectRatioRatio", 2.0)

    def test_paint_before_the_set_up(self) -> None:
        view = self.make()
        view.paintGL()
        self.gl.glDrawArrays.assert_not_called()
        view.program = mock.MagicMock()
        view.paintGL()
        self.gl.glDrawArrays.assert_not_called()

    def test_paint(self) -> None:
        for colour, checker, texture in ((QColor(1, 2, 3, 4), None, mock.MagicMock()),
                                         (QColor(), lambda: (QColor("#111"), QColor("#222")), None),
                                         (None, None, mock.MagicMock())):
            with self.subTest(colour=colour, texture=texture):
                self.gl.reset_mock()
                view = self.make(colour=colour, checker=checker)
                view.program = mock.MagicMock()
                view.transparecyProgram = mock.MagicMock()
                view.vao = mock.MagicMock()
                view.texture = texture
                view.paintGL()
                self.assertEqual(self.gl.glDrawArrays.call_count, 2)
                names = [call.args[0] for call in view.transparecyProgram.setUniformValue.call_args_list]
                self.assertIn("checkerLight", names)
                self.assertEqual("backgroundColour" in names, bool(colour and colour.isValid()))
                if texture:
                    texture.bind.assert_called_once()
                    texture.release.assert_called_once()

    def test_cleanup(self) -> None:
        view = self.make()
        view.makeCurrent = mock.Mock()
        view.doneCurrent = mock.Mock()
        # nothing set up yet: nothing to do
        view.cleanup()
        view.makeCurrent.assert_not_called()
        view.clean = False
        texture, vbo, vao = mock.Mock(), mock.Mock(), mock.Mock()
        view.texture, view.vbo, view.vao = texture, vbo, vao
        view.program = view.transparecyProgram = object()
        view.cleanup()
        for part in (texture, vbo, vao):
            part.destroy.assert_called_once()
        self.assertTrue(view.clean)
        self.assertIsNone(view.program)
        view.doneCurrent.assert_called_once()
        # a second time does nothing
        view.cleanup()
        view.makeCurrent.assert_called_once()

    def test_cleanup_without_a_texture(self) -> None:
        view = self.make()
        view.makeCurrent = view.doneCurrent = mock.Mock()
        view.clean = False
        view.vbo, view.vao = mock.Mock(), mock.Mock()
        view.cleanup()
        self.assertTrue(view.clean)

    def test_destructors_survive_a_deleted_widget(self) -> None:
        view = self.make()
        with mock.patch.object(view_module.DDSWidget, "cleanup", side_effect=RuntimeError("deleted")):
            view.__del__()
            view.__dtor__()
        with mock.patch.object(view_module.DDSWidget, "cleanup") as cleanup:
            view.__del__()
            view.__dtor__()
        self.assertEqual(cleanup.call_count, 2)

    def test_translation(self) -> None:
        self.assertEqual(view_module.tr("x"), "x")


if __name__ == "__main__":
    unittest.main()
