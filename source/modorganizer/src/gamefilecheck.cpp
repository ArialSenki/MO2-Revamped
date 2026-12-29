#include "gamefilecheck.h"

#include <log.h>

#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSet>
#include <QSettings>

#include <algorithm>
#include <cstdint>
#include <cstring>

using namespace MOBase;

namespace GameFileCheck
{

namespace
{

// the sections of a manifest file, each a protobuf message after its magic
// number and its length
constexpr std::uint32_t PayloadMagic  = 0x71F617D0;
constexpr std::uint32_t MetadataMagic = 0x1F4812BE;

// EDepotFileFlag
constexpr quint64 FlagUserConfig          = 0x1;
constexpr quint64 FlagVersionedUserConfig = 0x2;
constexpr quint64 FlagDirectory           = 0x40;
constexpr quint64 FlagInstallScript       = 0x100;
constexpr quint64 FlagSymlink             = 0x200;

// files up to this size have their content compared in the quick check
constexpr qint64 SmallFile = 4 * 1024 * 1024;

constexpr qint64 MaxManifest = 256ll * 1024 * 1024;

// protobuf's wire format, with every length checked
class Reader
{
public:
  explicit Reader(QByteArrayView data) : m_data(data) {}

  bool atEnd() const { return m_pos >= m_data.size(); }
  bool ok() const { return m_ok; }

  quint64 varint()
  {
    quint64 value = 0;
    for (int shift = 0; shift < 64; shift += 7) {
      if (m_pos >= m_data.size()) {
        break;
      }
      const auto byte = static_cast<unsigned char>(m_data[m_pos++]);
      value |= static_cast<quint64>(byte & 0x7F) << shift;
      if ((byte & 0x80) == 0) {
        return value;
      }
    }
    m_ok = false;
    return 0;
  }

  QByteArrayView bytes(quint64 length)
  {
    if (!m_ok || length > static_cast<quint64>(m_data.size() - m_pos)) {
      m_ok = false;
      return {};
    }
    const auto part = m_data.sliced(m_pos, static_cast<qsizetype>(length));
    m_pos += static_cast<qsizetype>(length);
    return part;
  }

  // the next field: its number, and its value or bytes
  bool next(int* field, quint64* value, QByteArrayView* content)
  {
    if (!m_ok || atEnd()) {
      return false;
    }
    const quint64 key = varint();
    *field            = static_cast<int>(key >> 3);
    *value            = 0;
    *content          = {};
    switch (key & 7) {
    case 0:
      *value = varint();
      break;
    case 1:
      *content = bytes(8);
      break;
    case 2:
      *content = bytes(varint());
      break;
    case 5:
      *content = bytes(4);
      break;
    default:
      m_ok = false;
    }
    return m_ok;
  }

private:
  QByteArrayView m_data;
  qsizetype m_pos = 0;
  bool m_ok       = true;
};

bool hasExtension(const QString& path, std::initializer_list<const char*> extensions)
{
  for (const char* e : extensions) {
    if (path.endsWith(QLatin1String(e), Qt::CaseInsensitive)) {
      return true;
    }
  }
  return false;
}

bool isProgram(const QString& path)
{
  return hasExtension(path, {".exe", ".dll", ".asi"});
}

bool isPlugin(const QString& path)
{
  return hasExtension(path, {".esm", ".esp", ".esl"});
}

// the SHA-1 of a file; empty when it can't be read or the check is cancelled
QByteArray sha1Of(const QString& path, const std::atomic_bool& cancel,
                  const std::function<void(qint64)>& read)
{
  QFile file(path);
  if (!file.open(QIODevice::ReadOnly)) {
    return {};
  }
  QCryptographicHash hash(QCryptographicHash::Sha1);
  QByteArray buffer(1024 * 1024, Qt::Uninitialized);
  while (!cancel) {
    const qint64 n = file.read(buffer.data(), buffer.size());
    if (n < 0) {
      return {};  // cov-exclude: a file that opened fails a read only when the disk does
    }
    if (n == 0) {
      return hash.result();
    }
    hash.addData(QByteArrayView(buffer.constData(), n));
    read(n);
  }
  return {};
}

QString defaultSteamDir()
{
  return QSettings(QStringLiteral("HKEY_CURRENT_USER\\Software\\Valve\\Steam"),
                   QSettings::NativeFormat)
      .value(QStringLiteral("SteamPath"))
      .toString();
}

}  // namespace

std::optional<QList<Expected>> parseManifest(const QByteArray& data)
{
  QByteArrayView payload, metadata;
  const QByteArrayView all(data);
  for (qsizetype pos = 0; pos + 8 <= all.size();) {
    std::uint32_t head[2];
    std::memcpy(head, all.data() + pos, sizeof(head));
    pos += 8;
    if (head[0] == PayloadMagic || head[0] == MetadataMagic) {
      if (head[1] > static_cast<std::uint64_t>(all.size() - pos)) {
        return std::nullopt;
      }
      (head[0] == PayloadMagic ? payload : metadata) = all.sliced(pos, head[1]);
      pos += head[1];
    } else {
      break;  // the signature and the end mark
    }
  }
  if (payload.isNull() || metadata.isNull()) {
    return std::nullopt;
  }

  int field = 0;
  quint64 value = 0;
  QByteArrayView content;

  Reader meta(metadata);
  while (meta.next(&field, &value, &content)) {
    if (field == 4 && value != 0) {
      return std::nullopt;  // the names are encrypted
    }
  }

  QList<Expected> files;
  Reader list(payload);
  while (list.next(&field, &value, &content)) {
    if (field != 1) {
      continue;
    }
    Expected file;
    quint64 flags = 0;
    Reader entry(content);
    while (entry.next(&field, &value, &content)) {
      switch (field) {
      case 1:
        file.path = QString::fromUtf8(content);
        break;
      case 2:
        file.size = static_cast<qint64>(value);
        break;
      case 3:
        flags = value;
        break;
      case 5:
        file.sha1 = content.toByteArray();
        break;
      default:
        break;
      }
    }
    if (!entry.ok()) {
      return std::nullopt;
    }
    if ((flags & (FlagDirectory | FlagSymlink)) != 0) {
      continue;
    }
    while (file.path.endsWith(QChar(0))) {
      file.path.chop(1);
    }
    file.path.replace(QLatin1Char('\\'), QLatin1Char('/'));
    if (file.path.isEmpty()) {
      continue;
    }
    file.changes =
        (flags & (FlagUserConfig | FlagVersionedUserConfig | FlagInstallScript)) != 0 ||
        // Steam rewrites it in some games without saying so in the list
        file.path.endsWith(QLatin1String("installscript.vdf"), Qt::CaseInsensitive);
    files.append(file);
  }
  if (!list.ok() || !meta.ok()) {
    return std::nullopt;
  }
  return files;
}

std::optional<SteamApp> parseAppManifest(const QString& text, QString* installDir)
{
  static const QRegularExpression token(QStringLiteral("\"((?:[^\"\\\\]|\\\\.)*)\"|([{}])"));
  SteamApp app;
  QStringList path;    // the sections open now
  QString key;
  bool hasKey = false;
  bool any    = false;
  for (auto it = token.globalMatch(text); it.hasNext();) {
    const auto match    = it.next();
    const QString brace = match.captured(2);
    if (brace == QLatin1String("{")) {
      path.append(key.toLower());
      hasKey = false;
    } else if (brace == QLatin1String("}")) {
      if (!path.isEmpty()) {
        path.removeLast();
      }
      hasKey = false;
    } else if (!hasKey) {
      key    = match.captured(1);
      hasKey = true;
    } else {
      hasKey              = false;
      const QString value = match.captured(1);
      if (path.size() == 1) {
        if (key.compare(QLatin1String("appid"), Qt::CaseInsensitive) == 0) {
          app.appId = value;
          any       = true;
        } else if (key.compare(QLatin1String("name"), Qt::CaseInsensitive) == 0) {
          app.name = value;
        } else if (key.compare(QLatin1String("StateFlags"), Qt::CaseInsensitive) == 0) {
          app.ready = value == QLatin1String("4");
        } else if (key.compare(QLatin1String("installdir"), Qt::CaseInsensitive) == 0 &&
                   installDir != nullptr) {
          *installDir = value;
        }
      } else if (path.size() == 3 && path[1] == QLatin1String("installeddepots") &&
                 key.compare(QLatin1String("manifest"), Qt::CaseInsensitive) == 0) {
        app.depots.append({path[2], value});
      }
    }
  }
  return any ? std::optional(app) : std::nullopt;
}

int Report::count(Kind kind) const
{
  return static_cast<int>(std::count_if(findings.begin(), findings.end(),
                                        [kind](const Finding& f) { return f.kind == kind; }));
}

Guess guessOf(Kind kind, const QString& path, const QString& dataFolder)
{
  const QString name = path.section(QLatin1Char('/'), -1).toLower();
  if (kind == Kind::Changed) {
    return isProgram(path) ? Guess::Program : isPlugin(path) ? Guess::Plugin : Guess::None;
  }
  if (kind == Kind::Missing) {
    return Guess::None;
  }

  const bool top = !path.contains(QLatin1Char('/'));
  if (top) {
    static const QRegularExpression extender(QStringLiteral(
        "^(skse|skse64|sksevr|f4se|f4sevr|nvse|fose|obse|obse64|sfse)_.*\\.(dll|exe|pdb)$"));
    if (extender.match(name).hasMatch()) {
      return Guess::Extender;
    }
    static const QRegularExpression graphics(QStringLiteral(
        "^(d3d8|d3d9|d3d10|d3d10core|d3d11|d3d12|dxgi|dinput8|opengl32)\\.(dll|log)$|^enb.*|"
        "^_?(weather|sunsprite|raindrops|raindrops_small|effect|lens)\\.(fx|ini|txt)$|"
        "^reshade.*|^dxvk.*"));
    if (graphics.match(name).hasMatch()) {
      return Guess::Graphics;
    }
  }
  if (path.startsWith(QLatin1String("enbseries/"), Qt::CaseInsensitive) ||
      path.startsWith(QLatin1String("reshade-shaders/"), Qt::CaseInsensitive)) {
    return Guess::Graphics;
  }
  if (name.endsWith(QLatin1String(".log"))) {
    return Guess::Log;
  }
  if (!dataFolder.isEmpty() &&
      path.startsWith(dataFolder + QLatin1Char('/'), Qt::CaseInsensitive)) {
    const bool directly = path.count(QLatin1Char('/')) == dataFolder.count(QLatin1Char('/')) + 1;
    // ccBGSSSE001-Fish.esm, ccbgsfo4001-pipboy(black) - main.ba2
    static const QRegularExpression club(
        QStringLiteral("^cc[a-z]{3}[a-z0-9]{2,4}\\d{3}-.*\\.(esm|esl|esp|bsa|ba2)$"));
    if (directly && club.match(name).hasMatch()) {
      return Guess::CreationClub;
    }
    if (directly && name.endsWith(QLatin1String(" - invalidation.bsa"))) {
      return Guess::Mo2;
    }
    return Guess::Mod;
  }
  return Guess::None;
}

Report check(const Options& options, const std::atomic_bool& cancel,
             const std::function<void(qint64, qint64)>& progress)
{
  Report report;
  report.everything = options.everything;

  const QDir gameDir(options.gameDir);
  const QString folder = gameDir.dirName();
  QDir steamapps       = gameDir;
  if (!steamapps.cdUp() ||
      steamapps.dirName().compare(QLatin1String("common"), Qt::CaseInsensitive) != 0 ||
      !steamapps.cdUp()) {
    report.status = Status::NotSteam;
    return report;
  }

  std::optional<SteamApp> app;
  for (const QString& name : steamapps.entryList({QStringLiteral("appmanifest_*.acf")},
                                                 QDir::Files)) {
    QFile file(steamapps.filePath(name));
    QString installDir;
    if (!file.open(QIODevice::ReadOnly)) {
      continue;
    }
    auto found = parseAppManifest(QString::fromUtf8(file.readAll()), &installDir);
    if (found && installDir.compare(folder, Qt::CaseInsensitive) == 0) {
      app = std::move(found);
      break;
    }
  }
  if (!app) {
    report.status = Status::NotSteam;
    return report;
  }
  report.appId = app->appId;
  if (!app->ready) {
    report.status = Status::NotReady;
    return report;
  }

  // Steam keeps the lists in its own folder, also for the other libraries
  QStringList caches;
  const QString steam = options.steamDir.isEmpty() ? defaultSteamDir() : options.steamDir;
  if (!steam.isEmpty()) {
    caches.append(steam + QStringLiteral("/depotcache"));
  }
  caches.append(QDir::cleanPath(steamapps.filePath(QStringLiteral("../depotcache"))));

  // a file can be in several depots (a language over the common one): any of
  // them is the game's
  QHash<QString, QList<Expected>> expected;
  for (const auto& [depot, manifest] : app->depots) {
    std::optional<QList<Expected>> files;
    for (const QString& cache : caches) {
      QFile file(cache + QStringLiteral("/%1_%2.manifest").arg(depot, manifest));
      if (file.size() <= MaxManifest && file.open(QIODevice::ReadOnly)) {
        files = parseManifest(file.readAll());
        if (files) {
          break;
        }
      }
    }
    if (!files) {
      log::info("game files: Steam has no list MO2 can read for depot {} ({})", depot,
                manifest);
      report.status = Status::NoFileList;
      return report;
    }
    for (const Expected& file : *files) {
      expected[file.path.toLower()].append(file);
    }
  }
  if (expected.isEmpty()) {
    report.status = Status::NoFileList;
    return report;
  }

  const auto add = [&](Kind kind, const QString& path, qint64 size) {
    report.findings.append({kind, path, size, guessOf(kind, path, options.dataFolder)});
  };

  // what is there; symbolic links aren't followed
  struct Candidate
  {
    QString path;
    qint64 size;
    const QList<Expected>* expected;
  };
  QList<Candidate> toRead;
  QSet<QString> seen;
  qint64 total = 0;
  QDirIterator it(gameDir.absolutePath(),
                  QDir::Files | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot,
                  QDirIterator::Subdirectories);
  while (it.hasNext()) {
    if (cancel) {
      report.status = Status::Cancelled;
      return report;
    }
    const QFileInfo info = it.nextFileInfo();
    const QString path   = gameDir.relativeFilePath(info.filePath());
    const QString key    = path.toLower();
    const auto known     = expected.constFind(key);
    if (known == expected.constEnd()) {
      add(Kind::Extra, path, info.size());
      continue;
    }
    seen.insert(key);
    ++report.checked;
    if (std::any_of(known->begin(), known->end(),
                    [](const Expected& e) { return e.changes; })) {
      continue;
    }
    if (std::none_of(known->begin(), known->end(),
                     [&](const Expected& e) { return e.size == info.size(); })) {
      add(Kind::Changed, path, info.size());
      continue;
    }
    if (options.everything || info.size() <= SmallFile || isProgram(path) || isPlugin(path)) {
      toRead.append({path, info.size(), &known.value()});
      total += info.size();
    }
  }
  for (auto e = expected.constBegin(); e != expected.constEnd(); ++e) {
    if (!seen.contains(e.key()) &&
        std::none_of(e->begin(), e->end(), [](const Expected& f) { return f.changes; })) {
      add(Kind::Missing, e->first().path, e->first().size);
    }
  }

  qint64 done = 0;
  for (const Candidate& file : toRead) {
    const QByteArray sum = sha1Of(gameDir.filePath(file.path), cancel, [&](qint64 n) {
      done += n;
      if (progress) {
        progress(done, total);
      }
    });
    if (cancel) {
      report.status = Status::Cancelled;
      return report;
    }
    if (sum.isEmpty()) {
      log::warn("game files: {} can't be read", file.path);
      continue;
    }
    if (std::none_of(file.expected->begin(), file.expected->end(), [&](const Expected& e) {
          // a list without the sum says nothing of the content, nor does one of
          // zeros, which Steam gives its empty files
          return e.size == file.size &&
                 (e.sha1.count('\0') == e.sha1.size() || e.sha1 == sum);
        })) {
      add(Kind::Changed, file.path, file.size);
    }
  }

  std::sort(report.findings.begin(), report.findings.end(),
            [](const Finding& a, const Finding& b) {
              return a.kind != b.kind ? a.kind < b.kind
                                      : a.path.compare(b.path, Qt::CaseInsensitive) < 0;
            });
  log::info("game files: {} of the game's checked ({}), {} extra, {} changed, {} missing",
            report.checked, report.everything ? "all their content" : "quick",
            report.count(Kind::Extra), report.count(Kind::Changed),
            report.count(Kind::Missing));
  return report;
}

}  // namespace GameFileCheck
