#ifndef GAMEFILECHECK_H
#define GAMEFILECHECK_H

// MO2 Revamped: whether the game folder is as the store left it. Steam keeps,
// for each installed depot, the list of its files with their sizes and SHA-1
// sums (depotcache\<depot>_<manifest>.manifest), so MO2 can tell which files of
// the folder aren't the game's, which were changed and which are gone, with no
// copy of its own made beforehand. It only reads: nothing is changed here.

#include <QByteArray>
#include <QCoreApplication>
#include <QHash>
#include <QList>
#include <QString>
#include <QStringList>

#include <atomic>
#include <functional>
#include <optional>

namespace GameFileCheck
{

// one file of Steam's list
struct Expected
{
  QString path;  // as Steam writes it, with '/'
  qint64 size = 0;
  QByteArray sha1;
  bool changes = false;  // a settings file or install script: it may differ

  bool operator==(const Expected&) const = default;
};

// what a depot's manifest lists; nothing when it isn't one MO2 can read (the
// names encrypted, another format, cut short)
std::optional<QList<Expected>> parseManifest(const QByteArray& data);

// the game as Steam has it installed
struct SteamApp
{
  QString appId;
  QString name;
  bool ready = false;                       // fully installed, no update under way
  QList<QPair<QString, QString>> depots;    // depot and manifest numbers
};

// from the text of an appmanifest_<id>.acf
std::optional<SteamApp> parseAppManifest(const QString& text, QString* installDir = nullptr);

enum class Kind
{
  Extra,
  Changed,
  Missing,
};

// what a file most likely is, for the list's second column
enum class Guess
{
  None,
  Extender,
  Graphics,      // ENB, ReShade, DXVK
  Mod,           // a plugin, an archive or a loose file in the data folder
  CreationClub,  // downloaded by the game itself
  Mo2,           // MO2's own archive invalidation
  Log,
  Program,       // a changed exe or DLL: patched or replaced
  Plugin,        // a changed plugin: cleaned or edited
};

struct Finding
{
  Kind kind = Kind::Extra;
  QString path;  // relative to the game folder, with '/'
  qint64 size = 0;
  Guess guess = Guess::None;
};

enum class Status
{
  Done,
  Cancelled,
  NotSteam,     // the folder isn't an installed Steam game's
  NotReady,     // Steam is installing or updating it
  NoFileList,   // Steam doesn't have the list of some depot
};

struct Report
{
  Status status = Status::Done;
  QString appId;
  int checked     = 0;  // the game's files looked at
  bool everything = false;
  QList<Finding> findings;

  int count(Kind kind) const;
};

struct Options
{
  QString gameDir;
  // the data folder relative to gameDir ("Data"); empty when it is the same
  QString dataFolder;
  // Steam's own folder, for a game in another library; empty: from the registry
  QString steamDir;
  // compare the content of every file; otherwise only of programs, plugins and
  // the small ones, and the size of the rest
  bool everything = false;
};

// progress gets the bytes compared so far and their total; runs on any thread
Report check(const Options& options, const std::atomic_bool& cancel,
             const std::function<void(qint64, qint64)>& progress = {});

Guess guessOf(Kind kind, const QString& path, const QString& dataFolder);

}  // namespace GameFileCheck

#endif  // GAMEFILECHECK_H
