#pragma once

#include <QDir>
#include <QStorageInfo>
#include <limits>
#ifdef Q_OS_WIN
#include "winehost.h"
#endif

namespace mo2r::wine
{
// Wine maps every Linux mount through Z:. Qt can identify the mount point
// but still report -1 bytes for a separate /home, /tmp or Steam library.
// Query the actual existing directory, never the space on the Z: root.
inline qint64 bytesAvailable(const QString& path, const QStorageInfo& volume)
{
#ifdef Q_OS_WIN
  if (nativeWine()) {
    if (path.isEmpty()) {
      return -1;
    }
    const auto directory = QDir::toNativeSeparators(path).toStdWString();
    ULARGE_INTEGER available{};
    if (!GetDiskFreeSpaceExW(directory.c_str(), &available, nullptr, nullptr)) {
      return -1;
    }
    return static_cast<qint64>(qMin<quint64>(
        available.QuadPart, (std::numeric_limits<qint64>::max)()));
  }
#else
  Q_UNUSED(path);
#endif
  return volume.bytesAvailable();
}

inline qint64 bytesAvailable(const QString& path)
{
#ifdef Q_OS_WIN
  if (nativeWine()) return bytesAvailable(path, QStorageInfo());
#endif
  const QStorageInfo volume(path);
  return volume.isValid() && volume.isReady() ? volume.bytesAvailable() : -1;
}
}  // namespace mo2r::wine
