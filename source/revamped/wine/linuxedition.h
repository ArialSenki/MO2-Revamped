#pragma once

#include "qtstartup.h"
#include <QCoreApplication>
#include <QFile>
#include <QRegularExpression>

namespace mo2r::wine
{
// The Linux package has its own lifecycle. Keep the underlying Revamped
// version for Nexus and plugins that rely on the engine's compatibility.
inline bool validLinuxVersion(const QString& version)
{
  static const QRegularExpression format(QRegularExpression::anchoredPattern(
      QStringLiteral(R"([0-9]{1,5}(?:\.[0-9]{1,5}){2}(?:-(?:dev|alpha|beta|rc)\.[0-9]{1,5})?)")));
  return format.match(version).hasMatch();
}

inline QString readLinuxVersion(bool wine, const QString& directory)
{
  if (!wine) {
    return {};
  }
  QFile marker(directory + QStringLiteral("/linux-version.txt"));
  if (!QFileInfo(marker).isFile() || !marker.open(QIODevice::ReadOnly)) {
    return {};
  }
  const auto version = QString::fromLatin1(marker.read(64)).trimmed();
  return marker.atEnd() && validLinuxVersion(version) ? version : QString();
}

inline const QString& linuxVersion()
{
  static const auto version =
      readLinuxVersion(nativeWine(), QCoreApplication::applicationDirPath());
  return version;
}

inline QString packageVersion(const QString& engine)
{
  return linuxVersion().isEmpty() ? engine : linuxVersion();
}

inline QString reportVersion(const QString& engine)
{
  return linuxVersion().isEmpty()
             ? engine
             : QStringLiteral("Linux %1 (Revamped %2)").arg(linuxVersion(), engine);
}

// Filter the live response and the offline cache identically. Keep the
// original GitHub tag for "Skip this version" and strip the platform prefix
// only for comparing versions. Example: linux-v1.2.0-rc.3.
inline QString comparableTag(const QString& tag, bool linuxPackage)
{
  const auto prefix = QStringLiteral("linux-v");
  if (!tag.startsWith(prefix, Qt::CaseInsensitive)) {
    return linuxPackage ? QString() : tag;
  }
  const auto version = tag.mid(prefix.size());
  return linuxPackage && validLinuxVersion(version) ? version : QString();
}

inline QString shownRelease(const QString& tag)
{
  if (tag.startsWith(QStringLiteral("linux-v"), Qt::CaseInsensitive)) {
    return QStringLiteral("Linux ") + tag.mid(7);
  }
  return tag.startsWith(QLatin1Char('v'), Qt::CaseInsensitive) ? tag.mid(1) : tag;
}
}  // namespace mo2r::wine
