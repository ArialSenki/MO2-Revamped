import io

from PyQt6.QtCore import QCoreApplication, qCritical, QFile, QIODeviceBase
from PyQt6.QtOpenGL import QOpenGLTexture

from . import DDSDefinitions
from .glstuff import GL_IMAGE_FORMAT, GLTextureFormat


class DDSReadException(Exception):
    """Thrown if there was an error reading a DDS file"""
    pass


class DDSTruncatedException(DDSReadException):
    """A complete face or mip level was not available."""


ddsCubemapFaces = {
    DDSDefinitions.DDS_HEADER.Caps2.DDSCAPS2_CUBEMAP_POSITIVEX: QOpenGLTexture.CubeMapFace.CubeMapPositiveX,
    DDSDefinitions.DDS_HEADER.Caps2.DDSCAPS2_CUBEMAP_NEGATIVEX: QOpenGLTexture.CubeMapFace.CubeMapNegativeX,
    DDSDefinitions.DDS_HEADER.Caps2.DDSCAPS2_CUBEMAP_POSITIVEY: QOpenGLTexture.CubeMapFace.CubeMapPositiveY,
    DDSDefinitions.DDS_HEADER.Caps2.DDSCAPS2_CUBEMAP_NEGATIVEY: QOpenGLTexture.CubeMapFace.CubeMapNegativeY,
    DDSDefinitions.DDS_HEADER.Caps2.DDSCAPS2_CUBEMAP_POSITIVEZ: QOpenGLTexture.CubeMapFace.CubeMapPositiveZ,
    DDSDefinitions.DDS_HEADER.Caps2.DDSCAPS2_CUBEMAP_NEGATIVEZ: QOpenGLTexture.CubeMapFace.CubeMapNegativeZ}


class DDSFile:
    MAX_BYTES = 256 * 1024 * 1024
    # Allow an 8K RGBA8-equivalent preview with its full mip chain.
    MAX_TEXTURE_BYTES = 384 * 1024 * 1024

    def __init__(self, fileData: bytes, fileName: str):
        self.fileName = fileName
        self.header = DDSDefinitions.DDS_HEADER()
        self.dxt10Header = None
        self.glFormat: GLTextureFormat = None
        self.fileData = fileData
        self.data = None
        self.isCubemap = None

    @classmethod
    def fromFile(cls, fileName: str):
        file = QFile(fileName)
        if file.open(QIODeviceBase.OpenModeFlag.ReadOnly):
            size = file.size()
            if not 128 <= size <= cls.MAX_BYTES:
                raise DDSReadException("Invalid DDS preview size")
            fileData = file.read(size)
            if len(fileData) != size:
                raise DDSTruncatedException()
        else:
            raise DDSReadException()
        return cls(bytes(fileData), fileName)

    def load(self):
        self.data = None
        self.dxt10Header = None
        if len(self.fileData) > self.MAX_BYTES:
            raise DDSReadException("Invalid DDS preview size")
        with io.BytesIO(self.fileData) as file:
            magicNumber = file.read(4)
            if magicNumber != DDSDefinitions.DDS_MAGIC_NUMBER:
                qCritical(self.tr("Magic number mismatch."))
                raise DDSReadException()

            self.header.fromStream(file)

            if (self.header.ddspf.dwFlags & DDSDefinitions.DDS_PIXELFORMAT.Flags.DDPF_FOURCC
                    and self.header.ddspf.dwFourCC == b"DX10"):
                self.dxt10Header = DDSDefinitions.DDS_HEADER_DXT10()
                self.dxt10Header.fromStream(file)

            self.isCubemap = bool(self.header.dwCaps2 & DDSDefinitions.DDS_HEADER.Caps2.DDSCAPS2_CUBEMAP)
            self.glFormat = DDSDefinitions.getGLFormat(self.header.ddspf, self.dxt10Header)
            sizes = self._levelSizes()
            if not sizes:
                return  # The preview reports unsupported OpenGL formats separately.
            if sum(sizes) > len(self.fileData) - file.tell():
                raise DDSTruncatedException()
            chunks = []
            for size in sizes:
                chunk = file.read(size)
                if len(chunk) != size:
                    raise DDSTruncatedException()
                chunks.append(chunk)
            self.data = chunks

    def _levelSizes(self):
        """Check storage for the whole texture before reading or uploading a level."""
        width, height = self.header.dwWidth, self.header.dwHeight
        levels = self.mipLevels()
        if not DDSDefinitions.validPreviewDimensions(width, height, levels):
            raise DDSReadException("Invalid DDS dimensions or mip count")
        cubemap = self.header.dwCaps2 & DDSDefinitions.DDS_HEADER.Caps2.DDSCAPS2_CUBEMAP
        faces = sum(1 for face in ddsCubemapFaces if self.header.dwCaps2 & face) if cubemap else 1
        if not faces or width * height * faces > 67108864:
            raise DDSReadException("DDS preview exceeds pixel limit")
        if self.glFormat is None:
            return []

        pf = self.header.ddspf
        dxgi = None
        if pf.dwFlags & DDSDefinitions.DDS_PIXELFORMAT.Flags.DDPF_FOURCC:
            dxgi = self.dxt10Header.dxgiFormat if self.dxt10Header else DDSDefinitions.fourCCToDXGI(pf.dwFourCC)
        # Legacy channel masks can expand to four 16- or 32-bit components.
        expanded = {GL_IMAGE_FORMAT.GL_RGBA16: 8, GL_IMAGE_FORMAT.GL_RGBA32F: 16}.get(
            self.glFormat.internalFormat, 4)
        # OpenGL reserves a complete cube even if the DDS supplies only some faces.
        storageFaces = len(ddsCubemapFaces) if cubemap else 1
        remaining = self.MAX_TEXTURE_BYTES
        sizes = []
        for _ in range(levels):
            if dxgi is not None:
                size = DDSDefinitions.sizeFromFormat(dxgi, width, height)
            else:
                size = width * height * ((pf.dwRGBBitCount + 7) // 8)
            if not size or size < 0:
                raise DDSReadException("Unknown DDS level size")
            remaining -= max(size, width * height * expanded) * storageFaces
            if remaining < 0:
                raise DDSReadException("DDS preview exceeds texture limit")
            sizes.append(size)
            width, height = max(width // 2, 1), max(height // 2, 1)
        return sizes * faces

    def hasCompleteData(self):
        if not self.data or self.glFormat is None:
            return False
        try:
            return [len(chunk) for chunk in self.data] == self._levelSizes()
        except DDSReadException:
            return False

    def getDescription(self):
        format = ""
        # DX10 header says the format enum
        if self.dxt10Header is not None:
            format = self.dxt10Header.dxgiFormat.name.replace("DXGI_FORMAT_", "")
        # Pixel Format says the FourCC
        elif self.header.ddspf.dwFlags & DDSDefinitions.DDS_PIXELFORMAT.Flags.DDPF_FOURCC:
            fourCC = self.header.ddspf.dwFourCC
            format = self.tr("{0} (equivalent to {1})").format(fourCC.decode('ascii'),
                                                                 DDSDefinitions.fourCCToDXGI(fourCC).name.replace(
                                                                     "DXGI_FORMAT_", ""))
        # We've got bitmasks for the colour channels
        else:
            # This could be prettier if there was logic to detect that certain common bitmasks represented things more easily represented, like RGBA8
            if self.header.ddspf.dwFlags & (
                DDSDefinitions.DDS_PIXELFORMAT.Flags.DDPF_RGB | DDSDefinitions.DDS_PIXELFORMAT.Flags.DDPF_YUV):
                format += self.tr("Red bitmask {0}, Green bitmask {1}, Blue bitmask {2}").format(
                    self.header.ddspf.dwRBitMask.hex().upper(), self.header.ddspf.dwGBitMask.hex().upper(),
                    self.header.ddspf.dwBBitMask.hex().upper())
            if self.header.ddspf.dwFlags & DDSDefinitions.DDS_PIXELFORMAT.Flags.DDPF_LUMINANCE:
                if format != "":
                    format += ", "
                format += self.tr("Luminance bitmask {0}").format(self.header.ddspf.dwRBitMask.hex().upper())
            if self.header.ddspf.dwFlags & (
                DDSDefinitions.DDS_PIXELFORMAT.Flags.DDPF_ALPHA | DDSDefinitions.DDS_PIXELFORMAT.Flags.DDPF_ALPHAPIXELS):
                if format != "":
                    format += ", "
                format += self.tr("Alpha bitmask {0}").format(self.header.ddspf.dwABitMask.hex().upper())

        size = self.tr("{0}×{1}").format(self.header.dwWidth, self.header.dwHeight)

        dimensions = self.tr("Cubemap") if self.isCubemap else self.tr("2D")

        mipmaps = self.tr("Mipmapped") if self.mipLevels() != 1 else self.tr("No mipmaps")

        return self.tr("{0}, {1} {2}, {3}").format(format, size, dimensions, mipmaps)

    def mipLevels(self):
        if self.header.dwFlags & DDSDefinitions.DDS_HEADER.Flags.DDSD_MIPMAPCOUNT:
            return self.header.dwMipMapCount
        else:
            return 1

    def asQOpenGLTexture(self, gl, context):
        if not self.hasCompleteData():
            return

        if self.glFormat.requirements:
            minVersion, extensions = self.glFormat.requirements
            glVersion = (gl.glGetIntegerv(gl.GL_MAJOR_VERSION), gl.glGetIntegerv(gl.GL_MINOR_VERSION))
            if glVersion < minVersion or minVersion < (1, 0):
                compatible = False
                for extension in extensions:
                    if context.hasExtension(extension):
                        compatible = True
                        break
                if not compatible:
                    qCritical(self.tr("OpenGL driver incompatible with texture format."))
                    return None

        if self.header.dwCaps2 & DDSDefinitions.DDS_HEADER.Caps2.DDSCAPS2_CUBEMAP:
            texture = QOpenGLTexture(QOpenGLTexture.Target.TargetCubeMap)
            if self.header.dwWidth != self.header.dwHeight:
                qCritical(self.tr("Cubemap faces must be square"))
                return None
        else:
            # Assume GL_TEXTURE_2D for now
            texture = QOpenGLTexture(QOpenGLTexture.Target.Target2D)
        # Assume single layer for now
        # self.texture.setLayers(1)
        mipCount = self.mipLevels()
        texture.setAutoMipMapGenerationEnabled(False)
        texture.setMipLevels(mipCount)
        texture.setMipLevelRange(0, mipCount - 1)
        texture.setSize(self.header.dwWidth, self.header.dwHeight)
        texture.setFormat(QOpenGLTexture.TextureFormat(self.glFormat.internalFormat))
        texture.allocateStorage()

        if self.header.dwCaps2 & DDSDefinitions.DDS_HEADER.Caps2.DDSCAPS2_CUBEMAP:
            # MO 2.5.0 dropped the Radeon-only path (no direct state access) that crashed on
            # newer drivers; some cubemaps failed to render with or without it
            faceIndex = 0
            for face in ddsCubemapFaces:
                if self.header.dwCaps2 & face:
                    for i in range(mipCount):
                        if self.glFormat.compressed:
                            texture.setCompressedData(i, 0, ddsCubemapFaces[face],
                                                      len(self.data[faceIndex * mipCount + i]),
                                                      self.data[faceIndex * mipCount + i])
                        else:
                            texture.setData(i, 0, ddsCubemapFaces[face], QOpenGLTexture.PixelFormat(self.glFormat.format), QOpenGLTexture.PixelType(self.glFormat.type),
                                            self.glFormat.converter(self.data[faceIndex * mipCount + i]))
                    faceIndex += 1
        else:
            for i in range(mipCount):
                if self.glFormat.compressed:
                    texture.setCompressedData(i, 0, len(self.data[i]), self.data[i])
                else:

                    texture.setData(i, 0, QOpenGLTexture.PixelFormat(self.glFormat.format), QOpenGLTexture.PixelType(self.glFormat.type),
                                    self.glFormat.converter(self.data[i]))

        texture.setWrapMode(QOpenGLTexture.WrapMode.ClampToEdge)

        if self.glFormat.samplerType != "F":
            # integer textures can't be filtered
            texture.setMinMagFilters(QOpenGLTexture.Filter.NearestMipMapNearest, QOpenGLTexture.Filter.Nearest)

        return texture

    def tr(self, str):
        return QCoreApplication.translate("DDSFile", str)
