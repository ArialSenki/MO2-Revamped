#pragma once

#include <QByteArray>
#include <QDataStream>
#include <QIODevice>
#include <QMap>

namespace OMOD
{
// The SDP byte count excludes the 12-byte package header. Each entry starts
// with a fixed-width name and a little-endian uint32 bytecode length.
class ShaderPackage
{
public:
  static constexpr int NameBytes = 256;
  static constexpr quint32 EntryBytes = NameBytes + sizeof(quint32);
  static constexpr quint32 MaxShaders = 65536;
  static constexpr quint32 MaxShaderBytes = 16u * 1024 * 1024;
  static constexpr quint32 MaxPackageBytes = 128u * 1024 * 1024;

  static constexpr bool validHeader(quint32 count, quint32 total)
  {
    return count <= MaxShaders && total <= MaxPackageBytes &&
           count <= total / EntryBytes && (count != 0 || total == 0);
  }

  static constexpr bool fitsPayload(quint32 base, quint32 size)
  {
    return size <= MaxShaderBytes && base <= MaxPackageBytes &&
           size <= MaxPackageBytes - base;
  }

  bool read(QIODevice& file)
  {
    if (!file.isReadable() || file.isSequential() || file.pos() != 0)
      return false;

    QDataStream stream(&file);
    stream.setByteOrder(QDataStream::LittleEndian);
    quint32 magic = 0, count = 0, total = 0;
    stream >> magic >> count >> total;
    if (stream.status() != QDataStream::Ok || magic != 100 ||
        !validHeader(count, total) || file.bytesAvailable() != total)
      return false;

    ShaderPackage parsed;
    quint32 remaining = total;
    for (quint32 i = 0; i < count; ++i)
    {
      QByteArray name(NameBytes, '\0');
      if (stream.readRawData(name.data(), NameBytes) != NameBytes)
        return false;

      quint32 size = 0;
      stream >> size;
      // Protect the headers still to read before allocating this entry.
      const quint32 headers = (count - i) * EntryBytes;
      if (stream.status() != QDataStream::Ok || remaining < headers ||
          size > remaining - headers || !parsed.readEntry(stream, name, size))
        return false;
      remaining -= EntryBytes + size;
    }

    if (remaining != 0 || !file.atEnd())
      return false;

    // A malformed package must never leave a partially populated mapping.
    mShaders.swap(parsed.mShaders);
    mTotal = parsed.mTotal;
    return true;
  }

  bool replace(const QByteArray& name, QIODevice& file)
  {
    if (name.size() != NameBytes || !file.isReadable() || file.isSequential() ||
        file.pos() != 0)
      return false;
    const qint64 size = file.size();
    if (size < 0 || size > MaxShaderBytes)
      return false;

    QDataStream stream(&file);
    return readEntry(stream, name, static_cast<quint32>(size));
  }

  bool write(QIODevice& file) const
  {
    if (!file.isWritable())
      return false;
    QDataStream stream(&file);
    stream.setByteOrder(QDataStream::LittleEndian);
    stream << quint32(100) << quint32(mShaders.size()) << mTotal;
    for (auto it = mShaders.cbegin(); it != mShaders.cend(); ++it)
    {
      if (stream.writeRawData(it.key().constData(), NameBytes) != NameBytes)
        return false;
      const auto size = static_cast<int>(it.value().size());
      stream << quint32(size);
      if (stream.writeRawData(it.value().constData(), size) != size)
        return false;
    }
    return stream.status() == QDataStream::Ok;
  }

private:
  bool readEntry(QDataStream& stream, const QByteArray& name, quint32 size)
  {
    if (size > MaxShaderBytes || stream.device()->bytesAvailable() < size)
      return false;

    // A replacement consumes only its delta. The last occurrence of a name
    // wins, just as in the original QMap implementation.
    const auto previous = mShaders.constFind(name);
    const bool adding = previous == mShaders.cend();
    if (adding && mShaders.size() >= MaxShaders)
      return false;
    const quint32 base = adding ? mTotal + EntryBytes
                                : mTotal - static_cast<quint32>(previous.value().size());
    if (!fitsPayload(base, size))
      return false;

    const auto length = static_cast<int>(size);
    QByteArray code(length, '\0');
    if (stream.readRawData(code.data(), length) != length ||
        stream.status() != QDataStream::Ok)
      return false;
    mShaders.insert(name, code);
    mTotal = base + size;
    return true;
  }

  QMap<QByteArray, QByteArray> mShaders;
  quint32 mTotal = 0;
};
}
