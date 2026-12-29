#pragma once

#include "qtstartup.h"
#include <QDir>
#include <QFile>
#include <QRegularExpression>
#include <QStringList>
#include <vector>

namespace mo2r::wine
{
struct SteamInstall {
  QString game;
  QString prefix;
  bool active = false;
};

// Only discover installations. Changing WINEPREFIX in a running Wine process
// cannot switch its server, registry or virtual drives.
class LinuxSteam
{
public:
  LinuxSteam()
  {
    if (!nativeWine()) {
      return;
    }
    const auto env = [](const char* k) { return qEnvironmentVariable(k); };
    m_active = unixPath(env("WINEPREFIX"));
    QStringList roots{env("STEAM_COMPAT_CLIENT_INSTALL_PATH")};
    const auto data = env("STEAM_COMPAT_DATA_PATH");
    if (m_active.isEmpty() && data.startsWith('/')) {
      m_active = unixPath(data + "/pfx");
    }
    QString home = env("HOME");
    if (home.isEmpty()) {
      const auto match = QRegularExpression(QStringLiteral("^(/home/[^/]+)/"))
                             .match(env("WINEPREFIX"));
      home = match.captured(1);
    }
    if (!home.isEmpty()) {
      roots << home + "/.local/share/Steam" << home + "/.steam/steam"
            << home + "/.var/app/com.valvesoftware.Steam/.local/share/Steam";
    }
    if (env("XDG_DATA_HOME").startsWith('/')) {
      roots << env("XDG_DATA_HOME") + "/Steam";
    }
    for (const auto& root : roots) {
      const auto path = add(root);
      if (path.isEmpty()) {
        continue;
      }
      const auto vdf = read(path + "/steamapps/libraryfolders.vdf");
      static const QRegularExpression entry(
          QStringLiteral(R"rx(^\s*"(?:path|[0-9]+)"\s*"(/[^"\r\n]+)")rx"),
          QRegularExpression::MultilineOption | QRegularExpression::CaseInsensitiveOption);
      auto it = entry.globalMatch(vdf);
      while (it.hasNext()) {
        add(it.next().captured(1));
      }
    }
    for (const auto& p : env("STEAM_COMPAT_LIBRARY_PATHS").split(':', Qt::SkipEmptyParts)) {
      add(p);
    }
    const auto common = env("STEAM_COMPAT_INSTALL_PATH");
    const auto pos = common.lastIndexOf("/steamapps/common/");
    if (pos > 0) {
      add(common.left(pos));
    }
  }

  std::vector<SteamInstall> find(const QString& id, const QString& game = {}) const
  {
    std::vector<SteamInstall> result;
    static const QRegularExpression numeric(QStringLiteral("^[1-9][0-9]{0,9}\\z"));
    if (!numeric.match(id).hasMatch()) {
      return result;
    }
    for (const auto& root : m_libraries) {
      const auto apps = root + "/steamapps/";
      const auto acf = read(apps + "appmanifest_" + id + ".acf");
      if (acf.isEmpty() || field(acf, "appid") != id) {
        continue;
      }
      const auto name = field(acf, "installdir");
      if (name.isEmpty() || name == "." || name == ".." || name.contains('/') ||
          name.contains('\\') || name.contains(':') || name.contains(QChar::Null)) {
        continue;
      }
      const QString dir = apps + "common/" + name;
      if (!QFileInfo(dir).isDir()) {
        continue;
      }
      // TTW shares the base game AppID and executable. Its installation
      // cannot be inferred from a clean New Vegas manifest.
      if (game == QLatin1String("TTW") &&
          !QFileInfo(dir + "/Data/TaleOfTwoWastelands.esm").isFile()) {
        continue;
      }
      QString pfx = apps + "compatdata/" + id + "/pfx";
      if (!QFileInfo(pfx + "/system.reg").isFile() ||
          !QFileInfo(pfx + "/drive_c").isDir()) {
        pfx.clear();
      }
      result.push_back({dir, pfx, !pfx.isEmpty() && QFileInfo(pfx) == QFileInfo(m_active)});
    }
    return result;
  }

  bool empty() const { return m_libraries.isEmpty(); }

private:
  static QString unixPath(const QString& p)
  {
    if (!p.startsWith('/') || p.startsWith("//") || p.contains('\\')) {
      return {};
    }
    return QDir::cleanPath(QStringLiteral("Z:") + p);
  }

  QString add(const QString& raw)
  {
    const auto path = unixPath(raw);
    if (path.isEmpty() || !QFileInfo(path + "/steamapps").isDir()) {
      return {};
    }
    for (const auto& other : m_libraries) {
      if (QFileInfo(other) == QFileInfo(path)) {
        return {};
      }
    }
    m_libraries << path;
    return path;
  }

  static QString read(const QString& path)
  {
    QFile f(path);
    constexpr qint64 limit = 4 * 1024 * 1024;
    if (!QFileInfo(f).isFile() || !f.open(QIODevice::ReadOnly) || f.size() > limit) {
      return {};
    }
    return QString::fromUtf8(f.read(limit));
  }

  static QString field(const QString& acf, const QString& key)
  {
    const QRegularExpression re(
        QStringLiteral(R"rx(^\s*"%1"\s*"([^"\r\n]*)")rx").arg(key),
        QRegularExpression::MultilineOption | QRegularExpression::CaseInsensitiveOption);
    return re.match(acf).captured(1);
  }

  QStringList m_libraries;
  QString m_active;
};
} // namespace mo2r::wine
