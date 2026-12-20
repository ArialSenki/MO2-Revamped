#ifndef MODORGANIZER_GAMEARCHIVES_H
#define MODORGANIZER_GAMEARCHIVES_H

#include <QString>
#include <QStringList>
#include <QVariant>
#include <utility>
#include <vector>

class QObject;

// MO2 Revamped: the files inside a game's own archives (Baldur's Gate 3's
// .pak) as the game plugin reads them, so they take part in the file
// structure like the files in Bethesda's BSAs (the mod list's archive
// conflict flags, the mod info's Conflicts tab, the Data tab). MO2 has no
// reader for these archives; the plugin has, and knows the order the game
// loads them in.
//
// A plugin declares it with one invokable method; a plugin without it is
// left as it is:
//
//   C++:    Q_INVOKABLE QVariant archiveContents(const QVariant& mods) const;
//   Python: def archiveContents(self, mods: list[list[str]]) -> list[dict]
//
// mods is a list of [name, absolute folder] for the active mods, lowest
// priority first. The answer is a list of maps, one per archive:
//
//   mod      the mod's name, as given
//   archive  the archive's path in the mod's folder ("Foo.pak", "Mods/Foo.pak")
//   order    where the game loads it; a higher order wins
//   files    the paths inside the archive, "/" or "\" separated, relative to
//            the data folder of the structure
//
// The answer can also move a mod's loose files, where the game finds them
// somewhere else than where the mod has them (Baldur's Gate 3: a mod's
// "Public" folder is deployed to "Data/Public", where the paks' files are
// too). Such a map has no "archive":
//
//   mod      the mod's name, as given
//   folder   a folder in the mod ("Public", "Mods/Foo", "Root/Data")
//   to       where its files go in the structure ("Data/Public", "Data")
//
// The moves are applied before the archives' files are added.
//
// It is asked on the interface's thread, only when archive parsing is on
// (Settings > Workarounds), once per refresh. The archives' order is the
// plugin's, so a mod moved, turned on or off makes a full refresh for such a
// game (OrganizerCore), not the quicker update of the structure in use.
namespace GameArchives
{

struct Archive
{
  QString mod;
  QString name;
  int order = -1;
  QStringList files;
};

struct Move
{
  QString mod;
  QString folder;
  QString to;
};

// the moves in a plugin's answer; dropped when the mod, the folder or the
// target is missing or not a clean relative path, or the target is inside the
// folder
std::vector<Move> parseMoves(const QVariant& answer);

// reads a plugin's answer; entries without a mod, an archive or files are
// dropped, as is a path (archive or file) with ".." or a drive
std::vector<Archive> parse(const QVariant& answer);

// whether the game plugin (a QObject) has the invokable archiveContents()
bool declares(const QObject* gamePlugin);

// asks the game plugin (a QObject) through its invokable archiveContents();
// an invalid QVariant when it has none
QVariant query(QObject* gamePlugin, const std::vector<std::pair<QString, QString>>& mods);

}  // namespace GameArchives

#endif  // MODORGANIZER_GAMEARCHIVES_H
