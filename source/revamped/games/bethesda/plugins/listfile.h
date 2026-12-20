// MO2 Revamped: Bethesda game framework, reading the profile's plugin lists.
// Copyright (C) 2026 MO2 Revamped. GPL-3.0-or-later, like Mod Organizer 2.
//
// A list that is there but can't be read (held by another program, a drive or a
// cloud folder that stops answering, far too large to be a list) is not a
// missing one: what MO2 has without it must not be saved over it.
#pragma once

#include <log.h>
#include <report.h>

#include <QDir>
#include <QFile>
#include <QObject>
#include <QString>

#include <optional>
#include <string>

namespace mo2r::bethesda
{

// the file's bytes; nullopt if there are none to be had, and then, with a file
// there that couldn't be read, `unreadable` gets its path
inline std::optional<std::string> readListFile(const QString& path, QString& unreadable)
{
  // a profile's lists are a few hundred KB with thousands of plugins
  constexpr qint64 MaxListFile = 64 * 1024 * 1024;

  QFile file(path);
  if (!file.open(QIODevice::ReadOnly)) {
    if (file.exists()) {
      MOBase::log::error("failed to read '{}': {}", path, file.errorString());
      unreadable = path;
    }
    return std::nullopt;
  }
  if (file.size() > MaxListFile) {
    MOBase::log::error("'{}' is {} bytes, not read", path, file.size());
    unreadable = path;
    return std::nullopt;
  }
  const QByteArray bytes = file.readAll();
  if (file.error() != QFileDevice::NoError) {
    MOBase::log::error("failed to read '{}': {}", path, file.errorString());
    unreadable = path;
    return std::nullopt;
  }
  return std::string(bytes.constData(), static_cast<std::size_t>(bytes.size()));
}

// said when a save is left out because of it
inline void reportUnreadableList(const QString& path)
{
  MOBase::reportError(
      QObject::tr("Mod Organizer couldn't read \"%1\", so the plugin lists aren't saved "
                  "until it can be read. Close the program that is using the file and "
                  "refresh (F5).")
          .arg(QDir::toNativeSeparators(path)));
}

}  // namespace mo2r::bethesda
