"""DDS definitions: headers, the OpenGL format of every DXGI format and of the
bitmask pixel formats (with their converters), sizes of mip levels."""

from __future__ import annotations

import io
import struct
import unittest

import ddsrig
from DDS import DDSDefinitions as D
from DDS.glstuff import CompressedGLTextureFormat, GL_IMAGE_FORMAT, GLTextureFormat, UncompressedGLTextureFormat

PF = D.DDS_PIXELFORMAT


def pixel_format(flags, bits=0, masks=(0, 0, 0, 0), fourcc=b"\0\0\0\0"):
    return PF(struct.pack("<II4sI4s4s4s4s", 32, flags, fourcc, bits, *(ddsrig.mask(m) for m in masks)))


class Headers(unittest.TestCase):
    def test_header_round_trip(self) -> None:
        data = ddsrig.make_dds(8, 4, mips=3, caps2=ddsrig.CUBEMAP, fourcc=b"DXT5")
        header = D.DDS_HEADER(data[4:128])
        self.assertEqual((header.dwWidth, header.dwHeight, header.dwMipMapCount), (8, 4, 3))
        self.assertEqual(header.ddspf.dwFourCC, b"DXT5")
        self.assertEqual(header.dwReserved1, [0] * 11)
        self.assertTrue(header.dwCaps2 & D.DDS_HEADER.Caps2.DDSCAPS2_CUBEMAP)

    def test_stream_reads(self) -> None:
        header = D.DDS_HEADER()
        header.fromStream(io.BytesIO(ddsrig.make_dds(2, 2)[4:]))
        self.assertEqual(header.dwWidth, 2)
        dxt10 = D.DDS_HEADER_DXT10()
        dxt10.fromStream(io.BytesIO(struct.pack("<IIIII", 71, 3, 0, 1, 0)))
        self.assertEqual(dxt10.dxgiFormat, D.DXGI_FORMAT.DXGI_FORMAT_BC1_UNORM)

    def test_cut_short_header(self) -> None:
        with self.assertRaises(struct.error):
            D.DDS_HEADER(ddsrig.make_dds()[4:100])

    def test_default_header_is_empty(self) -> None:
        self.assertEqual(D.DDS_HEADER().dwWidth, 0)


class FourCC(unittest.TestCase):
    def test_known_codes(self) -> None:
        for code in (b"DXT1", b"DXT3", b"DXT5", b"BC4U", b"BC4S", b"ATI2", b"BC5U", b"BC5S", b"RGBG", b"GRGB",
                     *(n.to_bytes(4, "little") for n in (36, 110, 111, 112, 113, 114, 115, 116))):
            with self.subTest(code=code):
                self.assertIsNotNone(D.fourCCToDXGI(code))

    def test_unknown_code(self) -> None:
        self.assertIsNone(D.fourCCToDXGI(b"ABCD"))
        self.assertIsNone(D.fourCCToDXGI(b"DX10"))


class DxgiFormats(unittest.TestCase):
    def test_every_format_has_an_entry(self) -> None:
        for member in D.DXGI_FORMAT:
            with self.subTest(member=member.name):
                self.assertIn(member, D.dxgiToGL)

    def test_every_format_through_getGLFormat(self) -> None:
        for member in D.DXGI_FORMAT:
            if int(member) == 0:
                continue
            with self.subTest(member=member.name):
                dxt10 = D.DDS_HEADER_DXT10(struct.pack("<IIIII", int(member), 3, 0, 1, 0))
                found = D.getGLFormat(pixel_format(PF.Flags.DDPF_FOURCC, fourcc=b"DX10"), dxt10)
                self.assertIs(found, D.dxgiToGL[member])
                if found is not None:
                    self.assertIsInstance(found, GLTextureFormat)
                    self.assertIn(found.samplerType, ("F", "I", "UI"))

    def test_sampler_types(self) -> None:
        self.assertEqual(D.dxgiToGL[D.DXGI_FORMAT.DXGI_FORMAT_R32G32B32A32_UINT].samplerType, "UI")
        self.assertEqual(D.dxgiToGL[D.DXGI_FORMAT.DXGI_FORMAT_R32G32B32A32_SINT].samplerType, "I")
        self.assertEqual(D.dxgiToGL[D.DXGI_FORMAT.DXGI_FORMAT_R32G32B32A32_FLOAT].samplerType, "F")

    def test_identity_converter(self) -> None:
        plain = UncompressedGLTextureFormat(None, GL_IMAGE_FORMAT.GL_RGBA8, GL_IMAGE_FORMAT.GL_RGBA,
                                            GL_IMAGE_FORMAT.GL_UNSIGNED_BYTE)
        self.assertEqual(plain.converter(b"abc"), b"abc")
        self.assertFalse(plain.compressed)
        packed = CompressedGLTextureFormat(None, GL_IMAGE_FORMAT.GL_COMPRESSED_RGB)
        self.assertTrue(packed.compressed)

    def test_fourcc_through_getGLFormat(self) -> None:
        found = D.getGLFormat(pixel_format(PF.Flags.DDPF_FOURCC, fourcc=b"DXT1"))
        self.assertTrue(found.compressed)

    def test_dx10_without_its_header(self) -> None:
        with self.assertRaises(D.UnsupportedDDSFormatException):
            D.getGLFormat(pixel_format(PF.Flags.DDPF_FOURCC, fourcc=b"DX10"))

    def test_unknown_format_is_refused(self) -> None:
        # a four character code with no DXGI format, and a DX10 header saying UNKNOWN
        with self.assertRaises(D.UnsupportedDDSFormatException):
            D.getGLFormat(pixel_format(PF.Flags.DDPF_FOURCC, fourcc=b"ABCD"))
        unknown = D.DDS_HEADER_DXT10(struct.pack("<IIIII", 0, 3, 0, 1, 0))
        with self.assertRaises(D.UnsupportedDDSFormatException):
            D.getGLFormat(pixel_format(PF.Flags.DDPF_FOURCC, fourcc=b"DX10"), unknown)

    def test_no_flags_is_refused(self) -> None:
        with self.assertRaises(D.UnsupportedDDSFormatException):
            D.getGLFormat(pixel_format(0))


class Bitmasks(unittest.TestCase):
    def convert(self, flags, bits, masks, data):
        found = D.getGLFormat(pixel_format(flags, bits, masks))
        return found, found.converter(data)

    def test_rgba8_needs_no_conversion(self) -> None:
        found = D.getGLFormat(pixel_format(PF.Flags.DDPF_RGB | PF.Flags.DDPF_ALPHAPIXELS, 32,
                                           (0xFF, 0xFF00, 0xFF0000, 0xFF000000)))
        self.assertIsInstance(found, UncompressedGLTextureFormat)
        self.assertEqual(found.type, GL_IMAGE_FORMAT.GL_UNSIGNED_BYTE)
        self.assertEqual(found.converter(b"1234"), b"1234")

    def test_bgra8(self) -> None:
        found, out = self.convert(PF.Flags.DDPF_RGB | PF.Flags.DDPF_ALPHAPIXELS, 32,
                                  (0xFF0000, 0xFF00, 0xFF, 0xFF000000), bytes([1, 2, 3, 4]))
        self.assertEqual(found.format, GL_IMAGE_FORMAT.GL_BGRA)
        self.assertEqual(len(out), 4)

    def test_four_four_four_four(self) -> None:
        found = D.getGLFormat(pixel_format(PF.Flags.DDPF_RGB | PF.Flags.DDPF_ALPHAPIXELS, 16,
                                           (0xF, 0xF0, 0xF00, 0xF000)))
        self.assertEqual(found.type, GL_IMAGE_FORMAT.GL_UNSIGNED_SHORT_4_4_4_4_REV)

    def test_rgb565_is_converted(self) -> None:
        found, out = self.convert(PF.Flags.DDPF_RGB, 16, (0xF800, 0x07E0, 0x001F, 0),
                                  struct.pack("<2H", 0xFFFF, 0x0000))
        self.assertEqual(found.type, GL_IMAGE_FORMAT.GL_UNSIGNED_BYTE)
        self.assertEqual(out[:4], bytes([255, 255, 255, 255]))
        self.assertEqual(out[4:], bytes([0, 0, 0, 255]))

    def test_rgb24_goes_up_as_it_is(self) -> None:
        found, out = self.convert(PF.Flags.DDPF_RGB, 24, (0xFF, 0xFF00, 0xFF0000, 0),
                                  bytes([255, 0, 0, 0, 0, 255]))
        self.assertEqual(found.format, GL_IMAGE_FORMAT.GL_RGB)
        self.assertEqual(out, bytes([255, 0, 0, 0, 0, 255]))

    def test_bgr24_goes_up_as_it_is(self) -> None:
        found, out = self.convert(PF.Flags.DDPF_RGB, 24, (0xFF0000, 0xFF00, 0xFF, 0),
                                  bytes([255, 0, 0, 0, 0, 255]))
        self.assertEqual(found.format, GL_IMAGE_FORMAT.GL_BGR)
        self.assertEqual(out, bytes([255, 0, 0, 0, 0, 255]))

    def test_odd_24_bit_masks_are_converted(self) -> None:
        # green and blue share the 3 bytes unevenly: 8-8-8 bits but green first
        found, out = self.convert(PF.Flags.DDPF_RGB, 24, (0xFF00, 0xFF0000, 0xFF, 0),
                                  bytes([255, 0, 0]))
        self.assertEqual(len(out), 4)

    def test_luminance8(self) -> None:
        found, out = self.convert(PF.Flags.DDPF_LUMINANCE, 8, (0xFF, 0, 0, 0), bytes([0, 128, 255]))
        self.assertEqual(found.format, GL_IMAGE_FORMAT.GL_LUMINANCE)
        self.assertEqual(out, bytes([0, 128, 255]))

    def test_luminance4_is_converted(self) -> None:
        found, out = self.convert(PF.Flags.DDPF_LUMINANCE, 8, (0x0F, 0, 0, 0), bytes([0x0F, 0]))
        self.assertEqual(out, bytes([255, 255, 255, 255, 0, 0, 0, 255]))

    def test_luminance16_gives_16_bit_channels(self) -> None:
        found, out = self.convert(PF.Flags.DDPF_LUMINANCE, 16, (0xFFFF, 0, 0, 0), struct.pack("<H", 0xFFFF))
        self.assertEqual(found.format, GL_IMAGE_FORMAT.GL_LUMINANCE)
        self.assertEqual(found.type, GL_IMAGE_FORMAT.GL_UNSIGNED_SHORT)
        self.assertEqual(out, struct.pack("<H", 0xFFFF))

    def test_wide_channels_keep_their_bits(self) -> None:
        found, out = self.convert(PF.Flags.DDPF_RGB | PF.Flags.DDPF_ALPHAPIXELS, 32,
                                  (0xFFFF0000, 0xFFFF, 0, 0), struct.pack("<I", 0xFFFF0000))
        self.assertEqual(found.type, GL_IMAGE_FORMAT.GL_UNSIGNED_SHORT)
        self.assertEqual(struct.unpack("=4H", out), (0, 0, 65535, 65535))

    def test_alpha8(self) -> None:
        found, out = self.convert(PF.Flags.DDPF_ALPHA, 8, (0, 0, 0, 0xFF), bytes([255, 0]))
        self.assertEqual(out[:4], bytes([0, 0, 0, 255]))
        self.assertEqual(out[4:], bytes([0, 0, 0, 0]))

    def test_alpha_through_the_pixels_flag(self) -> None:
        found = D.getGLFormat(pixel_format(PF.Flags.DDPF_ALPHAPIXELS | PF.Flags.DDPF_LUMINANCE, 16,
                                           (0xFF, 0, 0, 0xFF00)))
        self.assertFalse(found.compressed)

    def test_32_bit_channels(self) -> None:
        found, out = self.convert(PF.Flags.DDPF_RGB, 32, (0xFFFFFFFF, 0, 0, 0), struct.pack("<I", 0xFFFFFFFF))
        self.assertEqual(found.type, GL_IMAGE_FORMAT.GL_UNSIGNED_INT)
        self.assertEqual(struct.unpack("=4I", out)[2], 0xFFFFFFFF)

    def test_yuv_masks_read_like_rgb(self) -> None:
        found = D.getGLFormat(pixel_format(PF.Flags.DDPF_YUV, 8, (0xE0, 0x1C, 0x03, 0)))
        self.assertFalse(found.compressed)

    def test_mixed_sizes(self) -> None:
        # 5-5-5-1 is not one channel size
        found, out = self.convert(PF.Flags.DDPF_RGB | PF.Flags.DDPF_ALPHAPIXELS, 16,
                                  (0x7C00, 0x03E0, 0x001F, 0x8000), struct.pack("<H", 0x7FFF))
        self.assertEqual(out[:3], bytes([255, 255, 255]))
        self.assertEqual(out[3], 0)

    def test_the_first_bit_of_a_high_byte(self) -> None:
        found = D.getGLFormat(pixel_format(PF.Flags.DDPF_ALPHA, 32, (0, 0, 0, 0xFF000000)))
        self.assertFalse(found.compressed)


class Converters(unittest.TestCase):
    def test_byte_counts(self) -> None:
        for count in (1, 2, 3, 4):
            with self.subTest(count=count):
                mask = (0xFF).to_bytes(count, "little")
                convert, internal, fmt, kind = D.buildConverter(count, bitmasks={"r": mask, "luminance": mask,
                                                                                   "a": mask})
                self.assertEqual(len(convert(bytes([255]) * count)), 4)
                self.assertEqual(fmt, GL_IMAGE_FORMAT.GL_BGRA)

    def test_int_masks_and_wide_components(self) -> None:
        convert, internal, fmt, kind = D.buildConverter(4, usedBitCounts={24}, intmasks=(0xFF, 0xFF00, 0xFF0000, 0))
        self.assertEqual(kind, GL_IMAGE_FORMAT.GL_UNSIGNED_INT)
        self.assertEqual(len(convert(bytes(4))), 16)
        self.assertEqual(struct.unpack("=4I", convert(struct.pack("<I", 0xFFFFFF)))[2], 2 ** 32 - 1)
        convert, internal, fmt, kind = D.buildConverter(2, usedBitCounts={16}, intmasks=(1, 2, 4, 8))
        self.assertEqual(kind, GL_IMAGE_FORMAT.GL_UNSIGNED_SHORT)
        self.assertEqual(struct.unpack("=4H", convert(struct.pack("<H", 1)))[2], 65535)

    def test_all_channel_masks(self) -> None:
        masks = {c: ddsrig.mask(m, 2) for c, m in (("r", 0xF800), ("g", 0x07E0), ("b", 0x001F))}
        convert, *_ = D.buildConverter(2, usedBitCounts={5, 6}, bitmasks=masks)
        self.assertEqual(convert(struct.pack("<H", 0xF800))[:4], bytes([0, 0, 255, 255]))


class Sizes(unittest.TestCase):
    def test_block_compressed(self) -> None:
        f = D.DXGI_FORMAT
        self.assertEqual(D.sizeFromFormat(f.DXGI_FORMAT_BC1_UNORM, 4, 4), 8)
        self.assertEqual(D.sizeFromFormat(f.DXGI_FORMAT_BC1_UNORM, 1, 1), 8)
        self.assertEqual(D.sizeFromFormat(f.DXGI_FORMAT_BC4_SNORM, 9, 5), 3 * 2 * 8)
        self.assertEqual(D.sizeFromFormat(f.DXGI_FORMAT_BC3_UNORM, 8, 8), 4 * 16)
        self.assertEqual(D.sizeFromFormat(f.DXGI_FORMAT_BC7_UNORM, 5, 5), 4 * 16)

    def test_uncompressed(self) -> None:
        f = D.DXGI_FORMAT
        self.assertEqual(D.sizeFromFormat(f.DXGI_FORMAT_R8G8B8A8_UNORM, 2, 2), 16)
        self.assertEqual(D.sizeFromFormat(f.DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 1), 16)
        self.assertEqual(D.sizeFromFormat(f.DXGI_FORMAT_R16_UNORM, 3, 3), 18)

    def test_formats_without_a_size(self) -> None:
        self.assertIsNone(D.sizeFromFormat(D.DXGI_FORMAT.DXGI_FORMAT_NV12, 4, 4))


if __name__ == "__main__":
    unittest.main()
