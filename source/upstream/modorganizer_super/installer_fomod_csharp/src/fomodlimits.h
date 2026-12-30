#pragma once

#include <QIODevice>
#include <QSize>
#include <QString>
#include <QStringEncoder>
#include <optional>

// Shared by the temporary extraction pass and both FOMOD readers. The limits
// apply to wizard inputs, not to the assets being installed into the mod.
namespace FomodLimits
{
inline constexpr quint64 infoBytes     = 4ULL << 20;
inline constexpr quint64 moduleBytes   = 16ULL << 20;
inline constexpr quint64 scriptBytes   = 8ULL << 20;
inline constexpr quint64 imageBytes    = 32ULL << 20;
inline constexpr quint64 maxBatchBytes = 512ULL << 20;
inline constexpr quint64 maxBatchFiles = 4096;

// A zero result means this is not a recognized wizard input.
inline quint64 limitFor(const QString& path)
{
  QStringView name(path);
  name = name.sliced(qMax(name.lastIndexOf(u'/'), name.lastIndexOf(u'\\')) + 1);
  if (name.compare(u"info.xml", Qt::CaseInsensitive) == 0)
    return infoBytes;
  if (name.compare(u"ModuleConfig.xml", Qt::CaseInsensitive) == 0)
    return moduleBytes;
  if (name.endsWith(u".cs", Qt::CaseInsensitive))
    return scriptBytes;
  for (const QStringView suffix : {u".png", u".jpg", u".jpeg", u".gif", u".bmp",
                                   u".webp", u".tif", u".tiff", u".ico"}) {
    if (name.endsWith(suffix, Qt::CaseInsensitive))
      return imageBytes;
  }
  return 0;
}

struct Batch
{
  explicit Batch(quint64 bytes = maxBatchBytes, quint64 files = maxBatchFiles)
      : remainingBytes(bytes), remainingFiles(files) {}

  bool admit(const QString& path, quint64 size)
  {
    const auto limit = limitFor(path);
    if (!limit)
      return true;
    if (!remainingFiles || size > limit || size > remainingBytes)
      return false;
    --remainingFiles;
    remainingBytes -= size;
    return true;
  }

private:
  quint64 remainingBytes;
  quint64 remainingFiles;
};

inline bool validImageSize(QSize size)
{
  return !size.isEmpty() && quint64(size.width()) * size.height() <= (32ULL << 20);
}

// Read one local file once. A size change is an error, never a successful
// truncated XML document, image or script. Never ask Qt for more than one
// byte past the verified size, even if the file grows during the read.
inline std::optional<QByteArray> readBounded(QIODevice& file, quint64 limit)
{
  if (!file.isReadable() || file.isSequential() || file.pos() != 0)
    return std::nullopt;
  const qint64 size = file.size();
  if (size < 0 || quint64(size) > limit || quint64(size) > maxBatchBytes)
    return std::nullopt;
  const auto data = file.read(size + 1);
  if (data.size() != size || !file.atEnd() || file.size() != size)
    return std::nullopt;
  return data;
}

// The encoding retries use only the bounded snapshot. Remove the declaration
// itself, since the document may start on the very same line.
inline QByteArray withoutXmlDeclaration(const QByteArray& data)
{
  const auto bom = data.startsWith("\xEF\xBB\xBF") ? 3 :
                   data.startsWith("\xFF\xFE") || data.startsWith("\xFE\xFF") ? 2 : 0;
  const auto body = data.mid(bom);
  for (auto encoding : {QStringConverter::Utf8, QStringConverter::Utf16LE,
                        QStringConverter::Utf16BE}) {
    QStringEncoder encoder(encoding);
    const QByteArray start = encoder.encode(QStringLiteral("<?xml"));
    if (!body.startsWith(start))
      continue;
    const QByteArray end = encoder.encode(QStringLiteral("?>"));
    const auto offset = body.indexOf(end, start.size());
    if (offset >= 0)
      return body.mid(offset + end.size());
  }
  return body;
}
}  // namespace FomodLimits
