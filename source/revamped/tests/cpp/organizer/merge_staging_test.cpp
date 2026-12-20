// MO2 Revamped: tests for MergeStaging::apply (mergestaging.cpp): the files of
// a merge move from the folder they were extracted to into the installed mod,
// and a move that can't finish leaves the mod as it was.
// Build and run: run.ps1 in this folder.
//   merge_staging_test <work folder>
#include "../fault_seam.h"
#include "mergestaging.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QMap>
#include <QString>

#include <atomic>
#include <cstdio>
#include <thread>

#include <windows.h>

namespace
{
int g_passed = 0;
int g_failed = 0;

void check(bool ok, const char* what, int line)
{
  if (ok) {
    ++g_passed;
  } else {
    ++g_failed;
    std::printf("FAIL line %d: %s\n", line, what);
  }
}
#define CHECK(x) check((x), #x, __LINE__)

void write(const QString& path, const QByteArray& bytes)
{
  QDir().mkpath(QFileInfo(path).absolutePath());
  QFile f(path);
  (void)f.open(QIODevice::WriteOnly);
  f.write(bytes);
}

// every file and folder under root, with the files' contents
QMap<QString, QByteArray> snapshot(const QString& root)
{
  QMap<QString, QByteArray> all;
  QDirIterator it(root, QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden,
                  QDirIterator::Subdirectories);
  while (it.hasNext()) {
    it.next();
    const QString rel = QDir(root).relativeFilePath(it.filePath());
    if (it.fileInfo().isDir()) {
      all.insert(rel + "/", {});
    } else {
      QFile f(it.filePath());
      (void)f.open(QIODevice::ReadOnly);
      all.insert(rel, f.readAll());
    }
  }
  return all;
}

struct Case
{
  QString staged, mod, backup;
  Case(const QString& work, const QString& name)
      : staged(work + "/" + name + "/slot/new"), mod(work + "/" + name + "/mods/Mod"),
        backup(work + "/" + name + "/slot/old")
  {
    // the installed mod
    write(mod + "/Mod.esp", "old plugin");
    write(mod + "/meta.ini", "[General]\nversion=1.0\n");
    write(mod + "/textures/a.dds", "old a");
    write(mod + "/textures/keep/only-old.dds", "only old");
    QDir().mkpath(mod + "/empty-old");
    QDir().mkpath(staged);
  }
};

void testMerge(const QString& work)
{
  Case c(work, "merge");
  write(c.staged + "/Mod.esp", "new plugin");
  write(c.staged + "/textures/a.dds", "new a");
  write(c.staged + "/textures/b.dds", "new b");
  write(c.staged + "/meshes/deep/er/m.nif", "new mesh");
  QDir().mkpath(c.staged + "/empty-new");

  const auto r = MergeStaging::apply(c.staged, c.mod, c.backup);
  CHECK(r.ok);
  CHECK(r.moved == 4);
  CHECK(r.replaced == 2);
  const auto mod = snapshot(c.mod);
  CHECK(mod.value("Mod.esp") == "new plugin");
  CHECK(mod.value("textures/a.dds") == "new a");
  CHECK(mod.value("textures/b.dds") == "new b");
  CHECK(mod.value("meshes/deep/er/m.nif") == "new mesh");
  CHECK(mod.value("textures/keep/only-old.dds") == "only old");
  CHECK(mod.value("meta.ini") == "[General]\nversion=1.0\n");
  CHECK(mod.contains("empty-new/"));
  CHECK(mod.contains("empty-old/"));
  // what it replaced waits in the backup until the caller drops it
  const auto old = snapshot(c.backup);
  CHECK(old.value("Mod.esp") == "old plugin");
  CHECK(old.value("textures/a.dds") == "old a");
}

void testCaseOnly(const QString& work)
{
  // the archive spells a name in another case: it is the same file
  Case c(work, "case");
  write(c.staged + "/Textures/A.DDS", "new a");
  const auto r = MergeStaging::apply(c.staged, c.mod, c.backup);
  CHECK(r.ok);
  CHECK(r.replaced == 1);
  const QStringList files = QDir(c.mod + "/textures").entryList(QDir::Files);
  CHECK(files.size() == 1);
  QFile f(c.mod + "/textures/a.dds");
  CHECK(f.open(QIODevice::ReadOnly) && f.readAll() == "new a");
}

// a folder in the mod where the archive has a file: that one can't be moved
void testUndo(const QString& work, const QString& name, const QString& blocked)
{
  Case c(work, name);
  write(c.mod + "/" + blocked + "/inside/x.txt", "x");
  write(c.staged + "/Mod.esp", "new plugin");
  write(c.staged + "/textures/a.dds", "new a");
  write(c.staged + "/textures/b.dds", "new b");
  write(c.staged + "/meshes/deep/m.nif", "new mesh");
  write(c.staged + "/zz/last.txt", "new last");
  write(c.staged + "/" + blocked, "a file where the mod has a folder");
  const auto before       = snapshot(c.mod);
  const auto stagedBefore = snapshot(c.staged);

  const auto r = MergeStaging::apply(c.staged, c.mod, c.backup);
  CHECK(!r.ok);
  CHECK(r.undone);
  CHECK(QFileInfo(r.failed).fileName() == QFileInfo(blocked).fileName());
  // the mod exactly as it was: no new file, no new folder, every old file back
  CHECK(snapshot(c.mod) == before);
  // and the new files are all still where they were extracted
  CHECK(snapshot(c.staged) == stagedBefore);
  // only the folders made for the replaced files may remain in the backup
  const auto backup = snapshot(c.backup);
  for (auto it = backup.cbegin(); it != backup.cend(); ++it) {
    CHECK(it.key().endsWith('/'));
  }
}

void testLocked(const QString& work)
{
  // a file of the mod that another program holds open, as the game would
  Case c(work, "locked");
  write(c.staged + "/Mod.esp", "new plugin");
  write(c.staged + "/textures/a.dds", "new a");
  write(c.staged + "/textures/b.dds", "new b");
  const auto before = snapshot(c.mod);
  QFile held(c.mod + "/textures/a.dds");
  CHECK(held.open(QIODevice::ReadOnly));
  const auto r = MergeStaging::apply(c.staged, c.mod, c.backup);
  held.close();
  if (r.ok) {
    // the system let the open file be renamed: nothing to undo here
    std::printf("the open file could be moved, the locked case was not tested\n");
    return;
  }
  CHECK(r.undone);
  CHECK(snapshot(c.mod) == before);
}

// the state a merge is in when the program dies while the files are moving
void stopPartway(const Case& c)
{
  write(c.staged + "/Mod.esp", "new plugin");
  write(c.staged + "/textures/a.dds", "new a");
  write(c.staged + "/textures/b.dds", "new b");
  write(c.staged + "/meshes/deep/m.nif", "new mesh");
  write(c.staged + "/meshes/later.nif", "new later");
  CHECK(MergeStaging::writePlan(c.staged, c.staged + "/../moving.txt"));
  // one replaced and one added file are in the mod
  QDir().mkpath(c.backup + "/textures");
  CHECK(QFile::rename(c.mod + "/textures/a.dds", c.backup + "/textures/a.dds"));
  CHECK(QFile::rename(c.staged + "/textures/a.dds", c.mod + "/textures/a.dds"));
  QDir().mkpath(c.mod + "/meshes/deep");
  CHECK(QFile::rename(c.staged + "/meshes/deep/m.nif", c.mod + "/meshes/deep/m.nif"));
  // and one was set aside when it stopped, its new version not in yet
  CHECK(QFile::rename(c.mod + "/Mod.esp", c.backup + "/Mod.esp"));
}

void testUndoInterrupted(const QString& work)
{
  Case c(work, "died-undo");
  const auto before = snapshot(c.mod);
  stopPartway(c);
  CHECK(snapshot(c.mod) != before);
  CHECK(MergeStaging::undoInterrupted(c.staged + "/../moving.txt", c.staged, c.mod, c.backup));
  CHECK(snapshot(c.mod) == before);

  // a plan with names that leave the mod touches nothing out there
  Case d(work, "died-plan");
  write(work + "/died-plan/mods/Other/keep.txt", "other mod");
  write(d.staged + "/../moving.txt", "../Other/keep.txt\nC:/Windows/x\n\nMod.esp\n");
  const auto all = snapshot(work + "/died-plan/mods");
  MergeStaging::undoInterrupted(d.staged + "/../moving.txt", d.staged, d.mod, d.backup);
  CHECK(snapshot(work + "/died-plan/mods").value("Other/keep.txt") == "other mod");
  CHECK(snapshot(work + "/died-plan/mods").size() == all.size() - 1);  // Mod.esp: in the plan
  CHECK(!MergeStaging::undoInterrupted(d.staged + "/../none.txt", d.staged, d.mod, d.backup));
}

void testFinishInterrupted(const QString& work)
{
  Case c(work, "died-finish");
  stopPartway(c);
  const auto r = MergeStaging::apply(c.staged, c.mod, c.backup);
  CHECK(r.ok);
  CHECK(r.moved == 3);
  const auto mod = snapshot(c.mod);
  CHECK(mod.value("Mod.esp") == "new plugin");
  CHECK(mod.value("textures/a.dds") == "new a");
  CHECK(mod.value("textures/b.dds") == "new b");
  CHECK(mod.value("meshes/deep/m.nif") == "new mesh");
  CHECK(mod.value("meshes/later.nif") == "new later");
  CHECK(mod.value("textures/keep/only-old.dds") == "only old");
}

void testNothing(const QString& work)
{
  Case c(work, "nothing");
  const auto before = snapshot(c.mod);
  const auto r      = MergeStaging::apply(c.staged, c.mod, c.backup);
  CHECK(r.ok);
  CHECK(r.moved == 0);
  CHECK(snapshot(c.mod) == before);
}
HANDLE holdNoShare(const QString& path)
{
  return ::CreateFileW(QDir::toNativeSeparators(path).toStdWString().c_str(), GENERIC_READ, 0,
                       nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
}

void release(HANDLE h)
{
  if (h != INVALID_HANDLE_VALUE) {
    ::CloseHandle(h);
  }
}

// a drive letter that isn't in use
QString freeDrive()
{
  const DWORD used = ::GetLogicalDrives();
  for (int i = 25; i >= 3; --i) {
    if (!(used & (1u << i))) {
      return QString(QChar(u'A' + i)) + ":/";
    }
  }
  return QString();
}

void testBlockedFolders(const QString& work)
{
  // the mod's folder is on a drive that isn't there
  const QString drive = freeDrive();
  if (!drive.isEmpty()) {
    Case c(work, "no-drive");
    write(c.staged + "/Mod.esp", "new plugin");
    const auto r = MergeStaging::apply(c.staged, drive + "nope/mod", c.backup);
    CHECK(!r.ok && r.undone);
    CHECK(QFile::exists(c.staged + "/Mod.esp"));
  }
  // a file where the archive has a folder
  {
    Case c(work, "file-for-folder");
    write(c.mod + "/blocking", "a file");
    write(c.staged + "/blocking/inner.txt", "inside");
    write(c.staged + "/Mod.esp", "new plugin");
    const auto before = snapshot(c.mod);
    const auto r      = MergeStaging::apply(c.staged, c.mod, c.backup);
    CHECK(!r.ok && r.undone);
    CHECK(snapshot(c.mod) == before);
  }
  // an empty folder of the archive where the mod has a file
  {
    Case c(work, "file-for-empty-folder");
    write(c.mod + "/hollow", "a file");
    QDir().mkpath(c.staged + "/hollow");
    write(c.staged + "/Mod.esp", "new plugin");
    const auto before = snapshot(c.mod);
    const auto r      = MergeStaging::apply(c.staged, c.mod, c.backup);
    CHECK(!r.ok && r.undone);
    CHECK(snapshot(c.mod) == before);
  }
  // a new file that can't be moved (another program has it open), with and without an old one
  for (bool hadOld : {false, true}) {
    Case c(work, hadOld ? "held-new-old" : "held-new");
    if (hadOld) {
      write(c.mod + "/held.txt", "old");
    }
    write(c.staged + "/held.txt", "new");
    const auto before = snapshot(c.mod);
    HANDLE h          = holdNoShare(c.staged + "/held.txt");
    const auto r      = MergeStaging::apply(c.staged, c.mod, c.backup);
    release(h);
    CHECK(!r.ok && r.undone);
    CHECK(snapshot(c.mod) == before);
  }
}

// files in the mod and in the backup that something holds open while the move is undone
void testUndoFailures(const QString& work)
{
  Case c(work, "undo-fails");
  write(c.staged + "/a-new.txt", "new a");
  write(c.mod + "/b-old.txt", "old b");
  write(c.staged + "/b-old.txt", "new b");
  for (int i = 0; i < 4000; ++i) {
    write(c.staged + QString("/f%1.txt").arg(i, 5, 10, QChar('0')), "x");
  }
  write(c.mod + "/zzz/inside.txt", "x");  // the move stops at the last one
  write(c.staged + "/zzz", "a file where the mod has a folder");

  std::atomic_bool stop{false};
  std::atomic<HANDLE> holdA{INVALID_HANDLE_VALUE};
  std::atomic<HANDLE> holdB{INVALID_HANDLE_VALUE};
  std::thread watcher([&] {
    while (!stop && (holdA == INVALID_HANDLE_VALUE || holdB == INVALID_HANDLE_VALUE)) {
      if (holdA == INVALID_HANDLE_VALUE && QFileInfo::exists(c.mod + "/a-new.txt")) {
        holdA = holdNoShare(c.mod + "/a-new.txt");
      }
      if (holdB == INVALID_HANDLE_VALUE && QFileInfo::exists(c.backup + "/b-old.txt")) {
        holdB = holdNoShare(c.backup + "/b-old.txt");
      }
    }
  });
  const auto r = MergeStaging::apply(c.staged, c.mod, c.backup);
  stop         = true;
  watcher.join();
  const bool both = holdA != INVALID_HANDLE_VALUE && holdB != INVALID_HANDLE_VALUE;
  release(holdA);
  release(holdB);
  CHECK(!r.ok);
  if (both) {
    CHECK(!r.undone);  // what the holders keep can't go back
  } else {
    std::printf("the watcher was too slow, the failed undo was not tested\n");
  }
}

void testPlanFiles(const QString& work)
{
  Case c(work, "plan");
  write(c.staged + "/a.txt", "a");
  // a plan file that can't be created
  CHECK(!MergeStaging::writePlan(c.staged, work + "/plan/no/such/folder/moving.txt"));
  // one whose bytes are locked
  const QString plan = work + "/plan/locked.txt";
  write(plan, QByteArray(100, 'x'));
  HANDLE h = ::CreateFileW(QDir::toNativeSeparators(plan).toStdWString().c_str(),
                           GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (h != INVALID_HANDLE_VALUE) {
    ::LockFile(h, 0, 0, 0xFFFFFFFFu, 0x7FFFFFFFu);
  }
  CHECK(!MergeStaging::writePlan(c.staged, plan));
  release(h);

  // the disk fills up while the list is written (more than Qt holds back before it
  // writes)
  Case big(work, "plan-full");
  for (int i = 0; i < 120; ++i) {
    write(big.staged + "/" + QString(150, 'n') + QString::number(i), "x");
  }
  {
    faultseam::FailWrites full(L"Qt6Core.dll", L"plan-full-moving.txt");
    CHECK(!MergeStaging::writePlan(big.staged, work + "/plan/plan-full-moving.txt"));
    CHECK(full.failed() > 0);
  }
  CHECK(MergeStaging::writePlan(big.staged, work + "/plan/plan-full-moving.txt"));
}

// a plan another program holds part of: it opens and can't be read, so nothing is
// undone and the caller keeps the files (it used to read empty lines for ever)
void testUndoUnreadablePlan(const QString& work)
{
  Case c(work, "died-unreadable");
  stopPartway(c);
  const QString plan = c.staged + "/../moving.txt";
  const auto mod     = snapshot(c.mod);
  const auto backup  = snapshot(c.backup);
  const auto staged  = snapshot(c.staged);
  {
    faultseam::HangGuard guard("undoing a merge whose plan can't be read");
    faultseam::LockedBytes held(QDir::toNativeSeparators(plan).toStdWString());
    CHECK(held.locked());
    CHECK(!MergeStaging::undoInterrupted(plan, c.staged, c.mod, c.backup));
  }
  CHECK(snapshot(c.mod) == mod && snapshot(c.backup) == backup &&
        snapshot(c.staged) == staged);
  CHECK(MergeStaging::undoInterrupted(plan, c.staged, c.mod, c.backup));
}

void testUndoInterruptedFailures(const QString& work)
{
  // the new file in the mod is held open: it can't be taken out
  {
    Case c(work, "died-held");
    stopPartway(c);
    HANDLE h = holdNoShare(c.mod + "/meshes/deep/m.nif");
    const bool clean = MergeStaging::undoInterrupted(c.staged + "/../moving.txt", c.staged, c.mod, c.backup);
    release(h);
    CHECK(!clean);
  }
  // an old file in the backup whose place in the mod is taken again
  {
    Case c(work, "died-taken");
    write(c.staged + "/Mod.esp", "new plugin");
    CHECK(MergeStaging::writePlan(c.staged, c.staged + "/../moving.txt"));
    write(c.backup + "/Mod.esp", "old plugin kept");  // set aside, new one not moved yet
    // the mod has a file again at its place (a program put one there)
    const bool clean = MergeStaging::undoInterrupted(c.staged + "/../moving.txt", c.staged, c.mod, c.backup);
    CHECK(!clean);
    CHECK(QFile::exists(c.backup + "/Mod.esp"));
  }
}

}  // namespace

int main(int argc, char** argv)
{
  if (argc < 2) {
    std::printf("usage: merge_staging_test <work folder>\n");
    return 2;
  }
  QString work = QDir::fromNativeSeparators(QString::fromLocal8Bit(argv[1]));
  QDir(work).removeRecursively();
  QDir().mkpath(work);
  work = QFileInfo(work).absoluteFilePath();

  testMerge(work);
  testCaseOnly(work);
  // stopped at the first file, in the middle and at the last one
  testUndo(work, "undo-first", "AAA-first");
  testUndo(work, "undo-middle", "textures/blocked.dds");
  testUndo(work, "undo-last", "zzz/last");
  testLocked(work);
  testUndoInterrupted(work);
  testFinishInterrupted(work);
  testNothing(work);

  testBlockedFolders(work);
  testUndoFailures(work);
  testPlanFiles(work);
  testUndoInterruptedFailures(work);
  testUndoUnreadablePlan(work);
  std::printf("merge_staging_test: %d passed, %d failed\n", g_passed, g_failed);
  return g_failed == 0 ? 0 : 1;
}
