#pragma once

#include "archivebudget.h"

#include <QDirIterator>
#include <functional>

class QWidget;

namespace WinRARFallback::detail
{

// Unlike 7-Zip, WinRAR does not give us an entry list before it writes.
// Check the finished tree once, including empty files, directories and hidden
// entries. Charge against the original allowance, not the free space left
// after the files were written. Never descend through directory links.
inline bool fits(const QString& destination, Revamped::ExtractionBudget budget)
{
  Revamped::ArchiveBudget names;
  const QDir root(destination);
  const auto filters = QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot;
  QStringList pending{QString()};
  while (!pending.isEmpty()) {
    const QString prefix = pending.takeLast();
    QDirIterator entries(root.filePath(prefix), filters);
    while (entries.hasNext()) {
      const auto info = entries.nextFileInfo();
      const QString name = prefix + info.fileName();
      if (!names.admit(name) || !budget.admit(info.isDir() ? 0 : info.size(), 1)) {
        return false;
      }
      if (info.isDir() && !info.isSymLink() && !info.isJunction()) {
        pending.append(name + '/');
      }
    }
  }
  return true;
}

// Tests can lower the available space for one run without filling the disk.
bool extractWithSpaceLimit(QWidget* parent, const QString& winrar,
                           const QString& archivePath, const QString& destination,
                           QString& error, bool& incomplete,
                           const std::function<qint64()>& spaceLimit);

}  // namespace WinRARFallback::detail
