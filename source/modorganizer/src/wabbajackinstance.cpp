#include "wabbajackinstance.h"

#include "fluentdialogs.h"
#include "wabbajackinstaller.h"
#include "wabbajackinstancehost.h"

#include <iplugingame.h>
#include <log.h>
#include <utility.h>

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDirIterator>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QTemporaryFile>
#include <QUrl>
#include <QDir>
#include <QLabel>
#include <QPushButton>
#include <QRegularExpression>
#include <QSet>
#include <QSettings>
#include <QVBoxLayout>
#include <QCheckBox>
#include <QHash>
#include <QMutex>

#include <algorithm>
#include <iterator>
#include <utility>

#include <Windows.h>
#include <TlHelp32.h>

using namespace MOBase;

namespace Wabbajack
{

namespace
{

struct Text
{
  Q_DECLARE_TR_FUNCTIONS(WabbajackInstance)
};

constexpr auto ListKey        = "Wabbajack/list";
constexpr auto GameVersionKey = "Wabbajack/game_version";
constexpr auto ReadmeKey      = "Wabbajack/readme";
constexpr auto ManualKey      = "Wabbajack/manual_folders";
constexpr auto NoticeKey      = "Wabbajack/notice_pending";
// the install question's copy, done on the first opening
constexpr auto CopyKey        = "Wabbajack/copy_game_files";
// the question before a program of the game's folder starts, and the
// notification, while files of the manual steps aren't there (both on unless
// turned off; the manual steps turn them back on)
constexpr auto WarnKey        = "Wabbajack/warn_missing_game_files";
constexpr auto RemindKey      = "Wabbajack/remind_missing_game_files";
// the programs and DLLs of the game's folder that aren't the list's and that
// the user kept as they are, one "<relative, lower case>|<SHA-256>" each: that
// content isn't asked about again, another one is
constexpr auto AcceptedKey    = "Wabbajack/accepted_game_files";

// the list's readme is opened by the shell: only a web address, never file:,
// a network share or another protocol handler a list could point it at
bool isWebLink(const QString& text)
{
  const QUrl url(text);
  const QString scheme = url.scheme().toLower();
  return url.isValid() && (scheme == u"http" || scheme == u"https") &&
         !url.host().isEmpty();
}

InstanceInfo readInfo(const QSettings& ini)
{
  InstanceInfo info;
  info.list          = ini.value(ListKey).toString();
  info.gameVersion   = ini.value(GameVersionKey).toString();
  info.readme        = ini.value(ReadmeKey).toString();
  if (!isWebLink(info.readme)) {
    info.readme.clear();
  }
  info.manualFolders = ini.value(ManualKey).toStringList();
  return info;
}

// 1.7.0.3 and 1.7.0.30 differ, 1.7 and 1.7.0.0 don't
QList<int> numbers(const QString& version)
{
  QList<int> result;
  for (const QString& part : version.trimmed().split(u'.')) {
    bool ok       = false;
    const int n   = part.trimmed().toInt(&ok);
    if (!ok) {
      return {};
    }
    result.append(n);
  }
  while (!result.isEmpty() && result.back() == 0) {
    result.removeLast();
  }
  return result;
}

bool sameVersion(const QString& a, const QString& b)
{
  const QList<int> x = numbers(a);
  const QList<int> y = numbers(b);
  // a version that can't be read isn't a difference worth a question
  return x.isEmpty() || y.isEmpty() || x == y;
}

// Wabbajack records the game exe's numeric file version; a game plugin can
// give another (Cyberpunk's gives the patch players know, 2.5, where the file
// version is 3.0.88.46235): either one matching is the same game
bool sameGameVersion(const QString& listVersion, const IPluginGame* game)
{
  if (sameVersion(listVersion, game->gameVersion())) {
    return true;
  }
  const QString exe = game->gameDirectory().absoluteFilePath(game->binaryName());
  const QString file = QFileInfo::exists(exe) ? getFileVersion(exe) : QString();
  return !file.isEmpty() && sameVersion(listVersion, file);
}

bool inside(const QFileInfo& binary, const QDir& folder)
{
  const QString dir  = QDir::cleanPath(binary.absolutePath());
  const QString base = QDir::cleanPath(folder.absolutePath());
  return dir.compare(base, Qt::CaseInsensitive) == 0 ||
         dir.startsWith(base + u'/', Qt::CaseInsensitive);
}

// MO2 Revamped: the game version the script extender in an active mod's Root
// folder is built for, from its DLL's name (f4se_1_10_163.dll: 1.10.163);
// empty when there's none, or several for different versions
QString scriptExtenderRuntime(const IWabbajackInstanceHost& host)
{
  static const QRegularExpression re(
      QStringLiteral("^(?:f4se|f4sevr|skse64|sksevr|sfse)_(\\d+)_(\\d+)_(\\d+)\\.dll$"),
      QRegularExpression::CaseInsensitiveOption);
  QSet<QString> found;
  for (const auto& [name, path, priority] : host.activeMods()) {
    const QDir root(path + QStringLiteral("/Root"));
    for (const QString& f : root.entryList({QStringLiteral("*.dll")}, QDir::Files)) {
      const auto m = re.match(f);
      if (m.hasMatch()) {
        found.insert(m.captured(1) + u'.' + m.captured(2) + u'.' + m.captured(3));
      }
    }
  }
  return found.size() == 1 ? *found.begin() : QString();
}

// the first numbers of the game's version, as many as the script extender's
bool sameRuntime(const QString& extender, const QString& game)
{
  const QList<int> x = numbers(extender);
  const QList<int> y = numbers(game);
  return x.isEmpty() || y.size() < x.size() || y.mid(0, x.size()) == x;
}

QLabel* richLabel(IWabbajackInstanceHost& host, const QString& html, QWidget* parent)
{
  auto* label = new QLabel(html, parent);
  label->setTextFormat(Qt::RichText);
  label->setWordWrap(true);
  label->setOpenExternalLinks(false);
  label->setTextInteractionFlags(Qt::TextBrowserInteraction);
  QObject::connect(label, &QLabel::linkActivated, label, [&host](const QString& link) {
    if (isWebLink(link)) {
      host.openUrl(QUrl(link));
    }
  });
  return label;
}

void fit(QDialog& dialog, int width)
{
  const int height =
      dialog.layout() != nullptr ? dialog.layout()->totalHeightForWidth(width) : -1;
  dialog.resize(width, height > 0 ? height : dialog.sizeHint().height());
}

}  // namespace

void writeInstanceInfo(const QString& iniPath, const InstanceInfo& info)
{
  QSettings ini(iniPath, QSettings::IniFormat);
  ini.setValue(ListKey, info.list);
  ini.setValue(GameVersionKey, info.gameVersion);
  ini.setValue(ReadmeKey, info.readme);
  ini.setValue(ManualKey, info.manualFolders);
  ini.setValue(NoticeKey, true);
  ini.setValue(CopyKey, info.copyGameFiles);
  ini.sync();
}

// the game folder's programs, and those of a mod's Root folder (a list's script
// that starts its loader)
static bool gameProgram(const IWabbajackInstanceHost& host, const QFileInfo& binary)
{
  const IPluginGame* game = host.managedGame();
  const bool fromRoot =
      inside(binary, QDir(host.modsFolder())) &&
      QDir::cleanPath(binary.absolutePath()).contains(u"/Root", Qt::CaseInsensitive);
  return game != nullptr && (inside(binary, game->gameDirectory()) || fromRoot);
}

// before a program of the game's folder starts: the version the list was made for
static bool confirmListVersion(QWidget* parent, IWabbajackInstanceHost& host,
                               const QFileInfo& binary)
{
  const IPluginGame* game = host.managedGame();
  if (!gameProgram(host, binary)) {
    return true;
  }
  const QString file = host.settingsFile();
  const QSettings ini(file, QSettings::IniFormat);
  const InstanceInfo info = readInfo(ini);
  const QString have      = game->gameVersion();
  if (have.isEmpty()) {
    return true;
  }
  if (info.gameVersion.isEmpty()) {
    // MO2 Revamped: a list that doesn't say its version: the one its script
    // extender is built for (Horizon's F4SE for 1.10.163, with a downgrader
    // the guide has you run first)
    const QString runtime = info.list.isEmpty() ? QString() : scriptExtenderRuntime(host);
    if (runtime.isEmpty() || sameRuntime(runtime, have)) {
      return true;
    }
    static QSet<QString> askedRuntime;
    const QString key = file.toLower() + u'|' + have;
    if (askedRuntime.contains(key)) {
      return true;
    }
    log::warn("wabbajack: {}'s script extender is for game version {}, the game is {}",
              info.list, runtime, have);
    FluentContentDialog dialog(
        parent, QStringLiteral("WabbajackGameVersionDialog"),
        Text::tr("The game isn't the version %1 was made for").arg(info.list),
        Text::tr("%1's script extender is for version %2 of the game, and the game is %3: "
                 "it will refuse to start, and the list's mods may close the game at once. "
                 "The list's guide says how to get version %2 (some lists bring a "
                 "downgrader for it).")
            .arg(info.list, runtime, have));
    if (!info.readme.isEmpty()) {
      dialog.body()->addWidget(richLabel(host, 
          Text::tr("The guide: <a href=\"%1\">%2</a>.")
              .arg(info.readme.toHtmlEscaped(), info.readme.toHtmlEscaped()),
          &dialog));
    }
    auto* start  = dialog.addButton(Text::tr("Start anyway"), true);
    auto* cancel = dialog.addButton(Text::tr("Cancel"));
    QObject::connect(start, &QPushButton::clicked, &dialog, &QDialog::accept);
    QObject::connect(cancel, &QPushButton::clicked, &dialog, &QDialog::reject);
    dialog.askFirst(cancel);
    fit(dialog, 520);
    if (dialog.exec() != QDialog::Accepted) {
      return false;
    }
    askedRuntime.insert(key);
    return true;
  }
  if (sameGameVersion(info.gameVersion, game)) {
    return true;
  }

  // asked once per session and version: a game started anyway isn't asked again
  static QSet<QString> asked;
  const QString key = file.toLower() + u'|' + have;
  if (asked.contains(key)) {
    return true;
  }
  log::warn("wabbajack: {} was made for game version {}, the game is {}", info.list,
            info.gameVersion, have);

  const QString name = info.list.isEmpty() ? Text::tr("The list") : info.list;
  FluentContentDialog dialog(
      parent, QStringLiteral("WabbajackGameVersionDialog"),
      Text::tr("The game isn't the version %1 was made for").arg(name),
      Text::tr("%1 was made for version %2 of the game, and the game is now %3 (a game "
                  "update changes it). Its script extender and some of its mods may refuse "
                  "to start, or the game may close at once. The list's guide says how to get "
                  "version %2.")
          .arg(name, info.gameVersion, have));
  if (!info.readme.isEmpty()) {
    dialog.body()->addWidget(richLabel(host, 
        Text::tr("The guide: <a href=\"%1\">%2</a>.")
            .arg(info.readme.toHtmlEscaped(), info.readme.toHtmlEscaped()),
        &dialog));
  }
  auto* start  = dialog.addButton(Text::tr("Start anyway"), true);
  auto* cancel = dialog.addButton(Text::tr("Cancel"));
  QObject::connect(start, &QPushButton::clicked, &dialog, &QDialog::accept);
  QObject::connect(cancel, &QPushButton::clicked, &dialog, &QDialog::reject);
  dialog.askFirst(cancel);
  fit(dialog, 520);
  if (dialog.exec() != QDialog::Accepted) {
    return false;
  }
  asked.insert(key);
  return true;
}

}  // namespace Wabbajack

// ---- the folders the guide has you install by hand ---------------------------

namespace Wabbajack
{

namespace
{

// what a folder of the list's install holds and what is done with it
struct ManualFolder
{
  QString name;  // "__Files Requiring Manual Install"
  QString path;
  // its files go into the game's folder as they are laid out
  // (nvse_loader.exe, Data\NVSE\nvse_config.ini)
  bool forGame = false;
  QStringList files;     // relative to path, for the game's folder
  QStringList programs;  // relative to path: the patchers the guide has you run
  QStringList readmes;   // relative to path
};

bool forGameFolder(const QString& name)
{
  return name.compare(u"__Files Requiring Manual Install", Qt::CaseInsensitive) == 0 ||
         name.compare(u"Game Folder Files", Qt::CaseInsensitive) == 0 ||
         name.compare(u"Manual Game Files", Qt::CaseInsensitive) == 0;
}

// the patchers' own helpers, run by them, not by the user; the script
// extender's loader, which MO2 starts
bool helperProgram(const QString& fileName)
{
  const QString name = fileName.toLower();
  return name.startsWith(u"xdelta") || name.startsWith(u"bsarch") || name.startsWith(u"7z") ||
         name.endsWith(u"_loader.exe");
}

QList<ManualFolder> scanFolders(const QString& base)
{
  QList<ManualFolder> result;
  for (const QString& name : byHandFolders(base)) {
    ManualFolder folder;
    folder.name    = name;
    folder.path    = QDir(base).filePath(name);
    folder.forGame = forGameFolder(name);
    const QDir dir(folder.path);
    // folder by folder: QDirIterator goes down into junctions, whose files
    // would come out as the list's
    QStringList pending{folder.path};
    QFileInfoList entries;
    while (!pending.isEmpty()) {
      const QFileInfoList level =
          QDir(pending.takeLast())
              .entryInfoList(QDir::Dirs | QDir::Files | QDir::Hidden | QDir::NoDotAndDotDot);
      for (const QFileInfo& entry : level) {
        // a link in the list's folder isn't one of its files, nor a folder of them
        if (entry.isSymLink() || entry.isJunction()) {
          continue;
        }
        if (entry.isDir()) {
          pending.append(entry.absoluteFilePath());
        } else {
          entries.append(entry);
        }
      }
    }
    for (const QFileInfo& entry : entries) {
      const QString relative = dir.relativeFilePath(entry.absoluteFilePath());
      const QString lower    = relative.toLower();
      // a path out of it can't go into the game's folder
      if (relative.split(u'/').contains(QStringLiteral("..")) || QDir::isAbsolutePath(relative)) {
        continue;  // cov-exclude: a second guard: the entries are listed under the folder itself, links left out above
      }
      const bool top         = !relative.contains(u'/');
      // in the game's files, every program but the helpers (FNVpatch.exe,
      // Patcher.exe); in a folder of its own only a patcher or decompressor
      // the guide runs from there (GECK.exe in "__Geck Patcher" is a file to
      // copy, not one to start)
      if (top && lower.endsWith(u".exe") && !helperProgram(QFileInfo(relative).fileName()) &&
          (folder.forGame || lower.contains(u"patch") || lower.contains(u"decompress"))) {
        folder.programs.append(relative);
      }
      if (top && (lower.contains(u"readme") || lower.contains(u"read me")) &&
          (lower.endsWith(u".txt") || lower.endsWith(u".md") || lower.endsWith(u".html"))) {
        folder.readmes.append(relative);
      }
      // the script extender's sources and debug symbols aren't for the game
      if (lower.startsWith(u"src/") || lower.endsWith(u".pdb")) {
        continue;
      }
      folder.files.append(relative);
    }
    folder.files.sort(Qt::CaseInsensitive);
    folder.programs.sort(Qt::CaseInsensitive);
    folder.readmes.sort(Qt::CaseInsensitive);
    result.append(folder);
  }
  return result;
}

QByteArray digest(const QString& path)
{
  QFile file(path);
  if (!file.open(QIODevice::ReadOnly)) {
    return {};
  }
  QCryptographicHash hash(QCryptographicHash::Sha256);
  hash.addData(&file);
  return hash.result();
}

// the folder's files into the game's folder. What they replace is copied
// first into the install's state folder; a failure on the way puts the
// replaced files back. Returns an error for people, empty when it worked.
// a file copied into the game's folder and what it replaced (empty: nothing),
// to undo it
struct CopiedFile
{
  QString to, backup;
};

QString copyIntoGame(const ManualFolder& folder, const QDir& gameDir, const QString& base,
                     int* copied, QString* backupFolder,
                     QList<CopiedFile>* undo = nullptr)
{
  *copied = 0;
  // the game (or another program of its folder) running: its files can't
  // change under it
  if (const QString running = programRunningIn(gameDir.absolutePath()); !running.isEmpty()) {
    log::warn("wabbajack: {} is running from the game folder, nothing is copied", running);
    return Text::tr("%1 is running from the game folder: close it and try again.").arg(running);
  }
  {
    QTemporaryFile probe(gameDir.absoluteFilePath(QStringLiteral("mo2-write-test")));
    if (!probe.open()) {
      log::error("wabbajack: can't write in the game folder {}: {}", gameDir.absolutePath(),
                 probe.errorString());
      return Text::tr("Windows doesn't let MO2 write in the game folder (%1). Start MO2 as "
                      "administrator, or copy the files yourself.")
          .arg(QDir::toNativeSeparators(gameDir.absolutePath()));
    }
  }

  struct Item
  {
    QString from, to, backup;
    bool exists = false;
  };
  const QString stamp =
      QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss"));
  const QDir backups(
      QDir(installStateFolder(base)).filePath(QStringLiteral("game-backup/") + stamp));
  QList<Item> items;
  for (const QString& relative : folder.files) {
    Item item;
    item.from   = QDir(folder.path).filePath(relative);
    item.to     = QDir::cleanPath(gameDir.absoluteFilePath(relative));
    // only into the game's folder (checked before anything changes)
    if (QDir::isAbsolutePath(relative) ||
        QDir::fromNativeSeparators(relative).split(u'/').contains(QStringLiteral("..")) ||
        !inside(QFileInfo(item.to), gameDir)) {
      // cov-exclude-begin: a second guard: every caller's files come from scanFolders(), which gives no such path
      log::error("wabbajack: {} would go outside the game folder", relative);
      return Text::tr("%1 would go outside the game folder, so nothing was copied.")
          .arg(QDir::toNativeSeparators(relative));
      // cov-exclude-end
    }
    item.exists = QFileInfo::exists(item.to);
    if (item.exists) {
      if (digest(item.from) == digest(item.to)) {
        continue;  // already there
      }
      QFile existing(item.to);
      if (!existing.open(QIODevice::ReadWrite)) {
        return Text::tr("%1 is in use and can't be replaced: close the game and try again.")
            .arg(QDir::toNativeSeparators(item.to));
      }
      item.backup = backups.filePath(relative);
    }
    items.append(item);
  }
  if (items.isEmpty()) {
    return {};
  }

  // the backups first: nothing in the game's folder changes until they are made
  for (const Item& item : items) {
    // MO2 Revamped: one already there was made this same second by an earlier folder of
    // this copy, from the game's own file: it stays the backup
    if (item.backup.isEmpty() || QFileInfo::exists(item.backup)) {
      continue;
    }
    QDir().mkpath(QFileInfo(item.backup).absolutePath());
    if (!QFile::copy(item.to, item.backup)) {
      log::error("wabbajack: can't back up {} to {}", item.to, item.backup);
      return Text::tr("%1 couldn't be backed up, so nothing was copied.")
          .arg(QDir::toNativeSeparators(item.to));
    }
  }

  QList<const Item*> done;
  const auto rollBack = [&] {
    for (const Item* item : done) {
      QFile::remove(item->to);
      if (!item->backup.isEmpty()) {
        QFile::copy(item->backup, item->to);
      }
    }
  };
  for (const Item& item : items) {
    QDir().mkpath(QFileInfo(item.to).absolutePath());
    const QString staged = item.to + QStringLiteral(".mo2new");
    QFile::remove(staged);
    if (!QFile::copy(item.from, staged) || (item.exists && !QFile::remove(item.to)) ||
        !QFile::rename(staged, item.to)) {
      log::error("wabbajack: can't copy {} to {}", item.from, item.to);
      QFile::remove(staged);
      // a file removed but not replaced comes back with the others
      if (item.exists && !QFileInfo::exists(item.to)) {
        QFile::copy(item.backup, item.to);
      }
      rollBack();
      return Text::tr("%1 couldn't be copied into the game folder; the files already copied "
                      "were put back.")
          .arg(QDir::toNativeSeparators(item.to));
    }
    done.append(&item);
    log::info("wabbajack: copied {} into the game folder{}", item.to,
              item.backup.isEmpty() ? QString() : QStringLiteral(" (backed up)"));
  }
  *copied = int(items.size());
  if (undo != nullptr) {
    for (const Item& item : items) {
      undo->append({item.to, item.backup});
    }
  }
  for (const Item& item : items) {
    if (!item.backup.isEmpty()) {
      *backupFolder = backups.absolutePath();
      break;
    }
  }
  return {};
}

bool confirmRun(QWidget* parent, const QString& program, const QString& folder)
{
  const QString name = QFileInfo(program).fileName();
  FluentContentDialog dialog(
      parent, QStringLiteral("WabbajackRunPatcherDialog"), Text::tr("Run %1?").arg(name),
      Text::tr("%1 comes with the list, and its guide has you run it. It starts in %2, "
               "outside MO2's virtual folder, and changes the game's own files as the guide "
               "says (it may ask for administrator rights). MO2 Revamped doesn't check what "
               "it does: follow the list's guide, and keep a backup of the game folder if "
               "the guide doesn't make one.")
          .arg(name, QDir::toNativeSeparators(folder)));
  auto* run    = dialog.addButton(Text::tr("Run"), true);
  auto* cancel = dialog.addButton(Text::tr("Cancel"));
  QObject::connect(run, &QPushButton::clicked, &dialog, &QDialog::accept);
  QObject::connect(cancel, &QPushButton::clicked, &dialog, &QDialog::reject);
  dialog.askFirst(cancel);
  fit(dialog, 520);
  return dialog.exec() == QDialog::Accepted;
}

QString shortList(const QStringList& files, int shown)
{
  QStringList names;
  for (int i = 0; i < files.size() && i < shown; ++i) {
    names.append(QDir::toNativeSeparators(files[i]).toHtmlEscaped());
  }
  QString text = names.join(QStringLiteral(", "));
  if (files.size() > shown) {
    text += QStringLiteral(" ") + Text::tr("and %n more", nullptr, int(files.size()) - shown);
  }
  return text;
}

// the readmes and other documents of the list's files: never a reason to warn,
// nor to hold back a copy (a .txt deeper in the files can be a mod's own)
bool isDocument(const QString& relative)
{
  const QString lower = relative.toLower();
  const QString name  = QFileInfo(lower).fileName();
  for (const char* ext : {".md", ".htm", ".html", ".pdf", ".rtf", ".url", ".log"}) {
    if (lower.endsWith(QLatin1String(ext))) {
      return true;
    }
  }
  if (!lower.endsWith(u".txt")) {
    return false;
  }
  if (!lower.contains(u'/')) {
    return true;
  }
  for (const char* word : {"readme", "read me", "license", "licence", "changelog", "credits"}) {
    if (name.contains(QLatin1String(word))) {
      return true;
    }
  }
  return false;
}

// what the game runs: one that isn't the list's is worth a question (a config
// file the user changed isn't)
bool isProgram(const QString& relative)
{
  const QString lower = relative.toLower();
  return lower.endsWith(u".exe") || lower.endsWith(u".dll") || lower.endsWith(u".asi");
}

// a file's hash, kept while its size and time don't change: the question
// before each start doesn't read the DLLs again
QByteArray cachedDigest(const QString& path, const QFileInfo& info)
{
  struct Entry
  {
    qint64 size;
    QDateTime time;
    QByteArray hash;
  };
  static QMutex mutex;
  static QHash<QString, Entry> cache;
  const QString key      = QDir::cleanPath(path).toLower();
  const qint64 size      = info.size();
  const QDateTime time   = info.lastModified();
  {
    const QMutexLocker lock(&mutex);
    const auto it = cache.constFind(key);
    if (it != cache.constEnd() && it->size == size && it->time == time) {
      return it->hash;
    }
  }
  const QByteArray hash = digest(path);
  const QMutexLocker lock(&mutex);
  cache.insert(key, {size, time, hash});
  return hash;
}

// the same content; a file that can't be read is taken as the same (no
// question about what can't be compared)
bool sameFile(const QString& a, const QString& b)
{
  const QFileInfo x(a);
  const QFileInfo y(b);
  if (x.size() != y.size()) {
    return false;
  }
  const QByteArray hx = cachedDigest(a, x);
  const QByteArray hy = cachedDigest(b, y);
  return hx.isEmpty() || hy.isEmpty() || hx == hy;
}

// what of a folder for the game's folder isn't there
GameFilesState stateOf(const ManualFolder& folder, const QDir& gameDir)
{
  GameFilesState state;
  if (!folder.forGame) {
    return state;
  }
  for (const QString& relative : folder.files) {
    if (isDocument(relative)) {
      continue;
    }
    ++state.listed;
    const QFileInfo target(gameDir.absoluteFilePath(relative));
    if (!target.exists()) {
      state.missing.append(relative);
    } else if (isProgram(relative) && target.isFile() &&
               !sameFile(QDir(folder.path).filePath(relative), target.absoluteFilePath())) {
      state.different.append(relative);
    }
  }
  return state;
}

QString nameOf(const InstanceInfo& info)
{
  return info.list.isEmpty() ? Text::tr("The list") : info.list;
}

QString guideItem(const InstanceInfo& info)
{
  return Text::tr("The guide: <a href=\"%1\">%2</a>.")
      .arg(info.readme.toHtmlEscaped(), info.readme.toHtmlEscaped());
}

// what isn't in the game's folder, for people
QStringList stateItems(const GameFilesState& state)
{
  QStringList items;
  if (!state.missing.isEmpty()) {
    items << Text::tr("%n files the list leaves for the game's folder aren't there: %1.",
                      nullptr, int(state.missing.size()))
                 .arg(shortList(state.missing, 5));
  }
  if (!state.different.isEmpty()) {
    items << Text::tr("%n programs or DLLs in the game's folder aren't the list's: %1.",
                      nullptr, int(state.different.size()))
                 .arg(shortList(state.different, 4));
  }
  return items;
}

void showSteps(QWidget* parent, IWabbajackInstanceHost& host, const QStringList& intro);

}  // namespace

QString programRunningIn(const QString& folder)
{
  const QDir dir(folder);
  if (folder.isEmpty() || !dir.exists()) {
    return {};
  }
  HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
  if (snapshot == INVALID_HANDLE_VALUE) {
    return {};
  }
  QString found;
  PROCESSENTRY32W entry{};
  entry.dwSize      = sizeof(entry);
  const DWORD self  = GetCurrentProcessId();
  for (BOOL more = Process32FirstW(snapshot, &entry); more && found.isEmpty();
       more      = Process32NextW(snapshot, &entry)) {
    if (entry.th32ProcessID == self || entry.th32ProcessID == 0) {
      continue;
    }
    HANDLE process =
        OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, entry.th32ProcessID);
    if (process == nullptr) {
      continue;
    }
    wchar_t path[MAX_PATH * 4];
    DWORD size = DWORD(std::size(path));
    if (QueryFullProcessImageNameW(process, 0, path, &size)) {
      const QFileInfo exe(QDir::fromNativeSeparators(QString::fromWCharArray(path, int(size))));
      if (inside(exe, dir)) {
        found = exe.fileName();
      }
    }
    CloseHandle(process);
  }
  CloseHandle(snapshot);
  return found;
}

bool hasManualSteps(IWabbajackInstanceHost& host)
{
  const QString base = host.baseFolder();
  return isFinishedInstall(base) && !byHandFolders(base).isEmpty();
}

void showManualSteps(QWidget* parent, IWabbajackInstanceHost& host)
{
  showSteps(parent, host, {});
}

namespace
{

// the manual steps; intro: what the first opening has to tell first (what was
// copied, the game's version)
void showSteps(QWidget* parent, IWabbajackInstanceHost& host, const QStringList& intro)
{
  const QString base      = host.baseFolder();
  const IPluginGame* game = host.managedGame();
  if (game == nullptr) {
    return;
  }
  const QDir gameDir                = game->gameDirectory();
  const QList<ManualFolder> folders = scanFolders(base);
  const QString iniPath             = host.settingsFile();
  const QSettings ini(iniPath, QSettings::IniFormat);
  const InstanceInfo info = readInfo(ini);
  const QString name      = nameOf(info);

  FluentContentDialog dialog(
      parent, QStringLiteral("WabbajackManualStepsDialog"),
      Text::tr("Manual steps of %1").arg(name),
      Text::tr("The list leaves these folders in %1 for you, as Wabbajack does. Follow its "
               "guide for each one; MO2 Revamped can copy the files that go into the game's "
               "folder (%2) and start the programs the guide has you run.")
          .arg(QDir::toNativeSeparators(base),
               QDir::toNativeSeparators(gameDir.absolutePath())));

  for (const QString& item : intro) {
    dialog.body()->addWidget(richLabel(host, item, &dialog));
  }

  if (folders.isEmpty()) {
    dialog.body()->addWidget(richLabel(host, Text::tr("Nothing is left to do by hand."), &dialog));
  }

  for (const ManualFolder& folder : folders) {
    QString text = QStringLiteral("<b>%1</b><br>").arg(folder.name.toHtmlEscaped());
    if (folder.forGame) {
      text += Text::tr("Files for the game's folder (%n files): %1.", nullptr,
                       int(folder.files.size()))
                  .arg(shortList(folder.files, 6));
      if (!folder.programs.isEmpty()) {
        text += QStringLiteral(" ") +
                Text::tr("The guide has you run %1 in the game's folder once they are there.")
                    .arg(shortList(folder.programs, 4));
      }
      const GameFilesState state = stateOf(folder, gameDir);
      if (state.pending()) {
        text += QStringLiteral("<br>") + stateItems(state).join(QStringLiteral(" "));
      } else if (state.listed > 0) {
        text += QStringLiteral("<br>") + Text::tr("They are all in the game's folder.");
      }
    } else {
      text += Text::tr("Tools or choices the guide talks about (%n files). MO2 Revamped "
                       "doesn't copy them: only the guide says which one you need.",
                       nullptr, int(folder.files.size()));
    }
    dialog.body()->addWidget(richLabel(host, text, &dialog));

    auto* row = new QHBoxLayout;
    row->setSpacing(8);
    auto* status = richLabel(host, QString(), &dialog);
    status->hide();

    if (folder.forGame && !folder.files.isEmpty()) {
      auto* copy = new QPushButton(Text::tr("Copy into the game folder"), &dialog);
      row->addWidget(copy);
      QObject::connect(copy, &QPushButton::clicked, &dialog,
                       [folder, gameDir, base, status, copy] {
                         int copied = 0;
                         QString backupFolder;
                         const QString error =
                             copyIntoGame(folder, gameDir, base, &copied, &backupFolder);
                         if (!error.isEmpty()) {
                           status->setText(error.toHtmlEscaped());
                         } else if (copied == 0) {
                           status->setText(Text::tr("Already in the game folder."));
                           copy->setEnabled(false);
                         } else {
                           QString done = Text::tr("%n files copied into the game folder.",
                                                   nullptr, copied);
                           if (!backupFolder.isEmpty()) {
                             done += QStringLiteral(" ") +
                                     Text::tr("The files they replaced are in %1.")
                                         .arg(QDir::toNativeSeparators(backupFolder)
                                                  .toHtmlEscaped());
                           }
                           status->setText(done);
                           copy->setEnabled(false);
                         }
                         status->show();
                       });
    }
    for (const QString& program : folder.programs) {
      const QString file = QFileInfo(program).fileName();
      auto* run          = new QPushButton(Text::tr("Run %1…").arg(file), &dialog);
      row->addWidget(run);
      // a patcher among the game's files runs from the game's folder, where
      // it finds the exe it patches; one in a folder of its own runs there
      const QString where = folder.forGame ? gameDir.absolutePath() : folder.path;
      const QString exe   = QDir(where).filePath(program);
      QObject::connect(run, &QPushButton::clicked, &dialog, [&dialog, &host, where, exe, file, status] {
        if (!QFileInfo::exists(exe)) {
          status->setText(Text::tr("Copy the files into the game folder first: %1 runs from "
                                   "there.")
                              .arg(file.toHtmlEscaped()));
          status->show();
          return;
        }
        if (!confirmRun(&dialog, exe, where)) {
          return;
        }
        if (!host.startProgram(exe, where)) {
          status->setText(Text::tr("%1 couldn't be started.").arg(file.toHtmlEscaped()));
          status->show();
        }
      });
    }
    for (const QString& readme : folder.readmes) {
      auto* open =
          new QPushButton(Text::tr("Open %1").arg(QFileInfo(readme).fileName()), &dialog);
      row->addWidget(open);
      const QString path = QDir(folder.path).filePath(readme);
      QObject::connect(open, &QPushButton::clicked, &dialog, [&host, path] {
        host.openUrl(QUrl::fromLocalFile(path));
      });
    }
    auto* show = new QPushButton(Text::tr("Open the folder"), &dialog);
    row->addWidget(show);
    const QString path = folder.path;
    QObject::connect(show, &QPushButton::clicked, &dialog, [&host, path] {
      host.explore(path);
    });
    row->addStretch(1);
    dialog.body()->addLayout(row);
    dialog.body()->addWidget(status);
  }

  if (!info.readme.isEmpty()) {
    dialog.body()->addWidget(richLabel(host, guideItem(info), &dialog));
  }

  // the question before the game starts and the notification, each turned
  // back on here when it was turned off
  const bool forGame = std::any_of(folders.begin(), folders.end(), [](const ManualFolder& f) {
    return f.forGame && !f.files.isEmpty();
  });
  if (forGame) {
    auto* warn = new QCheckBox(
        Text::tr("Warn me before starting the game while these files are missing"), &dialog);
    warn->setChecked(ini.value(WarnKey, true).toBool());
    auto* remind = new QCheckBox(
        Text::tr("Show a notification in the main window while they are missing"), &dialog);
    remind->setChecked(ini.value(RemindKey, true).toBool());
    for (const auto& [box, key] : {std::pair{warn, WarnKey}, std::pair{remind, RemindKey}}) {
      dialog.body()->addWidget(box);
      const char* k = key;
      QObject::connect(box, &QCheckBox::toggled, &dialog, [iniPath, k](bool on) {
        QSettings settings(iniPath, QSettings::IniFormat);
        settings.setValue(k, on);
        settings.sync();
        log::info("wabbajack: {} {}", k, on ? "on" : "off");
      });
    }
  }
  dialog.body()->addWidget(richLabel(
      host,
      Text::tr("This window opens again from Tools > Wabbajack lists > Manual steps of this list."),
      &dialog));

  // the guide's steps often end in the game's folder
  auto* openGame        = dialog.addButton(Text::tr("Open the game folder"));
  const QString gamePath = gameDir.absolutePath();
  QObject::connect(openGame, &QPushButton::clicked, &dialog, [&host, gamePath] {
    host.explore(gamePath);
  });
  auto* close = dialog.addButton(Text::tr("Close"), true);
  QObject::connect(close, &QPushButton::clicked, &dialog, &QDialog::accept);
  fit(dialog, 640);
  dialog.exec();
}

// the files of the manual steps that aren't in the game's folder, into it
// (what they replace backed up); an error for people, empty when it worked
QString copyPending(IWabbajackInstanceHost& host, const GameFilesState& state, int* copied)
{
  *copied                 = 0;
  const IPluginGame* game = host.managedGame();
  if (game == nullptr) {
    return {};
  }
  const QDir gameDir = game->gameDirectory();
  const QString base = host.baseFolder();
  QSet<QString> wanted;
  for (const QString& f : state.missing + state.different) {
    wanted.insert(f.toLower());
  }
  QList<CopiedFile> done;
  for (ManualFolder folder : scanFolders(base)) {
    if (!folder.forGame) {
      continue;
    }
    folder.files.removeIf([&](const QString& f) {
      return !wanted.contains(f.toLower());
    });
    if (folder.files.isEmpty()) {
      continue;
    }
    int n = 0;
    QString backups;
    const QString error = copyIntoGame(folder, gameDir, base, &n, &backups, &done);
    *copied += n;
    if (!error.isEmpty()) {
      // MO2 Revamped: the failing folder put its own files back; the folders
      // copied before it are undone too, as the message says (last first)
      for (auto it = done.crbegin(); it != done.crend(); ++it) {
        QFile::remove(it->to);
        if (!it->backup.isEmpty()) {
          QFile::copy(it->backup, it->to);
        }
      }
      if (!done.isEmpty()) {
        log::warn("wabbajack: {} files of earlier folders put back after the failure",
                  done.size());
      }
      *copied = 0;
      return error;
    }
  }
  return {};
}

// what AcceptedKey keeps for the file now at that place in the game's folder;
// empty when it can't be read
QString acceptedEntry(const QDir& gameDir, const QString& relative)
{
  const QString path = gameDir.absoluteFilePath(relative);
  const QByteArray hash = cachedDigest(path, QFileInfo(path));
  if (hash.isEmpty()) {
    return {};
  }
  return QDir::cleanPath(relative).toLower() + u'|' + QString::fromLatin1(hash.toHex());
}

// the files of the game's folder the user kept: AcceptedKey gets each one's
// content now, in place of what it had for that file
void acceptFiles(const QString& iniPath, const QDir& gameDir, const QStringList& files)
{
  QSettings ini(iniPath, QSettings::IniFormat);
  QStringList entries = ini.value(AcceptedKey).toStringList();
  for (const QString& relative : files) {
    const QString entry = acceptedEntry(gameDir, relative);
    if (entry.isEmpty()) {
      continue;
    }
    const QString prefix = entry.left(entry.lastIndexOf(u'|') + 1);
    entries.removeIf([&](const QString& e) {
      return e.startsWith(prefix);
    });
    entries.append(entry);
  }
  ini.setValue(AcceptedKey, entries);
  ini.sync();
  log::info("wabbajack: {} programs or DLLs of the game folder kept as they are",
            files.size());
}

}  // namespace

GameFilesState gameFilesState(IWabbajackInstanceHost& host)
{
  GameFilesState state;
  const IPluginGame* game = host.managedGame();
  const QString base      = host.baseFolder();
  if (game == nullptr || !isFinishedInstall(base) || !game->gameDirectory().exists()) {
    return state;
  }
  const QDir gameDir = game->gameDirectory();
  for (const ManualFolder& folder : scanFolders(base)) {
    const GameFilesState one = stateOf(folder, gameDir);
    state.listed += one.listed;
    state.missing += one.missing;
    state.different += one.different;
  }
  // the ones the user kept, while their content stays what it was then
  if (!state.different.isEmpty()) {
    const QStringList accepted =
        QSettings(host.settingsFile(), QSettings::IniFormat).value(AcceptedKey).toStringList();
    if (!accepted.isEmpty()) {
      const QSet<QString> kept(accepted.begin(), accepted.end());
      state.different.removeIf([&](const QString& relative) {
        return kept.contains(acceptedEntry(gameDir, relative));
      });
    }
  }
  return state;
}

AutoCopyResult copyGameFilesIfSafe(IWabbajackInstanceHost& host)
{
  AutoCopyResult result;
  const IPluginGame* game = host.managedGame();
  const QString base      = host.baseFolder();
  if (game == nullptr || !isFinishedInstall(base)) {
    return result;
  }
  const QDir gameDir = game->gameDirectory();
  QList<ManualFolder> toCopy;
  for (ManualFolder folder : scanFolders(base)) {
    if (!folder.forGame) {
      continue;
    }
    QStringList files;
    for (const QString& relative : folder.files) {
      const QString target = gameDir.absoluteFilePath(relative);
      if (!QFileInfo::exists(target)) {
        files.append(relative);
      } else if (!isDocument(relative) &&
                 !sameFile(QDir(folder.path).filePath(relative), target)) {
        // something of the game's folder would be replaced: the user decides
        result.replaced.append(relative);
      }
    }
    folder.files = files;
    if (!files.isEmpty()) {
      toCopy.append(folder);
    }
  }
  if (!result.replaced.isEmpty()) {
    log::info("wabbajack: the list's files for the game folder aren't copied, {} would "
              "replace other files there",
              result.replaced.size());
    return result;
  }
  for (const ManualFolder& folder : toCopy) {
    int copied = 0;
    QString backups;
    result.error = copyIntoGame(folder, gameDir, base, &copied, &backups);
    if (!result.error.isEmpty()) {
      return result;
    }
    result.copied += folder.files;
  }
  if (!result.copied.isEmpty()) {
    log::info("wabbajack: {} files of the manual steps copied into the game folder",
              result.copied.size());
  }
  return result;
}

bool confirmManualFiles(QWidget* parent, IWabbajackInstanceHost& host, const QFileInfo& binary)
{
  if (!gameProgram(host, binary)) {
    return true;
  }
  const QString file = host.settingsFile();
  {
    const QSettings ini(file, QSettings::IniFormat);
    if (!ini.value(WarnKey, true).toBool()) {
      return true;
    }
  }
  const GameFilesState state = gameFilesState(host);
  if (!state.pending()) {
    return true;
  }
  const InstanceInfo info = readInfo(QSettings(file, QSettings::IniFormat));
  const QString name      = nameOf(info);
  log::warn("wabbajack: before {} starts, {} files of {}'s manual steps aren't in the game "
            "folder and {} differ",
            binary.fileName(), state.missing.size(), name, state.different.size());

  FluentContentDialog dialog(
      parent, QStringLiteral("WabbajackMissingFilesDialog"),
      Text::tr("Files of %1's manual steps aren't in the game folder").arg(name),
      Text::tr("Without them the game may start without the list's script extender, its "
               "scripts or its fixes. Copy now puts them in place (the files they replace are "
               "backed up); none of the list's programs is run."));
  for (const QString& item : stateItems(state)) {
    dialog.body()->addWidget(richLabel(host, item, &dialog));
  }
  // programs or DLLs that aren't the list's (an updated script extender): kept
  // as they are, by their content
  QCheckBox* keep = nullptr;
  if (!state.different.isEmpty()) {
    keep = new QCheckBox(
        Text::tr("Keep these versions of the programs and DLLs: don't ask about them again "
                 "(a different version asks again)"),
        &dialog);
    dialog.body()->addWidget(keep);
  }
  // beside the box above it says it isn't about those files only
  auto* stop = new QCheckBox(keep != nullptr
                                 ? Text::tr("Don't ask again for this instance, about any file")
                                 : Text::tr("Don't ask again for this instance"),
                             &dialog);
  dialog.body()->addWidget(stop);
  dialog.body()->addWidget(richLabel(
      host,
      Text::tr("Tools > Wabbajack lists > Manual steps of this list turns the question back on."),
      &dialog));
  enum Answer
  {
    CancelAnswer = 0,
    CopyAnswer   = 1,
    StartAnswer  = 2
  };
  // by keyboard too (a run from the command line waits here): the focus starts on Cancel,
  // the safe answer, and the two ways on have access keys
  auto* copy   = dialog.addButton(Text::tr("&Copy now"), true);
  auto* start  = dialog.addButton(Text::tr("&Start anyway"));
  auto* cancel = dialog.addButton(Text::tr("Cancel"));
  QObject::connect(copy, &QPushButton::clicked, &dialog, [&dialog] {
    dialog.done(CopyAnswer);
  });
  QObject::connect(start, &QPushButton::clicked, &dialog, [&dialog] {
    dialog.done(StartAnswer);
  });
  QObject::connect(cancel, &QPushButton::clicked, &dialog, &QDialog::reject);
  dialog.askFirst(cancel);
  fit(dialog, 560);
  const int answer = dialog.exec();
  if (answer == CancelAnswer) {
    log::info("wabbajack: start cancelled, files of the manual steps are missing");
    return false;
  }
  // a box ticked and then Cancel changes nothing
  if (stop->isChecked()) {
    QSettings ini(file, QSettings::IniFormat);
    ini.setValue(WarnKey, false);
    ini.sync();
    log::info("wabbajack: no more questions about the manual steps' files for this instance");
  }
  // the versions the user keeps, whichever button goes on: Copy now then copies
  // only the other files
  GameFilesState toCopy = state;
  if (keep != nullptr && keep->isChecked() && host.managedGame() != nullptr) {
    acceptFiles(file, host.managedGame()->gameDirectory(), state.different);
    toCopy.different.clear();
  }
  if (answer == StartAnswer) {
    return true;
  }

  int copied          = 0;
  const QString error = copyPending(host, toCopy, &copied);
  if (error.isEmpty()) {
    log::info("wabbajack: {} files of the manual steps copied before the start", copied);
    return true;
  }
  FluentContentDialog failed(parent, QStringLiteral("WabbajackCopyFailedDialog"),
                             Text::tr("The files couldn't be copied"), error);
  auto* anyway = failed.addButton(Text::tr("&Start anyway"));
  auto* stopIt = failed.addButton(Text::tr("Cancel"), true);
  QObject::connect(anyway, &QPushButton::clicked, &failed, &QDialog::accept);
  QObject::connect(stopIt, &QPushButton::clicked, &failed, &QDialog::reject);
  failed.askFirst(stopIt);
  fit(failed, 520);
  return failed.exec() == QDialog::Accepted;
}

bool confirmGameVersion(QWidget* parent, IWabbajackInstanceHost& host, const QFileInfo& binary)
{
  return confirmListVersion(parent, host, binary) && confirmManualFiles(parent, host, binary);
}

int manualFilesReminder(IWabbajackInstanceHost& host)
{
  if (!isFinishedInstall(host.baseFolder())) {
    return 0;
  }
  {
    const QSettings ini(host.settingsFile(), QSettings::IniFormat);
    if (!ini.value(RemindKey, true).toBool()) {
      return 0;
    }
  }
  const GameFilesState state = gameFilesState(host);
  return int(state.missing.size() + state.different.size());
}

QString manualFilesDescription(IWabbajackInstanceHost& host)
{
  const InstanceInfo info = readInfo(QSettings(host.settingsFile(), QSettings::IniFormat));
  QStringList parts       = stateItems(gameFilesState(host));
  parts.prepend(Text::tr("%1 was installed from a Wabbajack list whose guide has you copy "
                         "files into the game's folder, and some aren't there yet.")
                    .arg(nameOf(info).toHtmlEscaped()));
  parts << Text::tr("Fix it opens the list's manual steps (also in Tools > Wabbajack lists), where they "
                    "can be copied, or this notification turned off if you installed them "
                    "your own way.");
  return parts.join(QStringLiteral("<br><br>"));
}

void showListNotice(QWidget* parent, IWabbajackInstanceHost& host)
{
  const QString file = host.settingsFile();
  QSettings ini(file, QSettings::IniFormat);
  if (!ini.value(NoticeKey, false).toBool()) {
    return;
  }
  // shown once, whatever is answered; the install's copy is tried once too
  const bool copy = ini.value(CopyKey, false).toBool();
  ini.setValue(NoticeKey, false);
  ini.remove(CopyKey);
  ini.sync();

  const InstanceInfo info = readInfo(ini);
  const IPluginGame* game = host.managedGame();
  const QString have      = game != nullptr ? game->gameVersion() : QString();
  const QString base      = host.baseFolder();
  const bool steps        = game != nullptr && hasManualSteps(host);

  QStringList items;
  // the copy held back or failed: the manual steps, for the user to decide
  bool decide = false;
  if (copy && steps) {
    const AutoCopyResult result = copyGameFilesIfSafe(host);
    decide = !result.replaced.isEmpty() || !result.error.isEmpty();
    if (!result.copied.isEmpty()) {
      items << Text::tr("MO2 Revamped copied %n files the list leaves for the game's folder "
                        "into it: %1.",
                        nullptr, int(result.copied.size()))
                   .arg(shortList(result.copied, 5));
    }
    if (!result.replaced.isEmpty()) {
      items << Text::tr("MO2 Revamped didn't copy the files the list leaves for the game's "
                        "folder: %n files there aren't the list's and would be replaced (%1). "
                        "Copy them below if the guide says so; what they replace is backed up.",
                        nullptr, int(result.replaced.size()))
                   .arg(shortList(result.replaced, 5));
    } else if (!result.error.isEmpty()) {
      items << Text::tr("The files the list leaves for the game's folder couldn't be copied: %1")
                   .arg(result.error.toHtmlEscaped());
    }
  }

  const GameFilesState state = steps ? gameFilesState(host) : GameFilesState();
  if (!info.manualFolders.isEmpty()) {
    if (steps && state.listed > 0 && !state.pending()) {
      if (!copy) {
        items << Text::tr("The files the list leaves for the game's folder are already there.");
      }
    } else if (!(steps && state.pending())) {
      QStringList folders;
      for (const QString& folder : info.manualFolders) {
        folders << QStringLiteral("<b>%1</b>").arg(
            QDir::toNativeSeparators(QDir(base).filePath(folder)).toHtmlEscaped());
      }
      items << Text::tr("The list leaves files for you to install by hand, as its guide "
                        "says (usually into the game's folder): %1. The game may not start, "
                        "or the list may not work, until they are in place.")
                   .arg(folders.join(QStringLiteral(", ")));
    }
  }
  if (!info.gameVersion.isEmpty() && !have.isEmpty()) {
    if (sameGameVersion(info.gameVersion, game)) {
      items << Text::tr("The list was made for version %1 of the game, the version you "
                        "have.")
                   .arg(info.gameVersion.toHtmlEscaped());
    } else {
      items << Text::tr("The list was made for version <b>%1</b> of the game, and you have "
                        "<b>%2</b>. Its script extender and some mods may refuse to start "
                        "until the game is that version; the list's guide says how to get "
                        "it.")
                   .arg(info.gameVersion.toHtmlEscaped(), have.toHtmlEscaped());
    }
  }

  // something still to do by hand (files not in place, the list's programs to
  // run, its tools and choices): the manual steps themselves, with the notice
  // on top, instead of a notice and then a window
  bool toDo = decide || state.pending();
  if (steps) {
    for (const ManualFolder& folder : scanFolders(base)) {
      toDo = toDo || !folder.forGame || !folder.programs.isEmpty();
    }
  }
  if (toDo) {
    log::info("wabbajack: the first opening shows the manual steps");
    showSteps(parent, host, items);
    return;
  }

  if (items.isEmpty()) {
    return;
  }
  if (!info.readme.isEmpty()) {
    items << guideItem(info);
  }

  FluentContentDialog dialog(parent, QStringLiteral("WabbajackListNoticeDialog"),
                             Text::tr("Before you start %1").arg(nameOf(info)),
                             Text::tr("What the list's guide still asks of you:"));
  for (const QString& item : items) {
    dialog.body()->addWidget(richLabel(host, item, &dialog));
  }
  QPushButton* stepsButton = nullptr;
  if (!info.manualFolders.isEmpty()) {
    stepsButton = dialog.addButton(Text::tr("Manual steps…"), true);
    QObject::connect(stepsButton, &QPushButton::clicked, &dialog, &QDialog::accept);
  }
  auto* ok = dialog.addButton(Text::tr("OK"), stepsButton == nullptr);
  QObject::connect(ok, &QPushButton::clicked, &dialog, &QDialog::reject);
  fit(dialog, 560);
  if (dialog.exec() == QDialog::Accepted && stepsButton != nullptr) {
    showManualSteps(parent, host);
  }
}

}  // namespace Wabbajack
