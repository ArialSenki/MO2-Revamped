#ifndef MODORGANIZER_INSTALLSLOTS_H
#define MODORGANIZER_INSTALLSLOTS_H

#include <QString>
#include <QStringList>

#include <vector>

// MO2 Revamped: the numbered folders an install keeps beside the mods folder
// while it works: the old version of a mod a Replace set aside, and the
// files of a Merge that are on their way into a mod. Kept apart from
// InstallationManager so what they leave behind, after a crash or a failed
// install, can be tested on folders made for each case.
namespace InstallSlots
{

// in a replaced mod's numbered folder: whose it is and from when
inline const QString ReplacedManifestName = QStringLiteral("replaced.ini");
// in a merge's numbered folder: whose it is, and the files that were moving
inline const QString MergeManifestName = QStringLiteral("merging.ini");
inline const QString MergePlanName     = QStringLiteral("moving.txt");
// and what the install writes into the mod's meta.ini once the files are in
inline const QString MergeMetaName = QStringLiteral("install-meta.ini");

// where the numbered folders go: beside the mods folder, so they never show as
// a mod, and inside it (the mod list skips them) for a mods folder that is on
// a volume of its own
QStringList roots(const QString& modsDirectory, const QString& folderName);

// root/1, or the first number whose folder doesn't exist
QString freeSlot(const QString& root);

// says whose the folder is: the mods folder, the time and, for a merge, the mod
void writeManifest(const QString& slot, const QString& manifestName,
                   const QString& modsDirectory, const QString& mod = QString());

// removes the empty folders left after the version set aside is gone
void removeAsideSlot(const QString& aside);
void removeMergeSlot(const QString& slot);

// "<dir>_backup", or "<dir>_backup2", "_backup3"... the first that doesn't exist
QString backupName(const QString& directoryName);

// old versions a Replace left behind for this mods folder, the newest of each mod
// (by name, ignoring case; by date, then by folder number); the older copies of
// the same mods go in older
QStringList replacedLeftovers(const QString& modsDirectory, const QString& folderName,
                              QStringList* older);

struct MergeLeftover
{
  QString slot;
  QString mod;
};

// the merges of this mods folder that stopped while their files were moving into
// the mod. Those that stopped before (the mod is whole, the extracted files are
// not) are removed
std::vector<MergeLeftover> mergeLeftovers(const QString& modsDirectory,
                                          const QString& folderName);

}  // namespace InstallSlots

#endif  // MODORGANIZER_INSTALLSLOTS_H
