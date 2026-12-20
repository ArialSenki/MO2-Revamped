// MO2 Revamped: tests for the folders an install leaves beside the mods folder
// (installslots.cpp, not shipped): where they go, numbering, the manifests, what
// a Replace left behind (the newest copy of each mod, other instances' folders,
// a moved instance), the merges that stopped half way and the backup names.
// Build and run: run.ps1 in this folder.
#include "installslots.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSettings>
#include <QString>

#include <cstdio>

using namespace InstallSlots;

namespace
{
int passed = 0;
int failed = 0;

void check(bool ok, const char* what, int line)
{
  if (ok) {
    ++passed;
  } else {
    ++failed;
    std::printf("FAIL line %d: %s\n", line, what);
  }
}

#define CHECK(...) check((__VA_ARGS__), #__VA_ARGS__, __LINE__)

QString g_root;
int g_case = 0;

// a fresh instance folder: <case>/inst/mods
QString newMods()
{
  const QString base = g_root + "/c" + QString::number(++g_case);
  QDir().mkpath(base + "/inst/mods");
  return base + "/inst/mods";
}

void touch(const QString& path, const QByteArray& data = "x")
{
  QDir().mkpath(QFileInfo(path).absolutePath());
  QFile f(path);
  f.open(QIODevice::WriteOnly);
  f.write(data);
}

// a Replace's numbered folder holding one mod
void aside(const QString& mods, const QString& root, int slot, const QString& mod,
           const QString& owner, const QString& date)
{
  const QString dir = root + "/" + QString::number(slot);
  QDir().mkpath(dir + "/" + mod);
  touch(dir + "/" + mod + "/a.txt");
  if (!owner.isNull()) {
    QSettings m(dir + "/" + ReplacedManifestName, QSettings::IniFormat);
    m.setValue("modsPath", owner);
    if (!date.isNull()) {
      m.setValue("date", date);
    }
    m.sync();
  }
  (void)mods;
}

void testRoots()
{
  const QString mods = newMods();
  const auto r       = roots(mods, ".mo2-replaced");
  CHECK(r.size() == 2);
  CHECK(r[0] == QFileInfo(mods).absolutePath() + "/.mo2-replaced");
  CHECK(r[1] == mods + "/.mo2-replaced");
  // native separators and a trailing slash give the same
  CHECK(roots(QDir::toNativeSeparators(mods) + "/", ".mo2-replaced") == r);
  // the same folder twice is listed once (a mods folder at the root of a drive
  // has no parent of its own to be beside)
  const auto top = roots("C:/", "x");
  CHECK(top.size() == 1 || top[0] != top[1]);
}

void testSlots()
{
  const QString mods = newMods();
  const QString root = mods + "/.r";
  CHECK(freeSlot(root) == root + "/1");
  QDir().mkpath(root + "/1");
  CHECK(freeSlot(root) == root + "/2");
  // a gap isn't reused before the end, a file counts as taken
  QDir().mkpath(root + "/3");
  touch(root + "/2");
  CHECK(freeSlot(root) == root + "/4");

  QDir().mkpath(root + "/4");
  writeManifest(root + "/4", MergeManifestName, mods + "\\", "Some Mod");
  const QSettings m(root + "/4/" + MergeManifestName, QSettings::IniFormat);
  CHECK(m.value("modsPath").toString() == mods);
  CHECK(m.value("mod").toString() == "Some Mod");
  CHECK(QDateTime::fromString(m.value("date").toString(), Qt::ISODate).isValid());
  // a Replace's has no mod
  writeManifest(root + "/3", ReplacedManifestName, mods);
  const QSettings r(root + "/3/" + ReplacedManifestName, QSettings::IniFormat);
  CHECK(!r.contains("mod"));
}

void testRemoveSlots()
{
  const QString mods = newMods();
  const QString root = mods + "/.r";
  // the version set aside is gone: the numbered folder and, empty, the root
  QDir().mkpath(root + "/1");
  touch(root + "/1/" + ReplacedManifestName);
  removeAsideSlot(root + "/1/ModA");
  CHECK(!QFileInfo::exists(root + "/1"));
  CHECK(!QFileInfo::exists(root));

  // another leftover keeps the root, and what is still in the folder stays
  QDir().mkpath(root + "/1");
  QDir().mkpath(root + "/2/Other");
  touch(root + "/1/" + ReplacedManifestName);
  touch(root + "/1/keep.txt");
  removeAsideSlot(root + "/1/ModA");
  CHECK(QFileInfo::exists(root + "/1/keep.txt"));
  CHECK(!QFileInfo::exists(root + "/1/" + ReplacedManifestName));
  CHECK(QFileInfo::exists(root + "/2/Other"));

  // a merge's folder goes whole
  touch(root + "/2/new/f.txt");
  removeMergeSlot(root + "/2");
  CHECK(!QFileInfo::exists(root + "/2"));
  CHECK(QFileInfo::exists(root + "/1"));
}

void testBackupName()
{
  const QString mods = newMods();
  const QString mod  = mods + "/Mod";
  CHECK(backupName(mod) == mod + "_backup");
  QDir().mkpath(mod + "_backup");
  CHECK(backupName(mod) == mod + "_backup2");
  QDir().mkpath(mod + "_backup2");
  QDir().mkpath(mod + "_backup3");
  CHECK(backupName(mod) == mod + "_backup4");
}

void testReplacedLeftovers()
{
  {
    // nothing there
    const QString mods = newMods();
    QStringList older;
    CHECK(replacedLeftovers(mods, ".r", &older).isEmpty());
    CHECK(older.isEmpty());
  }
  {
    // the newest of each mod by date, names compared ignoring case; the older
    // copies are told apart
    const QString mods = newMods();
    const QString root = QFileInfo(mods).absolutePath() + "/.r";
    aside(mods, root, 1, "SkyUI", mods, "2026-01-01T10:00:00Z");
    aside(mods, root, 2, "skyui", mods, "2026-03-01T10:00:00Z");
    aside(mods, root, 3, "SKYUI", mods, "2026-02-01T10:00:00Z");
    aside(mods, root, 4, "Other", mods, "2026-01-05T10:00:00Z");
    QStringList older;
    QStringList newest = replacedLeftovers(mods, ".r", &older);
    newest.sort();
    CHECK(newest.size() == 2);
    CHECK(newest.contains(root + "/2/skyui"));
    CHECK(newest.contains(root + "/4/Other"));
    older.sort();
    CHECK((older == QStringList{root + "/1/SkyUI", root + "/3/SKYUI"}));
    // without asking for the older ones, the same newest
    QStringList again = replacedLeftovers(mods, ".r", nullptr);
    again.sort();
    CHECK(again == newest);
  }
  {
    // the same date: the higher number is the later one; 10 is after 9 (a number,
    // not text)
    const QString mods = newMods();
    const QString root = QFileInfo(mods).absolutePath() + "/.r";
    aside(mods, root, 9, "Mod", mods, "2026-01-01T10:00:00Z");
    aside(mods, root, 10, "Mod", mods, "2026-01-01T10:00:00Z");
    CHECK((replacedLeftovers(mods, ".r", nullptr) == QStringList{root + "/10/Mod"}));
  }
  {
    // another instance sharing the parent folder: not ours
    const QString mods  = newMods();
    const QString other = QFileInfo(mods).absolutePath() + "/other/mods";
    QDir().mkpath(other);
    const QString root = QFileInfo(mods).absolutePath() + "/.r";
    aside(mods, root, 1, "Mine", mods, "2026-01-01T10:00:00Z");
    aside(mods, root, 2, "Theirs", other, "2026-01-01T10:00:00Z");
    CHECK((replacedLeftovers(mods, ".r", nullptr) == QStringList{root + "/1/Mine"}));
  }
  {
    // an instance moved along with its folder: the recorded path is gone but the
    // folder's name is the same
    const QString mods = newMods();
    const QString root = QFileInfo(mods).absolutePath() + "/.r";
    aside(mods, root, 1, "Moved", "D:/gone/elsewhere/mods", "2026-01-01T10:00:00Z");
    CHECK((replacedLeftovers(mods, ".r", nullptr) == QStringList{root + "/1/Moved"}));
    // a recorded path that is gone with another folder name is another instance's
    aside(mods, root, 2, "NotMine", "D:/gone/elsewhere/otherfolder", "2026-01-01T10:00:00Z");
    CHECK((replacedLeftovers(mods, ".r", nullptr) == QStringList{root + "/1/Moved"}));
  }
  {
    // no manifest: it is inside this instance's own folder, so it is ours
    const QString mods = newMods();
    const QString root = mods + "/.r";
    aside(mods, root, 1, "Plain", QString(), QString());
    CHECK((replacedLeftovers(mods, ".r", nullptr) == QStringList{root + "/1/Plain"}));
  }
  {
    // a manifest with a broken date still lists the mod, by the folder's time
    const QString mods = newMods();
    const QString root = QFileInfo(mods).absolutePath() + "/.r";
    aside(mods, root, 1, "Odd", mods, "not a date");
    CHECK((replacedLeftovers(mods, ".r", nullptr) == QStringList{root + "/1/Odd"}));
  }
  {
    // both roots at once: the one beside the mods folder and the one inside it
    const QString mods = newMods();
    aside(mods, QFileInfo(mods).absolutePath() + "/.r", 1, "Mod", mods,
          "2026-01-01T10:00:00Z");
    aside(mods, mods + "/.r", 1, "Mod", mods, "2026-02-01T10:00:00Z");
    QStringList older;
    const auto newest = replacedLeftovers(mods, ".r", &older);
    CHECK(newest.size() == 1 && newest[0] == mods + "/.r/1/Mod");
    CHECK(older.size() == 1);
  }
}

// a merge's numbered folder
QString mergeSlot(const QString& mods, int n, const QString& owner, const QString& mod,
                  bool withPlan)
{
  const QString slot = QFileInfo(mods).absolutePath() + "/.m/" + QString::number(n);
  QDir().mkpath(slot + "/new");
  touch(slot + "/new/f.txt");
  QSettings m(slot + "/" + MergeManifestName, QSettings::IniFormat);
  m.setValue("modsPath", owner);
  m.setValue("mod", mod);
  m.sync();
  if (withPlan) {
    touch(slot + "/" + MergePlanName, "f.txt\n");
  }
  return slot;
}

void testMergeLeftovers()
{
  const QString mods = newMods();
  QDir().mkpath(mods + "/Mod");
  QDir().mkpath(mods + "/Other");
  const QString other = QFileInfo(mods).absolutePath() + "/other/mods";
  QDir().mkpath(other);

  // stopped while moving: reported
  const QString moving = mergeSlot(mods, 1, mods, "Mod", true);
  // stopped while extracting: removed, nothing had reached the mod
  const QString extracting = mergeSlot(mods, 2, mods, "Other", false);
  // another instance's: left alone
  const QString foreign = mergeSlot(mods, 3, other, "Mod", true);
  // the mod is gone: left for the user, not reported
  const QString gone = mergeSlot(mods, 4, mods, "Deleted", true);
  // a mod name that points outside the mods folder is never used
  const QString evil = mergeSlot(mods, 5, mods, "../Mod", true);
  const QString evil2 = mergeSlot(mods, 6, mods, "a\\b", true);
  const QString noMod = mergeSlot(mods, 7, mods, "", true);
  // no manifest at all: not ours to touch
  QDir().mkpath(QFileInfo(mods).absolutePath() + "/.m/8/new");
  // the case of the owner path differs: still ours
  const QString upper = mergeSlot(mods, 9, mods.toUpper(), "Other", true);
  // the mods folder itself or its parent, and names Windows reads as another
  // mod's (a final dot or space is dropped): never used either
  const QString parent  = mergeSlot(mods, 10, mods, "..", true);
  const QString self    = mergeSlot(mods, 11, mods, ".", true);
  const QString dot     = mergeSlot(mods, 12, mods, "Mod.", true);
  const QString space   = mergeSlot(mods, 13, mods, "Mod ", true);

  const auto found = mergeLeftovers(mods, ".m");
  CHECK(found.size() == 2);
  bool sawMoving = false, sawUpper = false;
  for (const auto& l : found) {
    sawMoving = sawMoving || (l.slot == moving && l.mod == "Mod");
    sawUpper  = sawUpper || (l.slot == upper && l.mod == "Other");
  }
  CHECK(sawMoving);
  CHECK(sawUpper);
  CHECK(!QFileInfo::exists(extracting));
  CHECK(QFileInfo::exists(foreign));
  CHECK(QFileInfo::exists(gone));
  CHECK(QFileInfo::exists(evil));
  CHECK(QFileInfo::exists(evil2));
  CHECK(QFileInfo::exists(noMod));
  for (const QString& slot : {parent, self, dot, space}) {
    CHECK(QFileInfo::exists(slot + "/new/f.txt"));
    for (const auto& l : found) {
      CHECK(l.slot != slot);
    }
  }
  CHECK(QFileInfo::exists(QFileInfo(mods).absolutePath() + "/.m/8/new"));
  // asking again finds the same and removes nothing more
  CHECK(mergeLeftovers(mods, ".m").size() == 2);
}
}  // namespace

int main(int argc, char** argv)
{
  g_root = argc > 1 ? QDir::fromNativeSeparators(QString::fromLocal8Bit(argv[1]))
                    : QDir::tempPath() + "/mo2r-installslots-test";
  QDir(g_root).removeRecursively();
  QDir().mkpath(g_root);

  testRoots();
  testSlots();
  testRemoveSlots();
  testBackupName();
  testReplacedLeftovers();
  testMergeLeftovers();
  std::printf("installslots_test: %d passed, %d failed\n", passed, failed);
  return failed == 0 ? 0 : 1;
}
