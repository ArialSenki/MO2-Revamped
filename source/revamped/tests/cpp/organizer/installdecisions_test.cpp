// MO2 Revamped: tests for the decisions of the install manager (installationdecisions.cpp,
// not shipped): what a download's .meta says, version and mod id guesses, the mod's
// meta.ini keys on a first install, a merge and a re-install, Replace's file helpers,
// the temporary files, the failure texts and the Tester mode line. Build and run:
// coverage.ps1 -Only organizer -OnlyTests installdecisions_test
#include "installationdecisions.h"

#include "testkit.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QSettings>
#include <QStorageInfo>

#include <limits>

#include <chrono>
#include <thread>

using namespace InstallDecisions;
using kit::write;
#define CHECK(...) kit::check((__VA_ARGS__), #__VA_ARGS__, __LINE__)

namespace
{
QString g_dir;

void testReadMeta()
{
  // no .meta: nothing read, the id passed in stays
  auto m = readDownloadMeta(g_dir + "/none.7z.meta", 77);
  CHECK(!m.exists && m.modID == 77 && m.version.isEmpty() && m.repository.isEmpty() &&
        m.fileCategoryID == 1);

  write(g_dir + "/full.7z.meta",
        "[General]\ngameName=skyrimse\nmodID=5\nfileID=9\nname=<b>Nice</b>\n"
        "modName=Nice Mod\nversion=1.2\nnewestVersion=1.3\ncategory=14\n"
        "repository=Nexus\nfileCategory=3\n");
  m = readDownloadMeta(g_dir + "/full.7z.meta", 0);
  CHECK(m.exists && m.gameName == "skyrimse" && m.modID == 5 && m.name == "<b>Nice</b>");
  CHECK(m.modName == "Nice Mod" && m.version == "1.2" && m.newestVersion == "1.3");
  CHECK(m.category == 14 && m.repository == "Nexus" && m.fileCategoryID == 3);

  // no repository: a paired mod and file id says Nexus
  write(g_dir + "/legacy.7z.meta", "[General]\nmodID=5\nfileID=9\n");
  m = readDownloadMeta(g_dir + "/legacy.7z.meta", 0);
  CHECK(m.exists && m.repository == "Nexus" && m.fileCategoryID == 1 && m.category == 0);
  // a mod id with no file id, a file id with no mod id: unknown
  write(g_dir + "/a.7z.meta", "[General]\nmodID=5\n");
  CHECK(readDownloadMeta(g_dir + "/a.7z.meta", 0).repository.isEmpty());
  write(g_dir + "/b.7z.meta", "[General]\nfileID=5\n");
  CHECK(readDownloadMeta(g_dir + "/b.7z.meta", 0).repository.isEmpty());
  // an explicit empty repository stays empty
  write(g_dir + "/c.7z.meta", "[General]\nmodID=5\nfileID=9\nrepository=\n");
  CHECK(readDownloadMeta(g_dir + "/c.7z.meta", 0).repository.isEmpty());

  write(g_dir + "/other.meta", "[General]\nmodID=1\nrepository=Other\ncategory=42\nfileCategory=3\n");
  m = readDownloadMeta(g_dir + "/other.meta", 0);
  CHECK(m.repository == "Other" && m.category == 0 && m.fileCategoryID == 3);
  write(g_dir + "/legacy-category.meta", "[General]\nmodID=1\ncategory=42\n");
  CHECK(readDownloadMeta(g_dir + "/legacy-category.meta", 0).category == 42);
  write(g_dir + "/padded.meta", "[General]\nrepository=\" NeXuS \"\ncategory=42\n");
  CHECK(readDownloadMeta(g_dir + "/padded.meta", 0).category == 42);
  write(g_dir + "/negative.meta", "[General]\nrepository=Nexus\ncategory=-1\n");
  CHECK(readDownloadMeta(g_dir + "/negative.meta", 0).category == 0);
}

void testGuesses()
{
  CHECK(!canMapCategory(0, true, true));
  CHECK(!canMapCategory(-1, true, true));
  CHECK(canMapCategory(14, true, true));
  CHECK(!canMapCategory(14, false, true));
  CHECK(!canMapCategory(14, true, false));

  const QDateTime when(QDate(2024, 3, 7), QTime(1, 2, 3));
  int calls = 0;
  const auto parse = [&](const QString& name, QString& version) {
    ++calls;
    if (name == "Mod-1-2-3.7z") {
      version = "2.3";
    }
  };
  // a version in the .meta is kept, nobody is asked
  CHECK(guessVersion("1.0", "Mod-1-2-3.7z", when, parse) == "1.0" && calls == 0);
  // the file name says it
  CHECK(guessVersion("", "Mod-1-2-3.7z", when, parse) == "2.3" && calls == 1);
  // nothing says it: the date of the file
  CHECK(guessVersion("", "other.7z", when, parse) == "d2024.3.7" && calls == 2);

  bool mismatch = true;
  CHECK(chooseModID(0, 12, &mismatch) == 12 && !mismatch);
  CHECK(chooseModID(0, -1, &mismatch) == 0 && mismatch);
  CHECK(chooseModID(5, 5, &mismatch) == 5 && !mismatch);
  CHECK(chooseModID(5, 6, &mismatch) == 5 && mismatch);
  CHECK(chooseModID(5, -1, &mismatch) == 5 && mismatch);
  CHECK(chooseModID(0, 0, nullptr) == 0);
  CHECK(chooseModID(5, 6, nullptr) == 5);

  CHECK(currentFileName("C:/dl/a.7z", "a.7z", true) == "a.7z");
  CHECK(currentFileName("C:/dl/a.7z", "a.7z", false) == "C:/dl/a.7z");
}

QVariant keyOf(const QString& ini, const QString& key)
{
  QSettings s(ini, QSettings::IniFormat);
  return s.value(key);
}

void testWriteMeta()
{
  {
    const QString file = g_dir + "/reinstall/meta.ini";
    QDir().mkpath(g_dir + "/reinstall");
    QSettings old(file, QSettings::IniFormat);
    old.setValue("version", "1.1.0.0");
    old.setValue("modid", 9832);
    old.setValue("gameName", "baldursgate3");
    old.setValue("installationFile", "AahzLib.zip");
    const QString date = "d2026.12.14";
    auto pick = [&](QString name, int id, int mod = 9832, QString game = "baldursgate3") {
      old.sync();
      return versionForReinstall(file, name, game, mod, id, date);
    };
    CHECK(pick("C:/moved/AAHZLIB.zip", 0) == "1.1.0.0");
    CHECK(pick("other.zip", 0) == date);
    old.beginWriteArray("installedFiles");
    old.setArrayIndex(0);
    old.setValue("modid", 9832);
    old.setValue("fileid", 78079);
    old.endArray();
    CHECK(pick("renamed.zip", 78079) == "1.1.0.0");
    CHECK(pick("AahzLib.zip", 78080) == date);
    CHECK(pick("AahzLib.zip", 78079, 14) == date);
    CHECK(pick("AahzLib.zip", 78079, 9832, "skyrimse") == date);
    old.setValue("version", "0.0");
    CHECK(pick("AahzLib.zip", 78079) == date);
    old.setValue("version", "");
    CHECK(pick("AahzLib.zip", 78079) == date);
  }
  const QString ini = g_dir + "/mod1/meta.ini";
  QDir().mkpath(g_dir + "/mod1");

  MetaValues v;
  v.gameName         = "skyrimse";
  v.modID            = 5;
  v.version          = "1.0";
  v.newestVersion    = "1.1";
  v.categoryID       = 7;
  v.nexusCategory    = 14;
  v.fileCategoryID   = 2;
  v.installationFile = "a.7z";
  v.repository       = "Nexus";
  writeInstallMeta(ini, v);
  CHECK(keyOf(ini, "gameName") == "skyrimse" && keyOf(ini, "modid") == 5);
  CHECK(keyOf(ini, "version") == "1.0" && keyOf(ini, "newestVersion") == "1.1");
  CHECK(keyOf(ini, "nexusCategory") == 14);
  CHECK(keyOf(ini, "category") == "7" && keyOf(ini, "nexusFileStatus") == 2);
  CHECK(keyOf(ini, "installationFile") == "a.7z" && keyOf(ini, "repository") == "Nexus");

  // a re-install with nothing known keeps the earlier values; the hand-set category too
  {
    QSettings s(ini, QSettings::IniFormat);
    s.setValue("category", "99");
    s.beginWriteArray("installedFiles");
    s.setArrayIndex(0);
    s.setValue("a", "x");
    s.endArray();
  }
  MetaValues blank;
  blank.installationFile = "b.7z";
  writeInstallMeta(ini, blank);
  CHECK(keyOf(ini, "gameName") == "skyrimse" && keyOf(ini, "modid") == 5);
  CHECK(keyOf(ini, "version") == "1.0" && keyOf(ini, "newestVersion") == "1.1");
  CHECK(keyOf(ini, "nexusCategory") == 14);
  CHECK(keyOf(ini, "category") == "99" && keyOf(ini, "installationFile") == "b.7z");
  CHECK(keyOf(ini, "installedFiles/1/a").isNull());   // not a merge: the list is cleared

  // a newer version replaces; in a merge an older one doesn't, and the list stays
  MetaValues newer = v;
  newer.version = "1.5";
  writeInstallMeta(ini, newer);
  CHECK(keyOf(ini, "version") == "1.5");
  {
    QSettings s(ini, QSettings::IniFormat);
    s.setValue("installedFiles/1/a", "x");
  }
  MetaValues olderMerge = v;
  olderMerge.version = "1.2";
  olderMerge.merge   = true;
  olderMerge.newestVersion.clear();
  writeInstallMeta(ini, olderMerge);
  CHECK(keyOf(ini, "version") == "1.5");
  CHECK(keyOf(ini, "newestVersion") == "1.1");
  CHECK(keyOf(ini, "installedFiles/1/a") == "x");
  MetaValues newerMerge = v;
  newerMerge.version = "2.0";
  newerMerge.merge   = true;
  writeInstallMeta(ini, newerMerge);
  CHECK(keyOf(ini, "version") == "2.0");
  // a merge with no version keeps it
  MetaValues noVersionMerge = v;
  noVersionMerge.version.clear();
  noVersionMerge.merge = true;
  writeInstallMeta(ini, noVersionMerge);
  CHECK(keyOf(ini, "version") == "2.0");

  // a new mod with no game or id still gets the keys
  const QString ini2 = g_dir + "/mod2/meta.ini";
  QDir().mkpath(g_dir + "/mod2");
  writeInstallMeta(ini2, MetaValues{});
  {
    QSettings s(ini2, QSettings::IniFormat);
    CHECK(s.contains("gameName") && s.contains("modid") && s.contains("version") &&
          s.contains("newestVersion") && s.contains("category"));
  }
}

void testInstalledNexusCategory()
{
  // Category IDs here are synthetic. A local category, Nexus mod category and
  // Nexus file status are independent even when an archive no longer exists.
  const QString ini = g_dir + "/category.ini";
  MetaValues v;
  v.modID            = 64532;
  v.gameName         = "skyrimse";
  v.repository       = "Nexus";
  v.nexusCategory    = 14;
  v.fileCategoryID   = 3;
  v.installationFile = "interface.zip";
  writeInstallMeta(ini, v);
  CHECK(keyOf(ini, "nexusCategory") == 14);
  CHECK(keyOf(ini, "nexusFileStatus") == 3);
  CHECK(keyOf(ini, "category") == "0");

  QSettings(ini, QSettings::IniFormat).setValue("category", "99,42");
  v.merge         = true;
  v.gameName      = "SkyrimSE";
  v.nexusCategory = -1;
  writeInstallMeta(ini, v);
  CHECK(keyOf(ini, "nexusCategory") == 14);
  v.nexusCategory = 15;
  writeInstallMeta(ini, v);
  CHECK(keyOf(ini, "nexusCategory") == 15);

  v.modID         = 80455;
  v.nexusCategory = 0;
  writeInstallMeta(ini, v);
  CHECK(keyOf(ini, "nexusCategory").isNull());
  v.nexusCategory = 14;
  writeInstallMeta(ini, v);
  CHECK(keyOf(ini, "nexusCategory") == 14);
  v.gameName      = "fallout4";
  v.nexusCategory = 0;
  writeInstallMeta(ini, v);
  CHECK(keyOf(ini, "nexusCategory").isNull());
  v.nexusCategory = 16;
  writeInstallMeta(ini, v);
  CHECK(keyOf(ini, "nexusCategory") == 16);
  v.repository = "Other";
  writeInstallMeta(ini, v);
  CHECK(keyOf(ini, "nexusCategory").isNull());
  CHECK(keyOf(ini, "category") == "99,42");

  // An old merge plan may include a numeric mapping from another repository.
  const QString foreign = g_dir + "/other-source.ini";
  v.categoryID = 17;
  writeInstallMeta(foreign, v);
  CHECK(keyOf(foreign, "nexusCategory").isNull());
  CHECK(keyOf(foreign, "category") == "0");

  // The download was installed before mappings were imported. A reinstall
  // can fill the placeholder, but must leave a user's explicit removal alone.
  const QString again = g_dir + "/reinstall-category.ini";
  v.gameName      = "SkyrimSE";
  v.repository    = "Nexus";
  v.nexusCategory = 42;
  v.categoryID    = 0;
  v.merge         = false;
  writeInstallMeta(again, v);
  CHECK(keyOf(again, "category") == "0" && keyOf(again, "nexusCategory") == 42);
  v.categoryID = 17;
  writeInstallMeta(again, v);
  CHECK(keyOf(again, "category") == "17");
  QSettings(again, QSettings::IniFormat).setValue("category", "-1,");
  v.merge = true;
  writeInstallMeta(again, v);
  CHECK(keyOf(again, "category") == "-1,");
  QSettings(again, QSettings::IniFormat).setValue("category", "48,9");
  writeInstallMeta(again, v);
  CHECK(keyOf(again, "category") == "48,9");
}

void testReplaceHelpers()
{
  CHECK(!existingInOtherCase({"Mod A", "Other"}, "Mod A").has_value());
  CHECK(!existingInOtherCase({"Mod A"}, "nothing").has_value());
  CHECK(!existingInOtherCase({}, "x").has_value());
  CHECK(existingInOtherCase({"Other", "MOD a"}, "Mod A") == QString("MOD a"));

  QStringList taken = {"Mod", "Mod (2)"};
  const auto exists = [&](const QString& n) {
    return taken.contains(n);
  };
  CHECK(freeModName("Mod", exists) == "Mod (3)");
  CHECK(freeModName("Free", exists) == "Free");

  // meta.ini bytes: missing, there, restored, impossible
  const QString f = g_dir + "/bytes/meta.ini";
  CHECK(readFileBytes(f).isEmpty());
  write(f, "abc");
  CHECK(readFileBytes(f) == "abc");
  CHECK(restoreFileBytes(f, "xyz") && readFileBytes(f) == "xyz");
  CHECK(!restoreFileBytes(g_dir + "/nofolder/at/all/meta.ini", "q"));

  // a folder: new, existing (windows would fail the same way), under a file
  CHECK(makeFolderWithRetry(g_dir + "/newfolder", 1));
  CHECK(!makeFolderWithRetry(g_dir + "/newfolder", 1));
  CHECK(!makeFolderWithRetry(f + "/inside/deeper", 1));
  // a folder that is made on the second try: a file of that name goes meanwhile
  write(g_dir + "/later");
  std::thread remover([&] {
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    QFile::remove(g_dir + "/later");
  });
  CHECK(makeFolderWithRetry(g_dir + "/later", 600));
  remover.join();
  CHECK(QDir(g_dir + "/later").exists());

  // put the set-aside mod back over what the install left
  write(g_dir + "/aside/mod/a.txt", "old");
  write(g_dir + "/target/new.txt", "new");
  CHECK(putBack(g_dir + "/aside/mod", g_dir + "/target"));
  CHECK(kit::read(g_dir + "/target/a.txt") == "old" && !QFile::exists(g_dir + "/target/new.txt"));
  // nothing to put back
  CHECK(!putBack(g_dir + "/aside/missing", g_dir + "/target2"));

  // the unfinished install's folder
  write(g_dir + "/unfinished/a.txt");
  CHECK(removeFolder(g_dir + "/unfinished") && !QDir(g_dir + "/unfinished").exists());
  CHECK(removeFolder(g_dir + "/unfinished"));  // already gone: removeRecursively is fine
  // a folder with a file held open without sharing can't go
  write(g_dir + "/held/a.txt");
  HANDLE held = CreateFileW(QDir::toNativeSeparators(g_dir + "/held/a.txt").toStdWString().c_str(),
                            GENERIC_READ, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL,
                            nullptr);
  CHECK(held != INVALID_HANDLE_VALUE);
  CHECK(!removeFolder(g_dir + "/held"));
  CloseHandle(held);
  CHECK(removeFolder(g_dir + "/held"));
}

void testCreatedFiles()
{
  write(g_dir + "/tmpsrc/one", "1");
  write(g_dir + "/tmpsrc/two", "2");
  const QString out = g_dir + "/extract";
  std::vector<std::pair<QString, QString>> created = {
      {"a/b/one.txt", g_dir + "/tmpsrc/one"}, {"two.txt", g_dir + "/tmpsrc/two"}};
  CHECK(copyCreatedFiles(created, out));
  CHECK(kit::read(out + "/a/b/one.txt") == "1" && kit::read(out + "/two.txt") == "2");
  // a file already there is replaced
  write(g_dir + "/tmpsrc/two", "22");
  CHECK(copyCreatedFiles(created, out) && kit::read(out + "/two.txt") == "22");
  // a missing source stops the copy
  created.push_back({"three.txt", g_dir + "/tmpsrc/missing"});
  CHECK(!copyCreatedFiles(created, out));
  CHECK(copyCreatedFiles({}, out));
}

void testTempFiles()
{
  const QString temp = g_dir + "/temp";
  write(temp + "/x/y/a.bin");
  write(temp + "/x/b.bin");
  write(temp + "/x/keep.bin");
  // read-only: its permissions are loosened and it goes
  QFile(temp + "/x/b.bin").setPermissions(QFile::ReadOwner);
  // a file that is not there, and one in a folder that is not there
  std::set<QString> files = {"x/y/a.bin", "x/b.bin", "x/missing.bin", "nodir/none.bin"};
  removeTempFiles(files, temp);
  CHECK(!QFile::exists(temp + "/x/y/a.bin") && !QFile::exists(temp + "/x/b.bin"));
  CHECK(!QDir(temp + "/x/y").exists());          // emptied and removed
  CHECK(QFile::exists(temp + "/x/keep.bin"));    // the folder with a file in it stays

  // a file that can't be deleted (held open without sharing delete) is logged, not fatal
  write(temp + "/z/locked.bin");
  HANDLE h = CreateFileW(QDir::toNativeSeparators(temp + "/z/locked.bin").toStdWString().c_str(),
                         GENERIC_READ, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL,
                         nullptr);
  CHECK(h != INVALID_HANDLE_VALUE);
  removeTempFiles({"z/locked.bin"}, temp);
  CHECK(QFile::exists(temp + "/z/locked.bin"));
  CloseHandle(h);
  removeTempFiles({"z/locked.bin"}, temp);
  CHECK(!QFile::exists(temp + "/z/locked.bin"));

  // a file right in the temporary folder: the folder itself stays even when it is left
  // empty (MO 2161: %TEMP% was removed, and saving then failed, mostly under Wine)
  const QString bare = g_dir + "/bare-temp";
  write(bare + "/script.txt");
  removeTempFiles({"script.txt"}, bare);
  CHECK(!QFile::exists(bare + "/script.txt"));
  CHECK(QDir(bare).exists());
  removeTempFiles({"script.txt"}, bare + "/");
  CHECK(QDir(bare).exists());
}

void testTexts()
{
  CHECK(unsupportedFileMessage("omod").contains("OMOD"));
  CHECK(unsupportedFileMessage("OMOD").contains("OMOD"));
  CHECK(unsupportedFileMessage("exe") ==
        "MO2 can't install .exe files: they aren't an archive it can open.");

  using E = Archive::Error;
  CHECK(archiveErrorString(E::ERROR_NONE) == "no error");
  CHECK(archiveErrorString(E::ERROR_LIBRARY_NOT_FOUND) == "7z.dll not found");
  CHECK(archiveErrorString(E::ERROR_LIBRARY_INVALID) == "7z.dll isn't valid");
  CHECK(archiveErrorString(E::ERROR_ARCHIVE_NOT_FOUND) == "archive not found");
  CHECK(archiveErrorString(E::ERROR_FAILED_TO_OPEN_ARCHIVE) == "failed to open archive");
  CHECK(archiveErrorString(E::ERROR_INVALID_ARCHIVE_FORMAT) == "unsupported archive type");
  CHECK(archiveErrorString(E::ERROR_LIBRARY_ERROR) == "internal library error");
  CHECK(archiveErrorString(E::ERROR_ARCHIVE_INVALID) == "archive invalid");
  CHECK(archiveErrorString(E::ERROR_EXTRACT_CANCELLED) == "cancelled");
  CHECK(archiveErrorString(E::ERROR_OUT_OF_MEMORY) == "not enough memory");
  CHECK(archiveErrorString(static_cast<E>(9999)) == "unknown archive error");

  const QString undone = mergeFailureText(true, "C:/mods/a/b.txt", "C:/slot");
  CHECK(undone.contains("as it was before") && undone.contains("a\\b.txt") &&
        !undone.contains("slot"));
  const QString notUndone = mergeFailureText(false, "C:/mods/a/b.txt", "C:/slot");
  CHECK(notUndone.contains("could not be put back") && notUndone.contains("a\\b.txt") &&
        notUndone.contains("C:\\slot"));
}

void testExtensionsAndWinrar()
{
  const auto base = supportedExtensions({});
  CHECK(base == QStringList({"001", "7z", "fomod", "rar", "zip"}));
  // the plugins' ones are added, case-insensitively and once
  const auto more = supportedExtensions({"omod", "ZIP", "Bsa"});
  CHECK(more == QStringList({"001", "7z", "Bsa", "fomod", "omod", "rar", "zip"}));

  using E = Archive::Error;
  CHECK(!winrarWorthTrying(true, false, E::ERROR_ARCHIVE_INVALID));
  CHECK(!winrarWorthTrying(false, true, E::ERROR_ARCHIVE_INVALID));
  CHECK(winrarWorthTrying(false, false, E::ERROR_FAILED_TO_OPEN_ARCHIVE));
  CHECK(winrarWorthTrying(false, false, E::ERROR_INVALID_ARCHIVE_FORMAT));
  CHECK(winrarWorthTrying(false, false, E::ERROR_ARCHIVE_INVALID));
  CHECK(winrarWorthTrying(false, false, E::ERROR_LIBRARY_ERROR));
  CHECK(!winrarWorthTrying(false, false, E::ERROR_ARCHIVE_NOT_FOUND));
  CHECK(!winrarWorthTrying(false, false, E::ERROR_EXTRACT_CANCELLED));
  CHECK(!winrarWorthTrying(false, false, E::ERROR_NONE));
}

void testPasswordAndInstallers()
{
  using R = MOBase::IPluginInstaller;
  // opens at once: nobody asked
  bool asked = false, cancelled = false, rejected = false;
  int opens = 0, closes = 0;
  CHECK(openWithPasswordRetries(asked, cancelled, rejected, [&] { ++opens; return true; },
                                [&] { ++closes; }));
  CHECK(opens == 1 && closes == 0 && !rejected);
  // fails with no password asked (a damaged archive): no retry
  opens = 0;
  CHECK(!openWithPasswordRetries(asked, cancelled, rejected, [&] { ++opens; return false; },
                                 [&] { ++closes; }));
  CHECK(opens == 1 && closes == 0 && !rejected);
  // a wrong password, then the right one
  opens = 0;
  CHECK(openWithPasswordRetries(
      asked, cancelled, rejected,
      [&] {
        asked = true;
        return ++opens == 3;
      },
      [&] { ++closes; }));
  CHECK(opens == 3 && closes == 2 && rejected && asked);
  // a password that never fits: five tries in all
  asked = rejected = false;
  opens = closes = 0;
  CHECK(!openWithPasswordRetries(asked, cancelled, rejected,
                                 [&] {
                                   asked = true;
                                   ++opens;
                                   return false;
                                 },
                                 [&] { ++closes; }));
  CHECK(opens == 5 && closes == 4 && rejected);
  // cancelled: no retry
  asked = rejected = false;
  cancelled        = true;
  opens = closes = 0;
  CHECK(!openWithPasswordRetries(asked, cancelled, rejected,
                                 [&] {
                                   asked = true;
                                   ++opens;
                                   return false;
                                 },
                                 [&] { ++closes; }));
  CHECK(opens == 1 && closes == 0 && !rejected);

  CHECK(installerStep(R::RESULT_NOTATTEMPTED, false) == InstallerStep::Try);
  CHECK(installerStep(R::RESULT_NOTATTEMPTED, true) == InstallerStep::Try);
  CHECK(installerStep(R::RESULT_MANUALREQUESTED, true) == InstallerStep::Try);
  CHECK(installerStep(R::RESULT_MANUALREQUESTED, false) == InstallerStep::Skip);
  CHECK(installerStep(R::RESULT_SUCCESS, true) == InstallerStep::Stop);
  CHECK(installerStep(R::RESULT_FAILED, false) == InstallerStep::Stop);

  CHECK(afterInstaller(R::RESULT_FAILED) == AfterInstaller::Fail);
  CHECK(afterInstaller(R::RESULT_SUCCESS) == AfterInstaller::Succeed);
  CHECK(afterInstaller(R::RESULT_SUCCESSCANCEL) == AfterInstaller::Succeed);
  CHECK(afterInstaller(R::RESULT_NOTATTEMPTED) == AfterInstaller::Continue);
  CHECK(afterInstaller(R::RESULT_MANUALREQUESTED) == AfterInstaller::Continue);
  CHECK(afterInstaller(R::RESULT_CANCELED) == AfterInstaller::Return);
}

void testExtraction()
{
  CHECK(extractionPercent(0, 100) == 0 && extractionPercent(50, 200) == 25 &&
        extractionPercent(100, 100) == 100 && extractionPercent(300, 100) == 100);
  // a real folder has room; a path with no disk is not full; nothing is room enough
  CHECK(!diskFull(g_dir));
  {
    const QString mod = g_dir + "/longpaths/mod";
    QDir().mkpath(mod + "/textures");
    for (const QString& name : {QStringLiteral("a.dds"), QString(40, 'x') + ".dds"}) {
      QFile f(mod + "/textures/" + name);
      CHECK(f.open(QIODevice::WriteOnly));
    }
    const int longest = QString(mod + "/textures/" + QString(40, 'x') + ".dds").size();
    CHECK(longPaths(mod, longest + 1).count == 0);
    const LongPaths one = longPaths(mod, longest);
    CHECK(one.count == 1 && one.first.endsWith("xxx.dds") && !one.first.contains('/'));
    CHECK(longPaths(mod, 1).count == 2);
    CHECK(longPaths(mod + "/nothing", 1).count == 0);
    windowsAllowsLongPaths();  // whatever this Windows says
  }
  CHECK(diskFull(g_dir, std::numeric_limits<qint64>::max()));

  using E = Archive::Error;
  int asks = 0;
  const auto full = [&]() {
    ++asks;
    return true;
  };
  const auto notFull = [&]() {
    ++asks;
    return false;
  };
  const auto root = []() { return QString("C:/"); };
  // fine
  CHECK(extractVerdict(true, "", false, false, E::ERROR_NONE, full, root).kind ==
        ExtractVerdict::Ok && asks == 0);
  // the password was cancelled: nothing to tell, with an error or a failure
  CHECK(extractVerdict(false, "", true, true, E::ERROR_NONE, full, root).kind ==
        ExtractVerdict::Cancelled);
  CHECK(extractVerdict(true, "CRC error", true, true, E::ERROR_NONE, full, root).kind ==
        ExtractVerdict::Cancelled);
  // a wrong password looks like damage
  auto v = extractVerdict(true, "CRC error", false, true, E::ERROR_NONE, full, root);
  CHECK(v.kind == ExtractVerdict::Error && v.message.startsWith("Wrong password"));
  v = extractVerdict(true, "Data error", false, true, E::ERROR_NONE, full, root);
  CHECK(v.message.startsWith("Wrong password"));
  // the same errors with no password asked are just errors
  v = extractVerdict(true, "CRC error", false, false, E::ERROR_NONE, full, root);
  CHECK(v.kind == ExtractVerdict::Error && v.message == "Extraction failed: CRC error");
  // "cannot ..." on a full disk, and on one with room
  asks = 0;
  v    = extractVerdict(false, "cannot write x", false, false, E::ERROR_NONE, full, root);
  CHECK(v.kind == ExtractVerdict::Error && v.message.contains("the disk is full") &&
        v.message.contains("C:\\") && asks == 1);
  v = extractVerdict(false, "cannot write x", false, false, E::ERROR_NONE, notFull, root);
  CHECK(v.message == "Extraction failed: cannot write x");
  // any other error doesn't ask about the disk
  asks = 0;
  v    = extractVerdict(false, "boom", false, false, E::ERROR_NONE, full, root);
  CHECK(v.message == "Extraction failed: boom" && asks == 0);
  // no message, a failed result: cancelled, a full disk, or the handler's error
  CHECK(extractVerdict(false, "", false, false, E::ERROR_EXTRACT_CANCELLED, full, root).kind ==
        ExtractVerdict::Cancelled);
  v = extractVerdict(false, "", false, false, E::ERROR_OUT_OF_MEMORY, full, root);
  CHECK(v.kind == ExtractVerdict::Error && v.message.contains("the disk is full"));
  v = extractVerdict(false, "", false, false, E::ERROR_OUT_OF_MEMORY, notFull, root);
  CHECK(v.kind == ExtractVerdict::Error &&
        v.message == "Extraction failed: not enough memory");
}

void testTester()
{
  using R = MOBase::IPluginInstaller;
  using T = TesterEvents::Result;
  auto o = testerOutcome(R::RESULT_SUCCESS, "a.7z", "Mod", "FOMOD");
  CHECK(o.result == T::Ok && o.detail == "a.7z -> Mod (FOMOD)");
  o = testerOutcome(R::RESULT_SUCCESSCANCEL, "a.7z", "Mod", "");
  CHECK(o.result == T::Ok && o.detail == "a.7z -> Mod");
  o = testerOutcome(R::RESULT_CANCELED, "a.7z", "Mod", "Simple");
  CHECK(o.result == T::Info && o.detail == "a.7z: cancelled (Simple)");
  o = testerOutcome(R::RESULT_NOTATTEMPTED, "a.7z", "Mod", "");
  CHECK(o.result == T::Failed && o.detail == "a.7z: no installer could handle it");
  o = testerOutcome(R::RESULT_FAILED, "a.7z", "Mod", "");
  CHECK(o.result == T::Failed && o.detail == "a.7z: failed");
  o = testerOutcome(R::RESULT_MANUALREQUESTED, "a.7z", "Mod", "x");
  CHECK(o.result == T::Failed && o.detail == "a.7z: failed (x)");
}
// the values kept beside a merge: a file that names no archive isn't one of them
void testKeptValues()
{
  const QString path = g_dir + "/kept.ini";
  CHECK(!loadMetaValues(path));
  kit::write(path, "[General]\nversion=1.0\n");
  CHECK(!loadMetaValues(path));
  MetaValues values;
  values.installationFile = "mod.zip";
  values.nexusCategory    = 14;
  values.version          = "2.0";
  CHECK(saveMetaValues(path, values));
  const auto read = loadMetaValues(path);
  CHECK(read && read->installationFile == "mod.zip" && read->version == "2.0");
  CHECK(read && read->nexusCategory == 14);
  // A journal from before this field existed must still be readable.
  QSettings(path, QSettings::IniFormat).remove("nexusCategory");
  const auto legacy = loadMetaValues(path);
  CHECK(legacy && legacy->nexusCategory == 0);
}
}  // namespace

int main(int argc, char** argv)
{
  kit::redirect(argc, argv);
  QCoreApplication app(argc, argv);
  g_dir = kit::scratch("installdecisions");

  testReadMeta();
  testGuesses();
  testWriteMeta();
  testInstalledNexusCategory();
  testReplaceHelpers();
  testCreatedFiles();
  testTempFiles();
  testTexts();
  testExtensionsAndWinrar();
  testPasswordAndInstallers();
  testExtraction();
  testTester();
  testKeptValues();
  return kit::finish("installdecisions_test");
}
