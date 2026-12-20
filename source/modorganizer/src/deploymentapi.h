#ifndef MODORGANIZER_DEPLOYMENTAPI_H
#define MODORGANIZER_DEPLOYMENTAPI_H

#include "deployengine.h"

#include <QString>
#include <QStringList>
#include <QVariant>
#include <vector>

class QObject;

// MO2 Revamped: what a game plugin declares for a real deployment
// (deployengine.h): the programs that start without usvfs, with the profile's
// files put where the game looks for them, and the targets those files go to.
//
// A plugin declares it with one invokable method; a plugin without it (every
// one written before it, C++ or Python) is left as it is, with the VFS:
//
//   C++:    Q_INVOKABLE QVariant deploymentTargets(const QString& profilePath) const;
//   Python: def deploymentTargets(self, profile_path: str) -> dict
//
// profilePath is the run's profile folder. The answer is a map:
//
//   executables  list of the programs that run on the deployment, relative to
//                the game folder ("bin/bg3.exe") or absolute; the launcher
//                and the Steam-started game are found by these too
//   vfs          list of the programs that keep the VFS while the instance uses
//                a deployment (a tool that has to write straight to
//                Overwrite), given like the executables
//   lock         the file that keeps two instances from deploying for the
//                game at once, absolute; default: mo2r-deploy.lock next to
//                the first target
//   targets      list of maps, each:
//     id         plain name, unique ("mods", "bin")
//     path       the real folder, absolute
//     technique  "junction" (default), "link" or "copy"
//     to         junction only: a folder (absolute, in a mod, Overwrite or the
//                profile folder) the junction points to straight, with no
//                files: what the program writes goes there (a profile's saves)
//     from       folders inside every active mod (and Overwrite) whose files
//                go to the target, relative paths kept ("Mods"); "" or "."
//                for the mod's whole folder; none: only "files"
//     include    wildcards over the file names taken from "from" ("*.pak");
//                none: every file
//     link       copy only: wildcards over the names of the files that are only
//                read ("*.archive"), hard linked instead of copied
//     files      list of {path, source}: a file by itself (source absolute,
//                in a mod, Overwrite or the profile folder)
//     rules      list of {pattern, action}: what happens to a file that
//                appears in the target while deployed (action "capture",
//                "leave" or "collect"), first match decides
//     capture    the folder inside Overwrite captured files go to; default:
//                the first "from" folder; "-": collected aside instead
//
// With an empty profilePath it is only asked whether the game supports a real
// deployment (Settings' switch): the answer is a map with "executables" and no
// targets, given at once, without looking at the mods or changing anything. With
// "default" false in that answer, the instance keeps the VFS until the switch is
// turned on (a deployment that is new for a game).
//
// The core decides the rest: the mods' order (a later mod's file wins), the
// hard links or copies, the journal and the giving back.
namespace DeploymentApi
{

struct TargetDecl
{
  Deploy::Target target;
  QStringList from;
  QStringList include;
  QStringList link;
  // the "capture" value as given (empty: not given)
  QString capture;
};

struct Declaration
{
  QStringList executables;
  // the programs that keep the VFS
  QStringList vfs;
  QString lockFile;
  std::vector<TargetDecl> targets;
  // what didn't make sense in the answer, for the log; a declaration with
  // problems is not used
  QStringList problems;

  bool valid() const { return problems.isEmpty() && !targets.empty() && !executables.isEmpty(); }
};

// reads a plugin's answer; an invalid QVariant (no method) gives an empty one
Declaration parse(const QVariant& answer);

// asks the game plugin (a QObject) through its invokable deploymentTargets();
// an invalid QVariant when it has none
QVariant query(QObject* gamePlugin, const QString& profilePath);

// whether the game plugin supports a real deployment at all, whatever the
// profile's mods or Root Builder decide for a start: query() with no profile
bool supported(QObject* gamePlugin);

// whether an instance that never touched the switch uses the deployment: yes,
// unless the plugin's answer without a profile says "default": false
bool onByDefault(QObject* gamePlugin);

// whether the program (absolute) is one of the declared executables
bool marks(const Declaration& d, const QString& binary, const QString& gameDir);

// whether the program (absolute) is one the plugin keeps on the VFS
bool keepsVfs(const Declaration& d, const QString& binary, const QString& gameDir);

// the absolute paths of the declared executables, cleaned, in lower case
QStringList executablePaths(const Declaration& d, const QString& gameDir);

// the engine's plan: modFolders are the active mods' folders, lowest priority
// first, with Overwrite last; a file MO2 hides (.mohidden) isn't placed, as the
// VFS doesn't show it; profileDir is allowed as a source root for the
// "files" entries
Deploy::Plan plan(const Declaration& d, const QStringList& modFolders,
                  const QString& modsDir, const QString& overwriteDir,
                  const QString& profileDir, const QString& owner);

}  // namespace DeploymentApi

#endif  // MODORGANIZER_DEPLOYMENTAPI_H
