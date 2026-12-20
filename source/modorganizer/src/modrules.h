#ifndef MODORGANIZER_MODRULES_H
#define MODORGANIZER_MODRULES_H

#include <QString>
#include <QStringList>

#include <functional>
#include <map>
#include <vector>

// MO2 Revamped: the rules of mod names and mod priorities, kept apart from
// ModInfo, ModList and Profile so they can be tested without widgets
namespace ModRules
{

// the folder name decides what a mod is
bool isSeparatorName(const QString& name);
bool isBackupName(const QString& name);

// CON, nul.txt, Com1...: Windows can't make folders with these names
bool isReservedDeviceName(const QString& name);

// "data", "Overwrite" and the game's secondary data folders: the file structure
// keeps them as origins by those names
bool isReservedModName(const QString& name, const QStringList& secondaryFolders);

enum class RenameProblem
{
  None,
  DeviceName,       // of the name as typed
  Invalid,          // not a folder name, or empty
  FixedDeviceName,  // of the name once made valid
  ReservedName,
  InUse,         // another mod has it (ignoring case)
  BackupName,    // a regular mod named like a backup
  SeparatorName  // a regular mod named like a separator
};

struct RenameCheck
{
  RenameProblem problem = RenameProblem::None;
  QString fixed;  // the name as a folder name
};

// whether a mod can be renamed to that. existing: the names of all mods;
// special: the renamed mod is a backup or a separator (which may keep such
// names)
RenameCheck checkRename(const QString& newName, const QStringList& existing,
                        const QString& currentName, bool special,
                        const QStringList& secondaryFolders);

struct PriorityChange
{
  unsigned int index;
  int priority;
};

// the priorities that change when a mod goes to newPriority: the mods in
// between shift by one, the mod itself lands on the clamped priority.
//   byPriority:   every mod by its priority
//   regularCount: how many mods have a priority of their own (the others, as
//                 Overwrite and backups, come after them)
// newPriority is clamped to the regular ones and then to the last priority.
// Nothing changes (and the result is empty) when it is already there.
std::vector<PriorityChange> planMove(const std::map<int, unsigned int>& byPriority,
                                     int oldPriority, int& newPriority, int regularCount,
                                     unsigned int index);

// moves mods as a group so none passes another: those going up first (by
// priority from the highest), then the others
//   priorityOf(index): a mod's priority now
//   setPriority(index, newPriority&): moves one, false when it didn't move
//   moved(index, from, to): told of each move
void moveGroup(std::vector<int> indices, int newPriority,
               const std::function<int(int)>& priorityOf,
               const std::function<bool(int, int&)>& setPriority,
               const std::function<void(int, int, int)>& moved);

// the order a group is shifted by `offset` in: the first to go in the direction
// of the shift first, so one doesn't step on the next
std::vector<int> shiftOrder(std::vector<int> indices, int offset,
                            const std::function<int(int)>& priorityOf);

}  // namespace ModRules

#endif  // MODORGANIZER_MODRULES_H
