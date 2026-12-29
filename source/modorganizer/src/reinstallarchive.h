#pragma once

#include <QDir>
#include <QFileInfo>
#include <QSet>

// The Downloads view also contains archives outside the writable directory.
// Resolve only on demand. Never infer a particular file from a Nexus page alone.
namespace ReinstallArchive
{
template <class Mod, class Downloads>
QString resolve(const Mod& mod, const Downloads& downloads)
{
  const auto saved = QDir::fromNativeSeparators(mod.installationFile());
  const QFileInfo original(saved);
  const auto root = downloads.getOutputDirectory();
  // A reused path may now hold another archive. Check the download record
  // before trusting a filename, including files in the writable directory.
  QString direct;
  if (!saved.isEmpty()) {
    if (original.isAbsolute() && original.isFile()) {
      direct = saved;
    } else if (!root.isEmpty()) {
      const auto relative = original.isAbsolute() ? original.fileName() : saved;
      if (!relative.split('/').contains("..")) {
        const auto path = QDir(root).filePath(relative);
        if (QFileInfo(path).isFile()) {
          direct = path;
        }
      }
    }
  }
  const auto directKey = QDir::cleanPath(direct);
  bool rejected = false;

  const auto ids = mod.installedFiles();
  const auto name = original.fileName();
  if (ids.empty() && name.isEmpty()) {
    return {};
  }
  QSet<QString> exact, named;
  const auto game = mod.gameName();
  for (int i = 0; i < downloads.numTotalDownloads(); ++i) {
    const auto* info = downloads.getFileInfo(i);
    const bool match = info && !game.isEmpty() && !info->gameName.isEmpty() &&
                       game.compare(info->gameName, Qt::CaseInsensitive) == 0 &&
                       info->modID > 0 && info->fileID > 0 &&
                       ids.count({info->modID, info->fileID});
    const auto path = downloads.getFilePath(i);
    if (!match && (name.isEmpty() ||
                   name.compare(QFileInfo(path).fileName(), Qt::CaseInsensitive) != 0)) {
      continue;
    }
    const bool atSource = !direct.isEmpty() &&
        QDir::cleanPath(path).compare(directKey, Qt::CaseInsensitive) == 0;
    const auto state = downloads.getState(i);
    const bool complete = state == Downloads::STATE_READY ||
                          state == Downloads::STATE_INSTALLED ||
                          state == Downloads::STATE_UNINSTALLED;
    const bool conflict = info && !match &&
        ((!game.isEmpty() && !info->gameName.isEmpty() &&
          game.compare(info->gameName, Qt::CaseInsensitive) != 0) ||
         (info->modID > 0 && mod.nexusId() > 0 && info->modID != mod.nexusId()) ||
         (!ids.empty() && info->fileID > 0 && info->modID > 0 &&
          !ids.count({info->modID, info->fileID})));
    if (!complete || conflict) {
      rejected |= atSource;
      continue;
    }
    if (!QFileInfo(path).isFile()) {
      continue;
    }
    if (match) {
      if (atSource) {
        return direct;
      }
      exact.insert(path);
    } else if (info && (ids.empty() || info->fileID <= 0)) {
      named.insert(path);
    }
  }
  if (exact.isEmpty() && !rejected && !direct.isEmpty()) {
    return direct;
  }
  const auto& candidates = exact.isEmpty() ? named : exact;
  return candidates.size() == 1 ? *candidates.begin() : QString();
}
}  // namespace ReinstallArchive
