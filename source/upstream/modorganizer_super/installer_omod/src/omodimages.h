#pragma once

#include <QBuffer>
#include <QImageReader>
#include <QString>
#include <utility.h>
#include <memory>
#include <vector>

#include "../../installer_fomod_csharp/src/fomodlimits.h"

namespace OmodImages
{
// Both script engines can supply paths relative to the extracted Data folder
// or already joined to it. Do not query the filesystem to classify a name.
inline QString resolve(QString root, QString name)
{
  const auto drivePath = [](const QString& path) {
    return path.size() >= 3 && path[0].toUpper() >= 'A' &&
           path[0].toUpper() <= 'Z' && path[1] == ':' && path[2] == '/';
  };
  root.replace('\\', '/');
  name.replace('\\', '/');
  if (root.endsWith('/'))
    root.chop(1);
  if (!drivePath(root) || root.size() <= 3 || name.isEmpty() ||
      name.startsWith('/') || name.endsWith('/'))
    return {};

  const QString prefix = root + '/';
  if (drivePath(name)) {
    if (!name.startsWith(prefix, Qt::CaseInsensitive))
      return {};
    // Use the trusted spelling even on case-sensitive directories.
    name.remove(0, prefix.size());
  }
  while (name.startsWith("./"))
    name.remove(0, 2);
  if (name.isEmpty())
    return {};

  const QString path = prefix + name;
  if (path.size() > 32760)
    return {};
  qsizetype start = 3;
  for (qsizetype i = start; i <= path.size(); ++i) {
    if (i == path.size() || path[i] == '/') {
      // Includes . and .. as well as Win32-trimmed components.
      if (i == start || path[i - 1] == '.' || path[i - 1] == ' ')
        return {};
      start = i + 1;
    } else if (path[i].unicode() < 32 || QStringLiteral(":*?\"<>|").contains(path[i])) {
      return {};
    }
  }
  return path;
}

// Only the framework provides the extraction root. A missing Data stream or
// failed temporary directory leaves the script functional without pictures.
inline QString dataRoot(const QString& temporary, const QString& data)
{
  if (data.size() < 3 || data[1] != ':' || (data[2] != '/' && data[2] != '\\'))
    return {};
  return resolve(temporary, data);
}

namespace detail
{
struct CloseFile
{
  void operator()(HANDLE file) const { ::CloseHandle(file); }
};

inline QByteArray snapshot(const QString& path)
{
  if (path.isEmpty())
    return {};
  const std::wstring drive = QDir::toNativeSeparators(path.left(3)).toStdWString();
  const UINT type = ::GetDriveTypeW(drive.c_str());
  if (type != DRIVE_FIXED && type != DRIVE_REMOVABLE && type != DRIVE_RAMDISK)
    return {};

  // Open each component itself, never follow a junction or a symbolic link.
  // Keep the parents open without delete sharing until the file is read.
  using File = std::unique_ptr<void, CloseFile>;
  std::vector<File> parents;
  const std::wstring native = L"\\\\?\\" + QDir::toNativeSeparators(path).toStdWString();
  for (size_t end = native.find(L'\\', 7); ; end = native.find(L'\\', end + 1)) {
    const bool leaf = end == std::wstring::npos;
    const DWORD flags = FILE_FLAG_OPEN_REPARSE_POINT |
                        (leaf ? FILE_FLAG_SEQUENTIAL_SCAN : FILE_FLAG_BACKUP_SEMANTICS);
    HANDLE raw = ::CreateFileW(native.substr(0, end).c_str(),
                               leaf ? GENERIC_READ : FILE_READ_ATTRIBUTES,
                               leaf ? FILE_SHARE_READ : FILE_SHARE_READ | FILE_SHARE_WRITE,
                               nullptr, OPEN_EXISTING, flags, nullptr);
    if (raw == INVALID_HANDLE_VALUE)
      return {};
    File file(raw);
    BY_HANDLE_FILE_INFORMATION info{};
    if (!::GetFileInformationByHandle(raw, &info) ||
        (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT))
      return {};
    if (!leaf) {
      if (!(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
        return {};
      parents.push_back(std::move(file));
      continue;
    }
    if ((info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ||
        ::GetFileType(raw) != FILE_TYPE_DISK || info.nNumberOfLinks != 1 ||
        info.nFileSizeHigh || !info.nFileSizeLow || info.nFileSizeLow > FomodLimits::imageBytes)
      return {};
    QByteArray bytes(info.nFileSizeLow, Qt::Uninitialized);
    DWORD count = 0;
    if (!::ReadFile(raw, bytes.data(), info.nFileSizeLow, &count, nullptr) ||
        count != info.nFileSizeLow)
      return {};
    return bytes;
  }
}
}  // namespace detail

inline QImage read(const QString& root, const QString& name)
{
  QByteArray bytes = detail::snapshot(resolve(root, name));
  QBuffer buffer(&bytes);
  if (bytes.isEmpty() || !buffer.open(QIODevice::ReadOnly))
    return {};

  // Only present the captured bytes to Qt, including during format detection.
  // Some OMODs use the wrong extension, so retain content-based decoding.
  QImageReader reader(&buffer);
  if (!MOBase::restrictImageReader(reader, true) ||
      !FomodLimits::validImageSize(reader.size()))
    return {};
  return reader.read();
}
}  // namespace OmodImages
