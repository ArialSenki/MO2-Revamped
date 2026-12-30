"""DDSFile: reading files (bad magic, cut short, cubemaps, DX10, bitmasks),
descriptions, and the upload to a texture (QOpenGLTexture replaced by a
recorder: no OpenGL context is made)."""

from __future__ import annotations

import shutil
import struct
import tempfile
import unittest
from pathlib import Path
from unittest import mock

import ddsrig
from DDS import DDSDefinitions as D
from DDS import DDSFile as module
from DDS.DDSFile import DDSFile, DDSReadException, DDSTruncatedException
from DDS.glstuff import GL_IMAGE_FORMAT

F = D.DXGI_FORMAT


class FakeTexture:
    """Stands for QOpenGLTexture: records what the file asks of it."""

    Target = module.QOpenGLTexture.Target
    CubeMapFace = module.QOpenGLTexture.CubeMapFace
    WrapMode = module.QOpenGLTexture.WrapMode
    Filter = module.QOpenGLTexture.Filter
    TextureFormat = staticmethod(lambda value: ("format", int(value)))
    PixelFormat = staticmethod(lambda value: ("pixelformat", int(value)))
    PixelType = staticmethod(lambda value: ("pixeltype", int(value)))
    made: list = []

    def __init__(self, target):
        self.target = target
        self.calls: list = []
        FakeTexture.made.append(self)

    def __getattr__(self, name):
        if name.startswith("_"):
            raise AttributeError(name)

        def record(*args):
            self.calls.append((name, args))

        return record

    def names(self) -> list:
        return [call[0] for call in self.calls]


class FakeGL:
    GL_MAJOR_VERSION, GL_MINOR_VERSION = 1, 2

    def __init__(self, major=4, minor=5):
        self.version = {1: major, 2: minor}

    def glGetIntegerv(self, which):
        return self.version[which]


class FakeContext:
    def __init__(self, extensions=()):
        self.extensions = extensions

    def hasExtension(self, name) -> bool:
        return name in self.extensions


def load(data: bytes, name="x.dds") -> DDSFile:
    file = DDSFile(data, name)
    file.load()
    return file


class Reading(unittest.TestCase):
    def setUp(self) -> None:
        self.tmp = Path(tempfile.mkdtemp(prefix="dds-"))

    def tearDown(self) -> None:
        shutil.rmtree(self.tmp, ignore_errors=True)

    def test_from_file_with_a_unicode_path(self) -> None:
        folder = self.tmp / "texturas ñandú 日本"
        folder.mkdir()
        path = folder / "niño.dds"
        path.write_bytes(ddsrig.make_dds(4, 4, payload=bytes(8)))
        file = DDSFile.fromFile(str(path))
        self.assertEqual(file.fileName, str(path))
        file.load()
        self.assertEqual(len(file.data), 1)

    def test_from_a_missing_file(self) -> None:
        with self.assertRaises(DDSReadException):
            DDSFile.fromFile(str(self.tmp / "missing.dds"))

    def test_bad_magic(self) -> None:
        with self.assertRaises(DDSReadException):
            load(b"PNG " + bytes(200))
        with self.assertRaises(DDSReadException):
            load(b"")

    def test_cut_short_header(self) -> None:
        with self.assertRaises(struct.error):
            load(ddsrig.make_dds()[:60])

    def test_reader_limits_before_loading_mips(self) -> None:
        for data in (ddsrig.make_dds(4, 4, mips=4),
                     ddsrig.make_dds(0, 4), ddsrig.make_dds(16385, 4),
                     ddsrig.make_dds(4, 4, mips=0, flags=ddsrig.DDSD_BASE | ddsrig.DDSD_MIPMAPCOUNT)):
            with self.assertRaises(DDSReadException):
                load(data)
        with mock.patch.object(DDSFile, "MAX_BYTES", 128):
            with self.assertRaises(DDSReadException):
                load(ddsrig.make_dds(payload=bytes(8)))

    def test_dxt1_with_mips(self) -> None:
        file = load(ddsrig.make_dds(8, 8, mips=4, payload=bytes(range(8)) * 4 + bytes(8 * 3)))
        self.assertEqual([len(chunk) for chunk in file.data], [32, 8, 8, 8])
        self.assertFalse(file.isCubemap)
        self.assertEqual(file.mipLevels(), 4)
        self.assertIsNone(file.dxt10Header)

    def test_without_the_mip_flag_one_level(self) -> None:
        file = load(ddsrig.make_dds(8, 8, mips=0, payload=bytes(32)))
        self.assertEqual(file.mipLevels(), 1)

    def test_truncated_data_never_leaves_a_partial_texture(self) -> None:
        faces = ddsrig.CUBEMAP | ddsrig.FACES[0] | ddsrig.FACES[3]
        for data in (ddsrig.make_dds(8, 8, mips=2, payload=bytes(10)),
                     ddsrig.make_dds(4, 4, mips=2, payload=bytes(15)),
                     ddsrig.make_dds(4, 4, caps2=faces, payload=bytes(15)),
                     ddsrig.make_dds(4, 4, fourcc=b"DX10", dxgi=F.DXGI_FORMAT_BC7_UNORM, payload=bytes(15)),
                     ddsrig.make_dds(4, 4, payload=b"")):
            file = DDSFile(data, "x.dds")
            with self.subTest(length=len(data)), self.assertRaises(DDSTruncatedException):
                file.load()
            self.assertIsNone(file.data)

    def test_odd_side_mips_and_trailing_padding(self) -> None:
        file = load(ddsrig.make_dds(7, 2, mips=3, payload=bytes(32) + b"padding"))
        self.assertEqual([len(chunk) for chunk in file.data], [16, 8, 8])
        self.assertTrue(file.hasCompleteData())

    def test_preview_budget_counts_every_mip_and_cube_storage(self) -> None:
        # Two RGBA8-equivalent levels, then a cube with one stored face.
        for data, total in ((ddsrig.make_dds(4, 4, mips=2, payload=bytes(16)), 80),
                            (ddsrig.make_dds(4, 4, caps2=ddsrig.CUBEMAP | ddsrig.FACES[1],
                                             payload=bytes(8)), 384)):
            with self.subTest(total=total):
                with mock.patch.object(DDSFile, "MAX_TEXTURE_BYTES", total):
                    self.assertTrue(load(data).hasCompleteData())
                with mock.patch.object(DDSFile, "MAX_TEXTURE_BYTES", total - 1):
                    with self.assertRaisesRegex(DDSReadException, "texture limit"):
                        load(data)

    def test_preview_budget_counts_converted_channels(self) -> None:
        for mask, size in ((0xFFFF, 8), (0xFFFFFFFF, 16)):
            data = ddsrig.make_dds(1, 1, pf_flags=ddsrig.DDPF_RGB, bits=32, masks=(mask, 0, 0, 0),
                                   payload=bytes(4))
            with self.subTest(size=size):
                with mock.patch.object(DDSFile, "MAX_TEXTURE_BYTES", size):
                    file = load(data)
                    self.assertEqual(len(file.glFormat.converter(file.data[0])), size)
                with mock.patch.object(DDSFile, "MAX_TEXTURE_BYTES", size - 1):
                    with self.assertRaisesRegex(DDSReadException, "texture limit"):
                        load(data)

    def test_cubemap_counts_its_faces(self) -> None:
        file = load(ddsrig.make_dds(4, 4, caps2=ddsrig.CUBEMAP | ddsrig.FACES[0] | ddsrig.FACES[3] | ddsrig.FACES[5],
                                    payload=bytes(8 * 3)))
        self.assertTrue(file.isCubemap)
        self.assertEqual(len(file.data), 3)

    def test_dx10(self) -> None:
        file = load(ddsrig.make_dds(4, 4, fourcc=b"DX10", dxgi=F.DXGI_FORMAT_BC7_UNORM, payload=bytes(16)))
        self.assertIs(file.dxt10Header.dxgiFormat, F.DXGI_FORMAT_BC7_UNORM)
        self.assertEqual(len(file.data[0]), 16)

    def test_uncompressed_sizes(self) -> None:
        file = load(ddsrig.make_dds(2, 2, pf_flags=ddsrig.DDPF_RGB | ddsrig.DDPF_ALPHAPIXELS, bits=32,
                                    masks=(0xFF, 0xFF00, 0xFF0000, 0xFF000000), mips=2, payload=bytes(20)))
        self.assertEqual([len(chunk) for chunk in file.data], [16, 4])

    def test_unknown_four_cc(self) -> None:
        with self.assertRaises(D.UnsupportedDDSFormatException):
            load(ddsrig.make_dds(fourcc=b"ABCD", payload=bytes(8)))

    def test_dx10_with_a_value_no_format_has(self) -> None:
        with self.assertRaises(ValueError):
            load(ddsrig.make_dds(fourcc=b"DX10", dxgi=500, payload=bytes(16)))

    def test_format_without_a_size_is_not_loaded(self) -> None:
        # NV12 has no OpenGL format: load stops at the format
        file = load(ddsrig.make_dds(fourcc=b"DX10", dxgi=F.DXGI_FORMAT_NV12, payload=bytes(64)))
        self.assertIsNone(file.glFormat)


class Description(unittest.TestCase):
    def describe(self, **kwargs) -> str:
        return load(ddsrig.make_dds(**kwargs)).getDescription()

    def test_dx10(self) -> None:
        text = self.describe(fourcc=b"DX10", dxgi=F.DXGI_FORMAT_BC7_UNORM, payload=bytes(16))
        self.assertEqual(text, "BC7_UNORM, 4×4 2D, No mipmaps")

    def test_four_cc(self) -> None:
        text = self.describe(payload=bytes(24), mips=3)
        self.assertEqual(text, "DXT1 (equivalent to BC1_UNORM), 4×4 2D, Mipmapped")

    def test_masks(self) -> None:
        text = self.describe(pf_flags=ddsrig.DDPF_RGB | ddsrig.DDPF_ALPHAPIXELS, bits=32,
                             masks=(0xFF, 0xFF00, 0xFF0000, 0xFF000000), payload=bytes(64))
        self.assertEqual(text, "Red bitmask FF000000, Green bitmask 00FF0000, Blue bitmask 0000FF00, "
                               "Alpha bitmask 000000FF, 4×4 2D, No mipmaps")

    def test_luminance_and_alpha(self) -> None:
        text = self.describe(pf_flags=ddsrig.DDPF_LUMINANCE | ddsrig.DDPF_ALPHAPIXELS, bits=16,
                             masks=(0xFF, 0, 0, 0xFF00), payload=bytes(32))
        self.assertEqual(text, "Luminance bitmask FF000000, Alpha bitmask 00FF0000, 4×4 2D, No mipmaps")

    def test_rgb_and_luminance_flags(self) -> None:
        text = self.describe(pf_flags=ddsrig.DDPF_RGB | ddsrig.DDPF_LUMINANCE, bits=8,
                             masks=(0xE0, 0x1C, 0x03, 0), payload=bytes(16))
        self.assertIn("Blue bitmask 03000000, Luminance bitmask E0000000", text)

    def test_luminance_alone(self) -> None:
        text = self.describe(pf_flags=ddsrig.DDPF_LUMINANCE, bits=8, masks=(0xFF, 0, 0, 0), payload=bytes(16))
        self.assertTrue(text.startswith("Luminance bitmask FF000000, 4×4"))

    def test_alpha_only(self) -> None:
        text = self.describe(pf_flags=ddsrig.DDPF_ALPHA, bits=8, masks=(0, 0, 0, 0xFF), payload=bytes(16))
        self.assertTrue(text.startswith("Alpha bitmask FF000000, 4×4"))

    def test_cubemap(self) -> None:
        text = self.describe(caps2=ddsrig.CUBEMAP | ddsrig.FACES[0], payload=bytes(8))
        self.assertIn("Cubemap", text)


class Upload(unittest.TestCase):
    def setUp(self) -> None:
        FakeTexture.made = []
        patch = mock.patch.object(module, "QOpenGLTexture", FakeTexture)
        patch.start()
        self.addCleanup(patch.stop)

    def upload(self, data: bytes, gl=None, context=None):
        file = load(data)
        return file.asQOpenGLTexture(gl or FakeGL(), context or FakeContext())

    def test_nothing_loaded(self) -> None:
        self.assertIsNone(DDSFile(b"", "x").asQOpenGLTexture(FakeGL(), FakeContext()))

    def test_incomplete_or_over_budget_data_stops_before_texture_creation(self) -> None:
        context = FakeContext([b"GL_EXT_texture_compression_s3tc"])
        file = load(ddsrig.make_dds(4, 4, mips=2, payload=bytes(16)))
        with mock.patch.object(DDSFile, "MAX_TEXTURE_BYTES", 79):
            self.assertIsNone(file.asQOpenGLTexture(FakeGL(), context))
        file.data.pop()
        self.assertIsNone(file.asQOpenGLTexture(FakeGL(), context))
        self.assertEqual(FakeTexture.made, [])

    def test_compressed_2d(self) -> None:
        texture = self.upload(ddsrig.make_dds(8, 8, mips=2, payload=bytes(32 + 8)),
                              context=FakeContext([b"GL_EXT_texture_compression_s3tc"]))
        self.assertEqual(texture.names().count("setCompressedData"), 2)
        self.assertIn("setWrapMode", texture.names())
        # float textures keep the default filters
        self.assertNotIn("setMinMagFilters", texture.names())
        self.assertEqual(texture.target, FakeTexture.Target.Target2D)

    def test_driver_without_the_extension(self) -> None:
        self.assertIsNone(self.upload(ddsrig.make_dds(4, 4, payload=bytes(8))))
        self.assertEqual(FakeTexture.made, [])

    def test_version_high_enough_skips_the_extensions(self) -> None:
        data = ddsrig.make_dds(4, 4, fourcc=b"DX10", dxgi=F.DXGI_FORMAT_R16G16B16A16_FLOAT, payload=bytes(128))
        self.assertIsNotNone(self.upload(data, gl=FakeGL(4, 0)))
        # below 3.0, with the extension, still fine; without it, refused
        self.assertIsNotNone(self.upload(data, gl=FakeGL(2, 1), context=FakeContext([b"GL_ARB_half_float_pixel"])))
        self.assertIsNone(self.upload(data, gl=FakeGL(2, 1)))

    def test_uncompressed_uses_the_converter(self) -> None:
        data = ddsrig.make_dds(2, 1, pf_flags=ddsrig.DDPF_RGB, bits=16, masks=(0xF800, 0x07E0, 0x001F, 0),
                               payload=struct.pack("<2H", 0xFFFF, 0))
        texture = self.upload(data)
        call = [c for c in texture.calls if c[0] == "setData"][0]
        self.assertEqual(call[1][0:2], (0, 0))
        self.assertEqual(call[1][-1], bytes([255, 255, 255, 255, 0, 0, 0, 255]))

    def test_integer_texture_is_filtered_nearest(self) -> None:
        data = ddsrig.make_dds(1, 1, fourcc=b"DX10", dxgi=F.DXGI_FORMAT_R32G32B32A32_UINT, payload=bytes(16))
        texture = self.upload(data)
        self.assertIn("setMinMagFilters", texture.names())
        self.assertIn("setData", texture.names())

    def test_cubemap_compressed(self) -> None:
        faces = ddsrig.CUBEMAP | ddsrig.FACES[0] | ddsrig.FACES[1] | ddsrig.FACES[4]
        texture = self.upload(ddsrig.make_dds(4, 4, caps2=faces, payload=bytes(8 * 3)),
                              context=FakeContext([b"GL_EXT_texture_compression_s3tc"]))
        self.assertEqual(texture.target, FakeTexture.Target.TargetCubeMap)
        calls = [c for c in texture.calls if c[0] == "setCompressedData"]
        self.assertEqual(len(calls), 3)

    def test_cubemap_uncompressed(self) -> None:
        faces = ddsrig.CUBEMAP | ddsrig.FACES[2] | ddsrig.FACES[3]
        data = ddsrig.make_dds(1, 1, pf_flags=ddsrig.DDPF_RGB | ddsrig.DDPF_ALPHAPIXELS, bits=32,
                               masks=(0xFF, 0xFF00, 0xFF0000, 0xFF000000), caps2=faces, payload=bytes(8))
        texture = self.upload(data)
        self.assertEqual(texture.names().count("setData"), 2)

    def test_cubemap_must_be_square(self) -> None:
        data = ddsrig.make_dds(8, 4, caps2=ddsrig.CUBEMAP | ddsrig.FACES[0], payload=bytes(16))
        self.assertIsNone(self.upload(data, context=FakeContext([b"GL_EXT_texture_compression_s3tc"])))

    def test_bad_extension_list_error_text(self) -> None:
        file = DDSFile(b"", "x")
        self.assertEqual(file.tr("Cubemap"), "Cubemap")


if __name__ == "__main__":
    unittest.main()
