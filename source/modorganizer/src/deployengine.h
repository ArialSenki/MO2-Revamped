#ifndef MODORGANIZER_DEPLOYENGINE_H
#define MODORGANIZER_DEPLOYENGINE_H

#include <QString>
#include <QStringList>
#include <functional>
#include <vector>

// MO2 Revamped: a real deployment, for games that run without the VFS. What
// the game must see is put on disk before it starts and taken back after it,
// target by target:
//  - Junction: the user's folder is renamed aside and a junction to a folder
//    prepared in the state folder takes its place; the prepared folder holds
//    hard links to the mods' files (copies on a volume without them)
//  - Link: each file goes into the real folder as a hard link (a copy on a
//    volume without them); a user's file in the way is renamed aside
//  - Copy: the same with copies, for files the program writes (Item::link for
//    those it only reads)
// An in-place target may hold junction targets inside it (a profile folder
// and its saves); its snapshot and sweep pass over them.
// Every step is written to a journal and flushed to disk before it is taken,
// so a crash or a power cut is undone on the next start (restore()). The
// user's files are only ever renamed and given back: never deleted, never
// written over. Removing a junction never touches what it points to. Nothing
// a mod provides is written outside the declared targets: relative paths with
// tricks, sources behind links in a mod and links inside a target are refused.
// Files that appear in a target while it is deployed go to Overwrite (or stay,
// or are collected aside, as the target's rules say).
namespace Deploy
{

enum class Technique
{
  Junction,
  Link,
  Copy
};

// what happens to a file that appeared in a target while it was deployed
enum class NewFile
{
  // moved to the target's captureDir (Overwrite)
  Capture,
  // stays in the user's real folder, as if no deployment had been there
  // (logs and caches the game keeps for itself)
  Leave,
  // moved aside into <stateDir>/collected/<time>/<target>
  Collect
};

struct Rule
{
  // wildcards over the path relative to the target, with '/'; '*' also
  // crosses folders; any case
  QString pattern;
  NewFile action = NewFile::Capture;
};

struct Item
{
  // inside the target, with '/'
  QString relativePath;
  // absolute; must be inside one of the plan's source roots
  QString source;
  // a hard link in a Copy target too: a file programs only read (a big
  // archive), which a copy would only make slower
  bool link = false;
};

struct Target
{
  // unique in the plan, a plain name ("mods", "bin")
  QString id;
  // the user's real folder, absolute
  QString path;
  Technique technique = Technique::Junction;
  std::vector<Item> files;
  // the first matching rule decides; none: Capture
  std::vector<Rule> rules;
  // where captured files go (relative paths kept); empty: collected instead
  QString captureDir;
  // Junction only: a junction straight to this folder (absolute, inside a
  // source root, made if missing), instead of a prepared folder of links;
  // what the program writes goes there. No files then
  QString linkTo;
};

struct Plan
{
  // who deploys, for the messages (an instance's name)
  QString owner;
  // one per game: two instances can't deploy to it at once
  QString lockFile;
  // the folders the sources must be in (mods, overwrite), after links
  QStringList sourceRoots;
  std::vector<Target> targets;
  // the game's own files (its executables): when one changed by the give back
  // (Steam updated the game meanwhile), what appeared in the in-place targets
  // is the game's and stays, and an original a new game file took the place
  // of is collected aside instead of put back over it
  QStringList updateMarkers;
};

struct Result
{
  // the plan was applied, or everything was given back
  bool ok = false;
  // deploy() found the same deployment in place and changed nothing
  bool unchanged = false;
  // a program started for the deployment still runs, or another owner holds
  // the lock: nothing was done
  bool busy = false;
  int linked    = 0;
  int copied    = 0;
  int junctions = 0;
  // of the copies, those made because a hard link couldn't be (the volume
  // has none, or the mods are on another one)
  int copiedForLinks = 0;
  // user's files and folders renamed aside, and given back
  int setAside = 0;
  int returned = 0;
  // deployed files taken out
  int removed = 0;
  // new or changed files moved to captureDir / collected / left in place
  int captured  = 0;
  int collected = 0;
  int left      = 0;
  // journal steps an incremental deploy took or undid
  int changes = 0;
  // files the prepared folders had from the last run and still wanted
  // (deploy), or keep for the next one (give back)
  int reused = 0;
  int kept   = 0;
  // a mod's file changed through its hard link while deployed
  QStringList modified;
  // left as they were because something else was in the way (both kept)
  QStringList conflicts;
  // planned files refused or not placed, with the reason
  QStringList failed;
  // still in use: the journal stays and restore() is tried again later
  int pending = 0;
  QString error;
};

// puts the plan on disk. stateDir (<instance>/deploy/<game>) holds the
// journal and the prepared folders, and must be on the mods' volume for hard
// links. A give back leaves the prepared folders' files there (listed in
// cache.json): the next deploy only adds and removes what changed. With a
// deployment already there from the same state folder, only the differences
// are applied; while a program it recorded runs, only an identical plan is
// accepted. A failure part way gives everything back.
Result deploy(const Plan& plan, const QString& stateDir);

// gives everything back from stateDir's journal; nothing while a recorded
// program still runs, unless ignorePrograms
Result restore(const QString& stateDir, bool ignorePrograms = false);

bool hasJournal(const QString& stateDir);
QString journalPath(const QString& stateDir);

// the state folders under base with a journal
QStringList pendingStates(const QString& base);

// a program started while deployed: restore() waits for it to end
bool addProcess(const QString& stateDir, unsigned long pid);
// Creation time of an open Windows process (FILETIME ticks), or zero if unknown.
// Record that same identity without looking up a possibly reused PID again.
qint64 processCreated(void* process);
bool addProcess(const QString& stateDir, unsigned long pid, qint64 createdAt);

// whether a program the journal recorded (or the MO2 that deployed, if it
// isn't this one) still runs
bool programsRunning(const QString& stateDir);

// who holds lockFile: its owner and state folder; empty when free
QString lockOwner(const QString& lockFile, QString* stateDir = nullptr);

// whether path is a junction (or a directory symbolic link made in its
// place), and where it points
bool isJunction(const QString& path, QString* target = nullptr);

// (messages go through RootCopy's logger, MO2's log)

// tests: called before and after every journaled step; a test throws from it
// to stand for a crash at that point
using StepHook = std::function<void(const QString& step)>;
void setStepHook(StepHook hook);
// tests: called after each time the journal reaches the disk (what a power
// cut keeps)
void setFlushHook(std::function<void()> hook);
// tests: junctions refused, as Wine without reparse points does (folder
// links are then directory symbolic links)
void setNoJunctions(bool refused);

}  // namespace Deploy

#endif  // MODORGANIZER_DEPLOYENGINE_H
