#include "modrules.h"

#include <filesystemutilities.h>

#include <QRegularExpression>

#include <algorithm>
#include <climits>

namespace ModRules
{

bool isSeparatorName(const QString& name)
{
  static QRegularExpression separatorExp(
      QRegularExpression::anchoredPattern(".*_separator"));
  return separatorExp.match(name).hasMatch();
}

bool isBackupName(const QString& name)
{
  static QRegularExpression backupExp(
      // backups are made as "<name>_backup" (installationmanager);
      // ".*backup[0-9]*" also caught mods like "Weapons backup" and hid them
      QRegularExpression::anchoredPattern(".*_backup[0-9]*"));
  return backupExp.match(name).hasMatch();
}

bool isReservedDeviceName(const QString& name)
{
  // same check as the instance dialogs: the part before the first dot, upper case
  QString stem = name.section(QLatin1Char('.'), 0, 0).trimmed().toUpper();
  if (stem.isEmpty()) {
    return false;
  }
  return !MOBase::fixDirectoryName(stem);
}

bool isReservedModName(const QString& name, const QStringList& secondaryFolders)
{
  const QString trimmed = name.trimmed();
  if (trimmed.compare(QLatin1String("data"), Qt::CaseInsensitive) == 0 ||
      trimmed.compare(QLatin1String("overwrite"), Qt::CaseInsensitive) == 0) {
    return true;
  }
  for (const QString& folder : secondaryFolders) {
    if (trimmed.compare(folder, Qt::CaseInsensitive) == 0) {
      return true;
    }
  }
  return false;
}

RenameCheck checkRename(const QString& newName, const QStringList& existing,
                        const QString& currentName, bool special,
                        const QStringList& secondaryFolders)
{
  RenameCheck check;
  check.fixed = newName;

  // a device name first: fixDirectoryName() refuses those too, and the plain
  // "Invalid name" would hide the message that says why
  if (isReservedDeviceName(newName.trimmed())) {
    check.problem = RenameProblem::DeviceName;
    return check;
  }
  if (!MOBase::fixDirectoryName(check.fixed) || check.fixed.isEmpty()) {
    check.problem = RenameProblem::Invalid;
    return check;
  }
  // cov-exclude-begin: the check above already refuses every name whose part before the first dot is a device name once cleaned, and the cleaned name's is the same part
  if (isReservedDeviceName(check.fixed)) {
    check.problem = RenameProblem::FixedDeviceName;
    return check;
  }
  // cov-exclude-end
  if (isReservedModName(check.fixed, secondaryFolders)) {
    check.problem = RenameProblem::ReservedName;
    return check;
  }
  if (existing.contains(check.fixed, Qt::CaseInsensitive) &&
      check.fixed.toLower() != currentName.toLower()) {
    check.problem = RenameProblem::InUse;
    return check;
  }
  // the folder name decides what a mod is; a regular mod named like a backup or a
  // separator would come back as one at the next refresh
  if (!special) {
    if (isBackupName(check.fixed)) {
      check.problem = RenameProblem::BackupName;
    } else if (isSeparatorName(check.fixed)) {
      check.problem = RenameProblem::SeparatorName;
    }
  }
  return check;
}

std::vector<PriorityChange> planMove(const std::map<int, unsigned int>& byPriority,
                                     int oldPriority, int& newPriority, int regularCount,
                                     unsigned int index)
{
  std::vector<PriorityChange> changes;
  newPriority = std::clamp(newPriority, 0, regularCount - 1);
  if (newPriority == oldPriority) {
    return changes;
  }

  int lastPriority = INT_MIN;
  for (const auto& [priority, other] : byPriority) {
    if (newPriority < oldPriority && priority >= newPriority && priority < oldPriority) {
      changes.push_back({other, static_cast<int>(priority) + 1});
    } else if (newPriority > oldPriority && priority <= newPriority &&
               priority > oldPriority) {
      changes.push_back({other, static_cast<int>(priority) - 1});
    }
    lastPriority = std::max(lastPriority, priority);
  }

  newPriority = std::min(newPriority, lastPriority);
  changes.push_back({index, newPriority});
  return changes;
}

void moveGroup(std::vector<int> indices, int newPriority,
               const std::function<int(int)>& priorityOf,
               const std::function<bool(int, int&)>& setPriority,
               const std::function<void(int, int, int)>& moved)
{
  // by descending priority
  std::sort(indices.begin(), indices.end(),
            [&](int a, int b) { return priorityOf(a) > priorityOf(b); });

  // mods that are decreasing in priority
  for (int index : indices) {
    const int old = priorityOf(index);
    if (old > newPriority) {
      if (setPriority(index, newPriority)) {
        moved(index, old, newPriority);
      }
    }
  }

  // by ascending priority
  std::sort(indices.begin(), indices.end(),
            [&](int a, int b) { return priorityOf(a) < priorityOf(b); });

  // if at least one mod is increasing in priority, the target is that of the row
  // BELOW the dropped location, otherwise it's the one above
  for (int index : indices) {
    if (priorityOf(index) < newPriority) {
      --newPriority;
      break;
    }
  }

  // mods that are increasing in priority
  for (int index : indices) {
    const int old = priorityOf(index);
    if (old < newPriority) {
      if (setPriority(index, newPriority)) {
        moved(index, old, newPriority);
      }
    }
  }
}

std::vector<int> shiftOrder(std::vector<int> indices, int offset,
                            const std::function<int(int)>& priorityOf)
{
  std::sort(indices.begin(), indices.end(), [&](int lhs, int rhs) {
    const bool cmp = priorityOf(lhs) < priorityOf(rhs);
    return offset > 0 ? !cmp : cmp;
  });
  return indices;
}

}  // namespace ModRules
