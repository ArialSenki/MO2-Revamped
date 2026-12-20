#include "mergestaging.h"

#include <QHash>
#include <QSettings>
#include <QBuffer>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QStringList>

#include <optional>
#include <vector>

namespace MergeStaging
{

namespace
{
struct Step
{
  QString rel;
  bool hadOld;
};

// the folders of path that don't exist yet are made, and noted outermost first
bool makeFolders(const QString& path, QStringList& made)
{
  QStringList missing;
  QString dir = path;
  while (!dir.isEmpty() && !QFileInfo::exists(dir)) {
    missing.prepend(dir);
    const QString parent = QFileInfo(dir).absolutePath();
    if (parent == dir) {
      break;
    }
    dir = parent;
  }
  if (!dir.isEmpty() && QFileInfo::exists(dir) && !QFileInfo(dir).isDir()) {
    return false;
  }
  for (const QString& folder : missing) {
    if (!QDir().mkdir(folder)) {
      return false;
    }
    made.append(folder);
  }
  return true;
}

// also a link whose target is gone
bool present(const QString& path)
{
  const QFileInfo info(path);
  return info.exists() || info.isSymLink();
}

// the files of the plan, as paths inside the mod; nothing when it can't be read
std::optional<QStringList> readPlan(const QString& planFile)
{
  QFile file(planFile);
  if (!file.open(QIODevice::ReadOnly)) {
    return std::nullopt;
  }
  // read whole: a read that fails gave empty lines for ever. Nothing is done from
  // a plan read in part
  QByteArray content = file.readAll();
  if (file.error() != QFileDevice::NoError) {
    return std::nullopt;
  }
  QBuffer plan(&content);
  plan.open(QIODevice::ReadOnly);
  QStringList files;
  while (!plan.atEnd()) {
    QByteArray line = plan.readLine();
    // the stop came while the plan was written: half a name could be another file's
    if (!line.endsWith('\n')) {
      break;
    }
    while (line.endsWith('\n') || line.endsWith('\r')) {
      line.chop(1);
    }
    const QString rel = QDir::cleanPath(QString::fromUtf8(line));
    // nothing outside the mod
    if (rel.isEmpty() || rel == "." || rel == ".." || rel.startsWith("../") ||
        QDir::isAbsolutePath(rel)) {
      continue;
    }
    files.append(rel);
  }
  return files;
}
}  // namespace

Result apply(const QString& stagedDir, const QString& targetDir, const QString& backupDir)
{
  Result result;
  const QDir staged(stagedDir);
  std::vector<Step> steps;
  QStringList madeFolders;
  QStringList backupFolders;

  // the list first: the folder changes as the files leave it
  QStringList files;
  QStringList emptyFolders;
  {
    QDirIterator it(stagedDir, QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot |
                                   QDir::Hidden | QDir::System,
                    QDirIterator::Subdirectories);
    while (it.hasNext()) {
      it.next();
      const QFileInfo info = it.fileInfo();
      const QString rel    = staged.relativeFilePath(info.absoluteFilePath());
      if (info.isDir() && !info.isSymLink()) {
        if (QDir(info.absoluteFilePath()).isEmpty(QDir::AllEntries | QDir::NoDotAndDotDot |
                                                  QDir::Hidden | QDir::System)) {
          emptyFolders.append(rel);
        }
      } else {
        files.append(rel);
      }
    }
  }

  // false when a file set aside could not go back to its place
  bool restored = true;

  const auto undo = [&]() {
    bool clean = restored;
    for (auto step = steps.rbegin(); step != steps.rend(); ++step) {
      const QString inMod = targetDir + "/" + step->rel;
      // back to where it was extracted, so nothing of the new files is lost either
      if (!QFile::rename(inMod, stagedDir + "/" + step->rel)) {
        clean = false;
        continue;
      }
      if (step->hadOld && !QFile::rename(backupDir + "/" + step->rel, inMod)) {
        clean = false;
      }
    }
    for (auto folder = madeFolders.rbegin(); folder != madeFolders.rend(); ++folder) {
      QDir().rmdir(*folder);
    }
    return clean;
  };

  const auto fail = [&](const QString& path) {
    result.ok     = false;
    result.failed = path;
    result.undone = undo();
    return result;
  };

  for (const QString& rel : files) {
    const QString from  = stagedDir + "/" + rel;
    const QString inMod = targetDir + "/" + rel;
    if (!makeFolders(QFileInfo(inMod).absolutePath(), madeFolders)) {
      return fail(inMod);
    }
    const QFileInfo existing(inMod);
    bool hadOld = false;
    if (existing.exists() || existing.isSymLink()) {
      if (existing.isDir() && !existing.isSymLink()) {
        // a folder where the archive has a file
        return fail(inMod);
      }
      const QString kept = backupDir + "/" + rel;
      if (!makeFolders(QFileInfo(kept).absolutePath(), backupFolders) ||
          !QFile::rename(inMod, kept)) {
        return fail(inMod);
      }
      hadOld = true;
    }
    if (!QFile::rename(from, inMod)) {
      if (hadOld) {
        restored = QFile::rename(backupDir + "/" + rel, inMod);
      }
      return fail(inMod);
    }
    steps.push_back({rel, hadOld});
    ++result.moved;
    if (hadOld) {
      ++result.replaced;
    }
  }

  // folders the archive has with nothing in them
  for (const QString& rel : emptyFolders) {
    if (!makeFolders(targetDir + "/" + rel, madeFolders)) {
      return fail(targetDir + "/" + rel);
    }
  }
  return result;
}

bool writePlan(const QString& stagedDir, const QString& planFile)
{
  const QDir staged(stagedDir);
  QFile file(planFile);
  if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
    return false;
  }
  QDirIterator it(stagedDir, QDir::Files | QDir::Hidden | QDir::System,
                  QDirIterator::Subdirectories);
  while (it.hasNext()) {
    it.next();
    const QByteArray line = staged.relativeFilePath(it.filePath()).toUtf8() + '\n';
    if (file.write(line) != line.size()) {
      return false;
    }
  }
  // on the disk before the first file moves
  return file.flush() && (file.close(), file.error() == QFileDevice::NoError);
}

// Each file of the plan is in one of these states, whatever moment a merge or an undo
// stopped at (staged, mod, backup):
//   staged + old in the mod       not moved yet, or undone already
//   staged + old in the backup    set aside, its new version not in (or out again)
//   new in the mod + old backup   replaced
//   staged only / mod only        a file the mod didn't have, not moved / moved
// So nothing is ever deleted: a new file goes back to staged, which is what tells it
// from an old one that returned to its place.
bool undoInterrupted(const QString& planFile, const QString& stagedDir,
                     const QString& targetDir, const QString& backupDir)
{
  const auto files = readPlan(planFile);
  if (!files) {
    return false;
  }
  const QString target = QDir::cleanPath(targetDir);
  bool clean           = true;
  for (const QString& rel : *files) {
    const QString from  = stagedDir + "/" + rel;
    const QString inMod = target + "/" + rel;
    const QString kept  = backupDir + "/" + rel;
    if (!present(from) && present(inMod)) {
      QDir().mkpath(QFileInfo(from).absolutePath());
      if (!QFile::rename(inMod, from)) {
        clean = false;
        continue;
      }
    }
    if (present(kept)) {
      // the new one is out: the place is free unless a program put a file there
      if (present(inMod) || !QFile::rename(kept, inMod)) {
        clean = false;
      }
    } else if (!present(inMod)) {
      // the folders made for it, as far as they are empty
      QString dir = QFileInfo(inMod).absolutePath();
      while (dir.length() > target.length() && QDir().rmdir(dir)) {
        dir = QFileInfo(dir).absolutePath();
      }
    }
  }
  return clean;
}

Result finishInterrupted(const QString& planFile, const QString& stagedDir,
                         const QString& targetDir, const QString& backupDir)
{
  Result result;
  const auto files = readPlan(planFile);
  if (!files) {
    result.ok     = false;
    result.failed = planFile;
    return result;
  }
  // a new file that is nowhere (an undo by an older version deleted it): the merge
  // can't be finished, only undone
  for (const QString& rel : *files) {
    if (!present(stagedDir + "/" + rel) && !present(targetDir + "/" + rel)) {
      result.ok     = false;
      result.failed = targetDir + "/" + rel;
      return result;
    }
  }
  return apply(stagedDir, targetDir, backupDir);
}

QString preservePakLayout(const QString& staged, const QString& installed,
                          const QString& game)
{
  const auto folder = QStringLiteral("PAK_FILES");
  const QFileInfo oldDir(installed + "/" + folder);
  if (!oldDir.isDir()) {
    return {};
  }
  auto id = game.trimmed().toLower();
  if (id.isEmpty()) {
    QSettings meta(installed + "/meta.ini", QSettings::IniFormat);
    id = meta.value("gameName").toString().trimmed().toLower();
  }
  if (id != "baldursgate3" && id != "baldur's gate 3" && id != "bg3") {
    return {};
  }
  const QFileInfo newDir(staged + "/" + folder);
  if (oldDir.isJunction() || oldDir.isSymLink() || newDir.isJunction() ||
      newDir.isSymLink() || (newDir.exists() && !newDir.isDir())) {
    return folder;
  }

  // Wabbajack may place the same package at a different depth than Nexus.
  // Never pick the first of several packages with the same basename.
  const auto packages = [](const QString& root) {
    QHash<QString, QStringList> files;
    QDirIterator it(root, QDir::Files | QDir::Hidden | QDir::NoSymLinks,
                    QDirIterator::Subdirectories);
    while (it.hasNext()) {
      const auto file = it.nextFileInfo();
      if (file.suffix().compare("pak", Qt::CaseInsensitive) == 0) {
        files[file.fileName().toCaseFolded()].append(file.filePath());
      }
    }
    return files;
  };
  const auto previous = packages(installed);
  const auto incoming = packages(staged);
  QList<QPair<QString, QString>> moves;
  for (auto it = incoming.cbegin(); it != incoming.cend(); ++it) {
    const auto old = previous.value(it.key());
    bool inPakFolder = false;
    for (const auto& file : old) {
      if (QFileInfo(file).path().compare(oldDir.filePath(), Qt::CaseInsensitive) == 0) {
        inPakFolder = true;
        break;
      }
    }
    if (!inPakFolder) {
      continue;
    }
    if (old.size() != 1 || it.value().size() != 1) {
      return it.key();
    }
    const auto from = it.value().first();
    const auto to = newDir.filePath() + "/" + QFileInfo(old.first()).fileName();
    if (from.compare(to, Qt::CaseInsensitive) != 0) {
      moves.append(qMakePair(from, to));
    }
  }
  for (const auto& move : moves) {
    if (!QDir().mkpath(newDir.filePath()) || !QFile::rename(move.first, move.second)) {
      return QFileInfo(move.first).fileName();
    }
  }
  return {};
}

}  // namespace MergeStaging
