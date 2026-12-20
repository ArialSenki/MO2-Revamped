#include "installslots.h"

#include <log.h>

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSettings>

#include <algorithm>
#include <map>

using namespace MOBase;

namespace InstallSlots
{

QStringList roots(const QString& modsDirectory, const QString& folderName)
{
  const QString mods = QDir::cleanPath(QDir::fromNativeSeparators(modsDirectory));
  QStringList result{QDir::cleanPath(QFileInfo(mods).absolutePath() + "/" + folderName),
                     QDir::cleanPath(mods + "/" + folderName)};
  result.removeDuplicates();
  return result;
}

QString freeSlot(const QString& root)
{
  QString slot;
  for (int n = 1; slot.isEmpty() || QFileInfo::exists(slot); ++n) {
    slot = root + "/" + QString::number(n);
  }
  return slot;
}

void writeManifest(const QString& slot, const QString& manifestName,
                   const QString& modsDirectory, const QString& mod)
{
  QSettings manifest(slot + "/" + manifestName, QSettings::IniFormat);
  manifest.setValue("modsPath", QDir::cleanPath(QDir::fromNativeSeparators(modsDirectory)));
  if (!mod.isNull()) {
    manifest.setValue("mod", mod);
  }
  manifest.setValue("date", QDateTime::currentDateTimeUtc().toString(Qt::ISODate));
  manifest.sync();
}

void removeAsideSlot(const QString& aside)
{
  // only empty folders go
  QDir slot          = QFileInfo(aside).dir();
  const QString root = QFileInfo(slot.absolutePath()).absolutePath();
  QFile::remove(slot.filePath(ReplacedManifestName));
  QDir().rmdir(slot.absolutePath());
  QDir().rmdir(root);
}

void removeMergeSlot(const QString& slot)
{
  QDir(slot).removeRecursively();
  QDir().rmdir(QFileInfo(slot).absolutePath());
}

QString backupName(const QString& directoryName)
{
  QString name = directoryName + "_backup";
  if (QDir(name).exists()) {
    int idx      = 2;
    QString temp = name + QString::number(idx);
    while (QDir(temp).exists()) {
      ++idx;
      temp = name + QString::number(idx);
    }
    name = temp;
  }
  return name;
}

QStringList replacedLeftovers(const QString& modsDirectory, const QString& folderName,
                              QStringList* older)
{
  struct Leftover
  {
    QString path;
    QDateTime date;
    int slot;
  };
  const QString mods = QDir::cleanPath(QDir::fromNativeSeparators(modsDirectory));
  std::map<QString, std::vector<Leftover>> byName;

  for (const QString& root : roots(modsDirectory, folderName)) {
    const auto slotList = QDir(root).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot);
    for (const QFileInfo& slot : slotList) {
      QDateTime date             = slot.lastModified();
      const QString manifestPath = slot.absoluteFilePath() + "/" + ReplacedManifestName;
      // no record: it is in this instance's own folder, which is all there is to go on
      if (QFileInfo::exists(manifestPath)) {
        const QSettings manifest(manifestPath, QSettings::IniFormat);
        const QString owner = manifest.value("modsPath").toString();
        // two instances can share the parent folder. A folder that moved along with
        // its instance keeps its name, and the old path is gone
        const bool same  = owner.compare(mods, Qt::CaseInsensitive) == 0;
        const bool moved = !QFileInfo::exists(owner) &&
                           QFileInfo(owner).fileName().compare(QFileInfo(mods).fileName(),
                                                               Qt::CaseInsensitive) == 0;
        if (!same && !moved) {
          continue;
        }
        const QDateTime recorded =
            QDateTime::fromString(manifest.value("date").toString(), Qt::ISODate);
        if (recorded.isValid()) {
          date = recorded;
        }
      }
      const auto modList =
          QDir(slot.absoluteFilePath()).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot);
      for (const QFileInfo& mod : modList) {
        byName[mod.fileName().toLower()].push_back(
            {mod.absoluteFilePath(), date, slot.fileName().toInt()});
      }
    }
  }

  // one copy of each mod at a time: restoring two would send the first to the Bin
  QStringList newest;
  for (auto& [name, copies] : byName) {
    std::sort(copies.begin(), copies.end(), [](const Leftover& a, const Leftover& b) {
      return a.date != b.date ? a.date > b.date : a.slot > b.slot;
    });
    newest.append(copies.front().path);
    if (older != nullptr) {
      for (std::size_t i = 1; i < copies.size(); ++i) {
        older->append(copies[i].path);
      }
    }
  }
  return newest;
}

std::vector<MergeLeftover> mergeLeftovers(const QString& modsDirectory,
                                          const QString& folderName)
{
  const QString mods = QDir::cleanPath(QDir::fromNativeSeparators(modsDirectory));
  std::vector<MergeLeftover> found;
  for (const QString& root : roots(modsDirectory, folderName)) {
    const auto slotList = QDir(root).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot);
    for (const QFileInfo& slot : slotList) {
      const QString path         = slot.absoluteFilePath();
      const QString manifestPath = path + "/" + MergeManifestName;
      // two instances can share the parent folder: only what says it is this one's
      if (!QFileInfo::exists(manifestPath)) {
        continue;
      }
      const QSettings manifest(manifestPath, QSettings::IniFormat);
      if (manifest.value("modsPath").toString().compare(mods, Qt::CaseInsensitive) != 0) {
        continue;
      }
      const QString mod = manifest.value("mod").toString();
      if (!QFileInfo::exists(path + "/" + MergePlanName)) {
        // it stopped while extracting: nothing had reached the mod, and the files
        // here are not all of the archive
        log::info("removing what a merge into '{}' that did not finish had extracted: {}",
                  mod, path);
        removeMergeSlot(path);
        continue;
      }
      // one folder in the mods folder, by its own name: not "." or "..", and
      // nothing Windows reads as another name (a final dot or space is dropped)
      if (mod.isEmpty() || mod.contains('/') || mod.contains('\\') || mod.endsWith('.') ||
          mod.endsWith(' ') || !QFileInfo(mods + "/" + mod).isDir()) {
        // the mod is gone or was renamed: the files stay for the user
        log::warn("the files of an unfinished merge into '{}' are in {}", mod, path);
        continue;
      }
      found.push_back({path, mod});
    }
  }
  return found;
}

}  // namespace InstallSlots
