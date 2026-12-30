// MO2 Revamped: tests for wabbajackinstaller.cpp (installing a Wabbajack list: files out of zips,
// out of archives inside archives and out of BSAs, patches, the list's own files, the BSAs and
// textures it builds, the zEdit merges, the screen size, cancel, a full drive, failures) with
// .wabbajack files and archives made here, the real archive library, libbsarch and DirectXTex.
// Build and run: coverage.ps1 -Only organizer -OnlyTests wabbajackinstaller_test
// MO2R_WI_ONLY=testZip,testInline runs just those scenarios.
#include "wabbajackinstaller.h"

#include "../fault_seam.h"

#include "testkit.h"
#include "testlog.h"
#include "wabbajack_testkit.h"

#include <DirectXTex.h>

#include <QCoreApplication>
#include <QDir>
#include <QDirIterator>
#include <QElapsedTimer>

#include <atomic>
#include <functional>
#include <stdexcept>

#include <windows.h>

#include <winioctl.h>

namespace wj = Wabbajack;
using namespace wjkit;

namespace
{

QString g_work;

// ---- an install to make -------------------------------------------------------------------

struct Env
{
  QString dir, install, downloads, game, listPath;
  Spec spec;
  wj::InstallPlan plan;
  QStringList texts;
  int lastPermille = 0;

  explicit Env(const char* name)
  {
    dir = QDir(g_work).filePath(QString::fromLatin1(name));
    QDir(dir).removeRecursively();
    install   = dir + "/install";
    downloads = dir + "/downloads";
    game      = dir + "/game";
    listPath  = dir + "/list.wabbajack";
    QDir().mkpath(install);
    QDir().mkpath(downloads);
    QDir().mkpath(game);
    plan.listPath        = listPath;
    plan.installFolder   = install;
    plan.downloadsFolder = downloads;
    plan.gameFolder      = game;
  }

  // an archive of the list that is in the downloads folder
  QString archive(const QByteArray& content, const QString& name, QJsonObject state = {})
  {
    if (state.isEmpty()) {
      state = withType("HttpDownloader, Wabbajack.Lib", {{"Url", "http://example.test/" + name}});
    }
    spec.archives.append(archiveOf(content, name, state));
    const QString path = downloads + "/" + name;
    write(path, content);
    plan.archives.insert(hash64(content), path);
    return path;
  }

  // an archive of the list that isn't in the plan
  void absentArchive(const QByteArray& content, const QString& name)
  {
    spec.archives.append(archiveOf(content, name, withType("HttpDownloader", {{"Url", "http://x.test/" + name}})));
  }

  QString at(const QString& relative) const { return QDir(install).filePath(relative); }
  QByteArray got(const QString& relative) const { return read(at(relative)); }
  bool has(const QString& relative) const { return QFileInfo(at(relative)).isFile(); }

  wj::InstallResult run(const std::function<void(const QString&)>& onText = {},
                        const std::atomic_bool* cancel = nullptr, bool writeList = true)
  {
    if (writeList) {
      spec.write(listPath);
    }
    std::atomic_bool never(false);
    auto result = wj::install(plan, cancel != nullptr ? *cancel : never, [&](const QString& text, int permille) {
      texts.append(text);
      if (qEnvironmentVariableIsSet("MO2R_WI_TRACE")) {
        std::fputs(qPrintable("  > " + text + "\n"), stdout);
      }
      lastPermille = permille;
      if (onText) {
        onText(text);
      }
    });
    static const bool debug = qEnvironmentVariableIsSet("MO2R_WI_DEBUG");
    if (debug) {
      std::fputs(qPrintable(QString("[%1] ok=%2 written=%3 failed=%4 mo=%5 error='%6'\n  %7\n").arg(QFileInfo(dir).fileName()).arg(result.ok).arg(result.written).arg(result.failed).arg(result.modOrganizer).arg(result.error, result.failures.join("\n  "))), stdout);
    }
    return result;
  }
};

QJsonObject textureDirective(const QByteArray& archive, const QStringList& inner, const QString& to,
                             const QJsonObject& state);

bool failedWith(const wj::InstallResult& r, const QString& text)
{
  for (const QString& f : r.failures) {
    if (f.contains(text)) {
      return true;
    }
  }
  return false;
}

QString allFailures(const wj::InstallResult& r)
{
  return r.failures.join(" | ");
}

// ---- zips ---------------------------------------------------------------------------------

void testZip()
{
  Env env("zip");
  const QByteArray a = "the first file", b = "the second file, in a folder", c = "third";
  const QByteArray zip = zipOf({{"a.txt", a}, {"dir/", {}}, {"dir/b.txt", b}, {"Dir/Sub/C.TXT", c}, {"unused.txt", "u"}});
  env.archive(zip, "mods.zip");
  auto& d = env.spec.directives;
  d.append(fromArchive(zip, {"a.txt"}, "mods\\A\\a.txt", a));
  d.append(fromArchive(zip, {"dir\\b.txt"}, "mods\\B\\deep\\er\\b.txt", b));
  d.append(fromArchive(zip, {"dir/b.txt"}, "mods\\B\\again.txt", b));  // the same file twice
  d.append(fromArchive(zip, {"/dir\\sub\\c.txt"}, "mods/C/c.txt", c));
  d.append(fromArchive(zip, {}, "mods\\Whole\\mods.zip", zip));       // the archive file itself
  d.append(fromArchive(zip, {}, "mods\\Whole\\wrong.zip", QByteArray(zip.size(), 'w')));  // the wrong hash
  QDir().mkpath(env.at("mods/Whole/blocked.zip"));
  d.append(fromArchive(zip, {}, "mods\\Whole\\blocked.zip", zip));      // a folder in the way
  d.append(inlineFile("meta", "downloads\\mods.zip.meta", "[General]"));
  env.spec.blob("meta", "[General]");
  d.append(QJsonObject{{"$type", "ArchiveMeta"}, {"Size", 4000}, {"To", "x.meta"}, {"SourceDataID", "meta"}});
  d.append(QJsonObject{{"$type", "PropertyFile"}, {"Size", 4000}, {"To", "banner.png"}, {"SourceDataID", "meta"}});
  d.append(QJsonObject{{"$type", "Strange"}, {"Size", 1000}, {"To", "odd.bin"}});
  d.append(QJsonObject{{"To", "odd2.bin"}});

  const auto r = env.run();
  CHECK(r.ok && !r.cancelled && r.error.isEmpty());
  CHECK(r.failed == 2);
  CHECK(failedWith(r, "mods\\Whole\\wrong.zip: its hash isn't the list's") && failedWith(r, "mods\\Whole\\blocked.zip: it can't be copied"));
  CHECK(!env.has("mods/Whole/wrong.zip"));
  CHECK(r.written == 6);
  CHECK(env.got("mods/A/a.txt") == a);
  CHECK(env.got("mods/B/deep/er/b.txt") == b && env.got("mods/B/again.txt") == b);
  CHECK(env.got("mods/C/c.txt") == c);
  CHECK(env.got("mods/Whole/mods.zip") == zip);
  CHECK(r.unsupported == QStringList({"Unknown (2)"}));
  CHECK(env.lastPermille == 1000);
  CHECK(!env.texts.isEmpty() && env.texts.last() == "Done.");
  CHECK(!wj::isFinishedInstall(env.install));  // two files failed
  CHECK(wj::installListName(env.install) == "Test List");
  CHECK(r.profiles.isEmpty() && r.plugins.isEmpty());
  // the temporary files are gone
  CHECK(!QDir(wj::installStateFolder(env.install) + "/stage").exists());
  CHECK(!QDir(wj::installStateFolder(env.install) + "/inline").exists());

  // run again over what is there: the same
  const auto again = env.run();
  CHECK(again.ok && again.written == 6 && again.failed == 2);
}

void testZipFailures()
{
  Env env("zipfail");
  const QByteArray a = "alpha", b = "beta";
  const QByteArray zip = zipOf({{"a.txt", a}, {"b.txt", b}});
  env.archive(zip, "z.zip");
  const QByteArray lost = "an archive that isn't downloaded";
  env.absentArchive(lost, "lost.zip");
  // an archive of the plan that is gone from disk
  const QByteArray vanished = "gone";
  env.archive(vanished, "vanished.zip");
  QFile::remove(env.downloads + "/vanished.zip");
  const QByteArray empty = "empty file";
  env.archive(empty, "empty.zip");
  write(env.downloads + "/empty.zip", {});

  auto& d = env.spec.directives;
  d.append(fromArchive(zip, {"a.txt"}, "ok\\a.txt", a));
  d.append(fromArchive(zip, {"a.txt"}, "bad\\hash.txt", QByteArray(a.size(), 'w')));
  d.append(fromArchive(zip, {"b.txt"}, "bad\\hash2.txt", "different"));
  d.append(fromArchive(zip, {"nothere.txt"}, "bad\\missing.txt", "x"));
  d.append(fromArchive(zip, {"a.txt"}, "..\\outside.txt", a));
  d.append(fromArchive(zip, {"a.txt"}, "C:\\outside.txt", a));
  d.append(fromArchive(lost, {"a.txt"}, "bad\\lost.txt", "x"));
  d.append(fromArchive(vanished, {"a.txt"}, "bad\\vanished.txt", "x"));
  d.append(fromArchive(empty, {"a.txt"}, "bad\\empty.txt", "x"));
  d.append(QJsonObject{{"$type", "FromArchive"}, {"Hash", 5}, {"To", "bad\\hashnum.txt"}, {"ArchiveHashPath", QJsonArray{b64(zip), "a.txt"}}});
  d.append(QJsonObject{{"$type", "FromArchive"}, {"Size", 5}, {"To", "bad\\arc.txt"}, {"ArchiveHashPath", QJsonArray{"AAAA", "a.txt"}}});
  // an archive whose own hash isn't one, with a directive that names no archive
  env.spec.archives.append(QJsonObject{{"Hash", "AAAA"}, {"Name", "nohash.zip"}, {"State", withType("HttpDownloader", {})}});
  d.append(QJsonObject{{"$type", "FromArchive"}, {"To", "bad\\noarchive.txt"}});

  const auto r = env.run();
  CHECK(r.ok);  // the install itself went on
  CHECK(r.failed == 11);
  CHECK(r.written == 1);
  CHECK(env.got("ok/a.txt") == a);
  CHECK(!env.has("bad/hash.txt"));
  CHECK(failedWith(r, "its hash isn't the list's"));
  CHECK(failedWith(r, "nothere.txt isn't in its archive"));
  CHECK(failedWith(r, "its path leads out of the install folder"));
  CHECK(failedWith(r, "its archive lost.zip isn't there"));
  CHECK(failedWith(r, "its archive vanished.zip isn't there"));
  CHECK(failedWith(r, "its archive empty.zip can't be verified"));
  CHECK(failedWith(r, "a hash that isn't one"));
  CHECK(!wj::isFinishedInstall(env.install));
  CHECK(!QFileInfo::exists(env.install + "/../outside.txt"));
  CHECK(r.failures.size() == 11);
  CHECK(allFailures(r).contains("nohash"));
}

void testNested()
{
  Env env("nested");
  const QByteArray x = "x in the middle", y = "y deep", z = "z in the outer";
  const QByteArray innerZip = zipOf({{"x.txt", x}, {"y.txt", y}, {"stuff/z.txt", "zz"}});
  const QByteArray outerZip = zipOf({{"inner.zip", innerZip}, {"z.txt", z}});
  env.archive(outerZip, "outer.zip");
  auto& d = env.spec.directives;
  d.append(fromArchive(outerZip, {"inner.zip", "x.txt"}, "n\\x.txt", x));
  d.append(fromArchive(outerZip, {"inner.zip", "y.txt"}, "n\\y.txt", y));
  d.append(fromArchive(outerZip, {"inner.zip", "stuff\\z.txt"}, "n\\z2.txt", "zz"));
  d.append(fromArchive(outerZip, {"z.txt"}, "n\\z.txt", z));
  d.append(fromArchive(outerZip, {"inner.zip", "missing.txt"}, "n\\missing.txt", "q"));
  d.append(fromArchive(outerZip, {"nothing.zip", "q.txt"}, "n\\q.txt", "q"));
  d.append(fromArchive(outerZip, {"z.txt", "q.txt"}, "n\\notzip.txt", "q"));
  // six levels
  QByteArray deep = zipOf({{"bottom.txt", "bottom"}});
  QStringList path{"l1.zip"};
  QByteArray level = deep;
  for (int i = 5; i >= 1; --i) {
    level = zipOf({{QString("l%1.zip").arg(i + 1), level}});
  }
  // level now holds l2.zip ... a chain of 5 archives inside outer2
  const QByteArray outer2 = zipOf({{"l1.zip", level}});
  env.archive(outer2, "outer2.zip");
  d.append(fromArchive(outer2, {"l1.zip", "l2.zip", "l3.zip", "l4.zip", "l5.zip", "l6.zip", "bottom.txt"}, "n\\bottom.txt", "bottom"));

  const auto r = env.run();
  CHECK(r.ok);
  CHECK(env.got("n/x.txt") == x && env.got("n/y.txt") == y && env.got("n/z2.txt") == "zz" && env.got("n/z.txt") == z);
  CHECK(failedWith(r, "missing.txt isn't in its archive"));
  CHECK(failedWith(r, "nothing.zip isn't in its archive"));
  CHECK(failedWith(r, "too many others"));
  CHECK(r.written == 4);
  CHECK(r.failed == 4);
}

// files the library can't write: a folder is where they go
void testExtractFails()
{
  Env env("extractfails");
  const QByteArray a = "alpha";
  const QByteArray zip = zipOf({{"a.txt", a}, {"b.txt", a}, {"t.dds", "texture"}});
  env.archive(zip, "odd.zip");
  auto& d = env.spec.directives;
  d.append(fromArchive(zip, {"a.txt"}, "e\\a.txt", a));
  QDir().mkpath(env.at("e/a.txt/inside"));
  QDir().mkpath(env.at("e/b.txt/inside"));
  // the first temporary file of the install is where a folder is
  QDir().mkpath(wj::installStateFolder(env.install) + "/stage/1/inside");
  QJsonObject nohash = fromArchive(zip, {"b.txt"}, "e\\b.txt", a);
  nohash.remove("Hash");
  d.append(nohash);
  d.append(textureDirective(zip, {"t.dds"}, "e\\t.dds", QJsonObject{{"Format", "BC1_UNORM"}, {"Width", 4}, {"Height", 4}}));
  const auto r = env.run();
  CHECK(r.ok);
  CHECK(failedWith(r, "e\\a.txt: it wasn't written"));
  CHECK(failedWith(r, "e\\b.txt: it wasn't written"));
  CHECK(failedWith(r, "e\\t.dds: t.dds couldn't be taken out of its archive"));
}

// ---- the list's own files -----------------------------------------------------------------

void testInline()
{
  Env env("inline");
  auto& d = env.spec.directives;
  const QByteArray plain = "plain file";
  env.spec.blob("id-plain", plain);
  d.append(inlineFile("id-plain", "mods\\P\\plain.txt", plain));
  // no hash given: accepted as it is
  env.spec.blob("id-nohash", "no hash");
  d.append(QJsonObject{{"$type", "InlineFile"}, {"Size", 7}, {"To", "mods\\P\\nohash.txt"}, {"SourceDataID", "id-nohash"}});
  // the wrong hash
  env.spec.blob("ID-WRONG", "wrong");
  d.append(inlineFile("id-wrong", "mods\\P\\wrong.txt", "not wrong"));
  // wrong hash, but a file Wabbajack doesn't check either
  env.spec.blob("id-known", "known");
  d.append(inlineFile("id-known", "profiles\\Default\\modlist.txt", "something else"));
  d.append(inlineFile("id-known", "profiles\\Default\\SkyrimPrefs.ini", "something else"));
  d.append(inlineFile("id-known", "mods\\M\\modlist.txt", "something else"));  // not in a profile: checked
  d.append(inlineFile("id-known", "root\\x\\modlist.txt", "something else"));
  // remapped: the places of this install
  const QByteArray remapped =
      "game={--||GAME_PATH_MAGIC_BACK||--}\n"
      "game2={--||GAME_PATH_MAGIC_DOUBLE_BACK||--}\n"
      "game3={--||GAME_PATH_MAGIC_FORWARD||--}\n"
      "mo2={--||MO2_PATH_MAGIC_BACK||--}|{--||MO2_PATH_MAGIC_FORWARD||--}\n"
      "dl={--||DOWNLOAD_PATH_MAGIC_DOUBLE_BACK||--}\n";
  env.spec.blob("id-remap", remapped);
  d.append(inlineFile("id-remap", "mods\\R\\remapped.ini", "never matches", "RemappedInlineFile"));
  // Mod Organizer's own: kept for the instance, or left out
  env.spec.blob("id-ini", "[General]\ngamePath={--||GAME_PATH_MAGIC_FORWARD||--}\n");
  d.append(inlineFile("id-ini", "ModOrganizer.ini", "x", "RemappedInlineFile"));
  d.append(inlineFile("id-plain", "portable.txt", plain));
  d.append(inlineFile("id-plain", "nxmhandler.ini", plain));
  d.append(inlineFile("id-plain", "helper.exe", plain));
  d.append(inlineFile("id-plain", "some.dll", plain));
  d.append(inlineFile("id-plain", "sub\\helper.exe", plain));  // not the root: a mod's own file
  // MO2 plugins the list adds
  d.append(inlineFile("id-plain", "plugins\\extra\\p.py", plain));
  d.append(inlineFile("id-plain", "plugins\\single.py", plain));
  d.append(inlineFile("id-plain", "plugins", plain));
  // problems
  d.append(inlineFile("id-absent", "bad\\absent.txt", "x"));
  d.append(inlineFile("a/b", "bad\\slash.txt", "x"));
  d.append(inlineFile("a\\b", "bad\\back.txt", "x"));
  d.append(inlineFile("", "bad\\empty.txt", "x"));
  d.append(inlineFile("c:", "bad\\colon.txt", "x"));
  d.append(inlineFile("..", "bad\\dots.txt", "x"));
  d.append(QJsonObject{{"$type", "InlineFile"}, {"Hash", 5}, {"Size", 1}, {"To", "bad\\badhash.txt"}, {"SourceDataID", "id-plain"}});
  d.append(inlineFile("id-plain", "..\\outside.txt", plain));
  // a file can't be written where a folder is
  QDir().mkpath(env.at("bad/isfolder"));
  d.append(inlineFile("id-plain", "bad\\isfolder", plain));

  const auto r = env.run();
  CHECK(r.ok);
  CHECK(env.got("mods/P/plain.txt") == plain);
  CHECK(env.got("mods/P/nohash.txt") == "no hash");
  CHECK(!env.has("mods/P/wrong.txt"));
  CHECK(env.got("profiles/Default/modlist.txt") == "known" && env.got("profiles/Default/SkyrimPrefs.ini") == "known");
  CHECK(env.got("sub/helper.exe") == plain);
  const QString game = QDir::toNativeSeparators(env.game), mo2 = QDir::toNativeSeparators(env.install);
  const QString dl   = QDir::toNativeSeparators(env.downloads);
  QString dlDouble   = dl;
  dlDouble.replace('\\', "\\\\");
  QString gameDouble = game;
  gameDouble.replace('\\', "\\\\");
  const QString expected = "game=" + game + "\ngame2=" + gameDouble + "\ngame3=" + QDir::fromNativeSeparators(game) + "\nmo2=" + mo2 + "|" +
                           QDir::fromNativeSeparators(mo2) + "\ndl=" + dlDouble + "\n";
  CHECK(env.got("mods/R/remapped.ini") == expected.toUtf8());
  CHECK(QString::fromUtf8(r.modOrganizerIni).contains("gamePath=" + QDir::fromNativeSeparators(game)));
  CHECK(!env.has("ModOrganizer.ini") && !env.has("portable.txt") && !env.has("helper.exe") && !env.has("some.dll"));
  CHECK(r.modOrganizer == 4);
  CHECK(r.plugins == QStringList({"extra", "single.py"}));
  CHECK(QFileInfo(wj::installStateFolder(env.install) + "/plugins/extra/p.py").isFile());
  CHECK(failedWith(r, "mods\\P\\wrong.txt: its hash isn't the list's"));
  CHECK(failedWith(r, "mods\\M\\modlist.txt: its hash"));
  CHECK(failedWith(r, "root\\x\\modlist.txt: its hash"));
  CHECK(failedWith(r, "bad\\absent.txt: the list doesn't carry it"));
  CHECK(failedWith(r, "bad\\slash.txt: the list doesn't carry it"));
  CHECK(failedWith(r, "bad\\back.txt: the list doesn't carry it"));
  CHECK(failedWith(r, "bad\\empty.txt: the list doesn't carry it"));
  CHECK(failedWith(r, "bad\\colon.txt: the list doesn't carry it"));
  CHECK(failedWith(r, "bad\\dots.txt: the list doesn't carry it"));
  CHECK(failedWith(r, "bad\\badhash.txt: the list gives it a hash that isn't one"));
  CHECK(failedWith(r, "..\\outside.txt: its path leads out"));
  CHECK(failedWith(r, "bad\\isfolder: it can't be written"));
}

// a file the list carries that is over 2 GB isn't read: a sparse file of that size (no
// room on the disk) takes its place once the list is unpacked
// the drive fills up while the list's own files are taken out of it: said, and no file
// of the list reaches the install
void testInlineDiskFull()
{
  Env env("inline-full");
  env.spec.blob("id-plain", "plain file");
  env.spec.directives.append(inlineFile("id-plain", "mods\\P\\plain.txt", "plain file"));
  wj::InstallResult r;
  {
    faultseam::FailWrites full(L"archive.dll", L"\\inline\\");
    r = env.run();
    CHECK(full.failed() > 0);
  }
  CHECK(!r.ok && r.error.contains("can't be taken out of it"));
  CHECK(!env.has("mods/P/plain.txt"));
}

void testInlineTooLarge()
{
  Env env("inline-large");
  env.spec.blob("id-large", "x");
  env.spec.directives.append(inlineFile("id-large", "mods\\L\\large.bin", "x"));
  bool replaced      = false;
  const QString copy = wj::installStateFolder(env.install) + "/inline/id-large";
  const auto r       = env.run([&](const QString& text) {
    if (replaced || !text.startsWith("Writing the list's own")) {
      return;
    }
    HANDLE h = ::CreateFileW(QDir::toNativeSeparators(copy).toStdWString().c_str(),
                             GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                             FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
      return;
    }
    DWORD returned = 0;
    const BOOL sparse =
        ::DeviceIoControl(h, FSCTL_SET_SPARSE, nullptr, 0, nullptr, 0, &returned, nullptr);
    LARGE_INTEGER size;
    size.QuadPart = (qint64(2) << 30) + 1;
    replaced      = sparse && ::SetFilePointerEx(h, size, nullptr, FILE_BEGIN) &&
               ::SetEndOfFile(h);
    ::CloseHandle(h);
  });
  CHECK(replaced);
  CHECK(failedWith(r, "mods\\L\\large.bin: the list's own copy is too large"));
  CHECK(!env.has("mods/L/large.bin"));
}

// ---- patches ------------------------------------------------------------------------------

void testPatched()
{
  Env env("patched");
  const QByteArray base(2000, 'b'), target = base.left(1000) + "changed in the middle" + base.mid(1000);
  const QByteArray zip = zipOf({{"base.bin", base}, {"other.bin", "other"}});
  env.archive(zip, "base.zip");
  // a whole file of the game, patched
  const QByteArray gameFile = "the game's own file, a long one with enough in it to be copied by the patch";
  const QByteArray gameTarget = gameFile.left(20) + "PATCHED" + gameFile.mid(20);
  env.archive(gameFile, "Game.esm", withType("GameFileSourceDownloader", {{"Game", "SkyrimSpecialEdition"}, {"GameFile", "Data\\Game.esm"}}));

  auto patched = [&](const QByteArray& archive, const QStringList& inner, const QString& to, const QByteArray& content,
                     const QString& patchId, const char* type = "PatchedFromArchive, Wabbajack.Lib") {
    QJsonObject o = fromArchive(archive, inner, to, content, type);
    o.insert("PatchID", patchId);
    return o;
  };
  auto& d = env.spec.directives;
  env.spec.blob("patch-1", octoDelta(base, target));
  d.append(patched(zip, {"base.bin"}, "p\\one.bin", target, "patch-1"));
  d.append(patched(zip, {"base.bin"}, "p\\two.bin", target, "PATCH-1"));
  env.spec.blob("patch-game", octoDelta(gameFile, gameTarget));
  d.append(patched(gameFile, {}, "p\\game.esm", gameTarget, "patch-game"));
  // the wrong hash after patching
  d.append(patched(zip, {"base.bin"}, "p\\wronghash.bin", QByteArray(target.size(), 't'), "patch-1"));
  // no hash: only that it was written
  QJsonObject nohash = patched(zip, {"base.bin"}, "p\\nohash.bin", target, "patch-1");
  nohash.remove("Hash");
  d.append(nohash);
  // no patch carried, a patch that isn't one, an id that is no id
  d.append(patched(zip, {"base.bin"}, "p\\nopatch.bin", target, "patch-absent"));
  env.spec.blob("patch-junk", "this is not a patch at all");
  d.append(patched(zip, {"base.bin"}, "p\\junk.bin", target, "patch-junk"));
  d.append(patched(zip, {"base.bin"}, "p\\badid.bin", target, "a/b"));
  d.append(patched(gameFile, {}, "p\\badid2.bin", target, ""));
  d.append(patched(zip, {"other.bin"}, "..\\p.bin", target, "patch-1"));

  const auto r = env.run();
  CHECK(r.ok);
  CHECK(env.got("p/one.bin") == target && env.got("p/two.bin") == target);
  CHECK(env.got("p/game.esm") == gameTarget);
  CHECK(read(env.downloads + "/Game.esm") == gameFile);  // the game's file stays as it is
  CHECK(!env.has("p/wronghash.bin") && failedWith(r, "p\\wronghash.bin: its hash isn't the list's"));
  CHECK(env.got("p/nohash.bin") == target);
  CHECK(failedWith(r, "p\\nopatch.bin"));
  CHECK(failedWith(r, "p\\junk.bin"));
  CHECK(failedWith(r, "p\\badid.bin: the list's patch isn't in it"));
  CHECK(failedWith(r, "p\\badid2.bin: the list's patch isn't in it"));
  CHECK(failedWith(r, "..\\p.bin: its path leads out"));
  CHECK(r.written == 4);
  CHECK(r.failed == 6);
}

// ---- the state files and helpers ----------------------------------------------------------

void testState()
{
  const QString dir = QDir(g_work).filePath("state");
  QDir(dir).removeRecursively();
  QDir().mkpath(dir);
  CHECK(!wj::isFinishedInstall(dir));
  CHECK(wj::installListName(dir).isEmpty());
  const QString state = wj::installStateFolder(dir);
  write(state + "/finished", "x");
  CHECK(wj::isFinishedInstall(dir));
  write(state + "/list", "  A List\r\n");
  CHECK(wj::installListName(dir) == "A List");
  write(state + "/list", QByteArray(5000, 'x'));
  CHECK(wj::installListName(dir).isEmpty());

  CHECK(wj::byHandFolders(dir).isEmpty());
  for (const char* name : {"__Files Requiring Manual Install", "Game Folder Files", "manual game files", "mods", "profiles", "_single", "A__b"}) {
    QDir().mkpath(dir + "/" + name);
  }
  write(dir + "/__file.txt", "not a folder");
  CHECK(wj::byHandFolders(dir) == QStringList({"Game Folder Files", "__Files Requiring Manual Install", "manual game files"}));
  CHECK(wj::byHandFolders(dir + "/missing").isEmpty());
}

// ---- textures -----------------------------------------------------------------------------

// a DDS file of the format, size and number of mipmaps; the pixels are a pattern
QByteArray ddsOf(DXGI_FORMAT format, int width, int height, int mips = 1, int arraySize = 1,
                 bool cube = false, int depth = 1)
{
  using namespace DirectX;
  ScratchImage image;
  const DXGI_FORMAT plain = (format == DXGI_FORMAT_BC6H_UF16 || format == DXGI_FORMAT_BC6H_SF16)
                                ? DXGI_FORMAT_R16G16B16A16_FLOAT
                                : DXGI_FORMAT_R8G8B8A8_UNORM;
  if (depth > 1) {
    image.Initialize3D(plain, width, height, depth, 1);
  } else if (cube || arraySize > 1) {
    TexMetadata meta;
    meta.width     = width;
    meta.height    = height;
    meta.depth     = 1;
    meta.arraySize = cube ? 6 : arraySize;
    meta.mipLevels = 1;
    meta.format    = plain;
    meta.dimension = TEX_DIMENSION_TEXTURE2D;
    meta.miscFlags = cube ? TEX_MISC_TEXTURECUBE : 0;
    image.Initialize(meta);
  } else {
    image.Initialize2D(plain, width, height, 1, 1);
  }
  for (size_t i = 0; i < image.GetImageCount(); ++i) {
    const Image& img = image.GetImages()[i];
    for (size_t y = 0; y < img.height; ++y) {
      uint8_t* row = img.pixels + y * img.rowPitch;
      for (size_t x = 0; x < img.rowPitch; ++x) {
        row[x] = uint8_t(x * 7 + y * 13 + i * 3);
      }
      if (plain == DXGI_FORMAT_R16G16B16A16_FLOAT) {
        // half floats of a small range, not NaNs
        for (size_t x = 0; x + 1 < img.rowPitch; x += 2) {
          row[x]     = 0;
          row[x + 1] = uint8_t(0x30 + (x / 2 + y) % 8);
        }
      }
    }
  }
  ScratchImage current = std::move(image);
  if (mips > 1) {
    ScratchImage mipped;
    if (FAILED(GenerateMipMaps(current.GetImages(), current.GetImageCount(), current.GetMetadata(),
                               TEX_FILTER_DEFAULT | TEX_FILTER_FORCE_NON_WIC, size_t(mips), mipped))) {
      return {};
    }
    current = std::move(mipped);
  }
  if (format != plain) {
    ScratchImage converted;
    const HRESULT hr =
        IsCompressed(format)
            ? Compress(current.GetImages(), current.GetImageCount(), current.GetMetadata(), format,
                       TEX_COMPRESS_DEFAULT, TEX_THRESHOLD_DEFAULT, converted)
            : Convert(current.GetImages(), current.GetImageCount(), current.GetMetadata(), format,
                      TEX_FILTER_DEFAULT, TEX_THRESHOLD_DEFAULT, converted);
    if (FAILED(hr)) {
      return {};
    }
    current = std::move(converted);
  }
  Blob blob;
  if (FAILED(SaveToDDSMemory(current.GetImages(), current.GetImageCount(), current.GetMetadata(),
                             DDS_FLAGS_NONE, blob))) {
    return {};
  }
  return QByteArray(reinterpret_cast<const char*>(blob.GetBufferPointer()), qsizetype(blob.GetBufferSize()));
}

struct DdsMeta
{
  bool ok = false;
  size_t width = 0, height = 0, mips = 0;
  DXGI_FORMAT format = DXGI_FORMAT_UNKNOWN;
};

DdsMeta ddsMetaOf(const QString& path)
{
  DirectX::TexMetadata meta;
  DdsMeta r;
  r.ok = SUCCEEDED(DirectX::GetMetadataFromDDSFile(path.toStdWString().c_str(), DirectX::DDS_FLAGS_NONE, meta));
  if (r.ok) {
    r.width  = meta.width;
    r.height = meta.height;
    r.mips   = meta.mipLevels;
    r.format = meta.format;
  }
  return r;
}

QJsonObject textureDirective(const QByteArray& archive, const QStringList& inner, const QString& to,
                             const QJsonObject& state)
{
  QJsonObject o = fromArchive(archive, inner, to, "whatever", "TransformedTexture, Wabbajack.Lib");
  o.insert("ImageState", state);
  o.remove("Hash");
  return o;
}

void testTextures()
{
  Env env("textures");
  const QByteArray rgba = ddsOf(DXGI_FORMAT_R8G8B8A8_UNORM, 16, 16, 5);
  const QByteArray bc1  = ddsOf(DXGI_FORMAT_BC1_UNORM, 16, 16, 1);
  const QByteArray bc1s = ddsOf(DXGI_FORMAT_BC1_UNORM_SRGB, 16, 16, 1);
  const QByteArray bc6  = ddsOf(DXGI_FORMAT_BC6H_UF16, 16, 16, 1);
  const QByteArray cube = ddsOf(DXGI_FORMAT_R8G8B8A8_UNORM, 8, 8, 1, 1, true);
  const QByteArray arr  = ddsOf(DXGI_FORMAT_R8G8B8A8_UNORM, 8, 8, 1, 2);
  const QByteArray vol  = ddsOf(DXGI_FORMAT_R8G8B8A8_UNORM, 8, 8, 1, 1, false, 4);
  CHECK(!rgba.isEmpty() && !bc1.isEmpty() && !bc1s.isEmpty() && !bc6.isEmpty() && !cube.isEmpty() && !arr.isEmpty() && !vol.isEmpty());
  const QByteArray zip = zipOf({{"t/rgba.dds", rgba}, {"t/bc1.dds", bc1}, {"t/bc1s.dds", bc1s}, {"t/bc6.dds", bc6},
                                {"t/cube.dds", cube}, {"t/array.dds", arr}, {"t/vol.dds", vol}, {"t/junk.dds", "not a texture"}});
  env.archive(zip, "tex.zip");
  // a texture that is a file of the game
  env.archive(bc1, "game.dds");
  auto& d = env.spec.directives;
  auto st = [](const QJsonValue& format, int w, int h, int mips) {
    return QJsonObject{{"Format", format}, {"Width", w}, {"Height", h}, {"MipLevels", mips}};
  };
  d.append(textureDirective(zip, {"t\\rgba.dds"}, "tex\\bc7.dds", st("BC7_UNORM", 8, 8, 0)));
  d.append(textureDirective(zip, {"t\\bc1.dds"}, "tex\\srgb.dds", st("DXGI_FORMAT_bc1_unorm_srgb", 32, 32, 2)));
  d.append(textureDirective(zip, {"t\\bc1s.dds"}, "tex\\plain.dds", st(28, 16, 16, 3)));
  d.append(textureDirective(zip, {"t\\rgba.dds"}, "tex\\bgra.dds", st("B8G8R8A8_UNORM", 16, 16, 1)));
  d.append(textureDirective(zip, {"t\\rgba.dds"}, "tex\\same.dds", st("R8G8B8A8_UNORM", 16, 16, 100)));
  d.append(textureDirective(zip, {"t\\bc6.dds"}, "tex\\hdr.dds", st("BC6H_UF16", 8, 8, 2)));
  d.append(textureDirective(zip, {"t\\rgba.dds"}, "tex\\tohdr.dds", st("BC6H_UF16", 8, 8, 1)));
  d.append(textureDirective(zip, {"t\\bc6.dds"}, "tex\\fromhdr.dds", st("BC7_UNORM", 8, 8, 1)));
  // a texture the same file in the game's folder
  {
    QJsonObject o = fromArchive(bc1, {}, "tex\\whole.dds", "x", "TransformedTexture");
    o.insert("ImageState", st("BC1_UNORM", 8, 8, 1));
    d.append(o);
  }
  // problems
  d.append(textureDirective(zip, {"t\\rgba.dds"}, "bad\\unknown.dds", st("NOT_A_FORMAT", 8, 8, 1)));
  d.append(textureDirective(zip, {"t\\rgba.dds"}, "bad\\noformat.dds", QJsonObject{{"Width", 8}, {"Height", 8}}));
  d.append(textureDirective(zip, {"t\\rgba.dds"}, "bad\\zerosize.dds", st("BC1_UNORM", 0, 8, 1)));
  d.append(textureDirective(zip, {"t\\rgba.dds"}, "bad\\hugesize.dds", st("BC1_UNORM", 8, 20000, 1)));
  d.append(textureDirective(zip, {"t\\junk.dds"}, "bad\\junk.dds", st("BC1_UNORM", 8, 8, 1)));
  d.append(textureDirective(zip, {"t\\cube.dds"}, "bad\\cube.dds", st("BC1_UNORM", 8, 8, 1)));
  d.append(textureDirective(zip, {"t\\array.dds"}, "bad\\array.dds", st("BC1_UNORM", 8, 8, 1)));
  d.append(textureDirective(zip, {"t\\vol.dds"}, "bad\\vol.dds", st("BC1_UNORM", 8, 8, 1)));
  d.append(textureDirective(zip, {"t\\rgba.dds"}, "bad\\nostate.dds", QJsonObject{}));
  QDir().mkpath(env.at("bad/isfolder.dds"));
  d.append(textureDirective(zip, {"t\\rgba.dds"}, "bad\\isfolder.dds", st("BC1_UNORM", 8, 8, 1)));
  // formats DirectXTex can't make
  d.append(textureDirective(zip, {"t\\rgba.dds"}, "bad\\typeless1.dds", st("BC1_TYPELESS", 8, 8, 1)));
  d.append(textureDirective(zip, {"t\\rgba.dds"}, "bad\\typeless2.dds", st("R8G8B8A8_TYPELESS", 8, 8, 1)));
  // BC6H to the same format, and a tiny size
  d.append(textureDirective(zip, {"t\\bc6.dds"}, "tex\\tiny.dds", st("BC6H_UF16", 1, 1, 0)));

  const auto r = env.run();
  CHECK(r.ok);
  auto meta = [&](const char* name) { return ddsMetaOf(env.at(name)); };
  DdsMeta m = meta("tex/bc7.dds");
  CHECK(m.ok && m.width == 8 && m.height == 8 && m.mips == 4 && m.format == DXGI_FORMAT_BC7_UNORM);
  m = meta("tex/srgb.dds");
  CHECK(m.ok && m.width == 32 && m.height == 32 && m.mips == 2 && m.format == DXGI_FORMAT_BC1_UNORM_SRGB);
  m = meta("tex/plain.dds");
  CHECK(m.ok && m.mips == 3 && m.format == DXGI_FORMAT_R8G8B8A8_UNORM);
  m = meta("tex/bgra.dds");
  CHECK(m.ok && m.mips == 1 && m.format == DXGI_FORMAT_B8G8R8A8_UNORM);
  m = meta("tex/same.dds");
  CHECK(m.ok && m.mips == 5 && m.format == DXGI_FORMAT_R8G8B8A8_UNORM);
  m = meta("tex/hdr.dds");
  CHECK(m.ok && m.mips == 2 && m.format == DXGI_FORMAT_BC6H_UF16);
  m = meta("tex/tiny.dds");
  CHECK(m.ok && m.width == 1 && m.mips == 1);
  CHECK(meta("tex/whole.dds").ok);
  CHECK(failedWith(r, "bad\\unknown.dds: the texture's format isn't known"));
  CHECK(failedWith(r, "bad\\noformat.dds: the texture's format isn't known"));
  CHECK(failedWith(r, "bad\\zerosize.dds: the texture's size isn't possible"));
  CHECK(failedWith(r, "bad\\hugesize.dds: the texture's size isn't possible"));
  CHECK(failedWith(r, "bad\\junk.dds: the texture can't be read"));
  CHECK(failedWith(r, "bad\\cube.dds: the texture's shape isn't supported"));
  CHECK(failedWith(r, "bad\\array.dds: the texture's shape isn't supported"));
  CHECK(failedWith(r, "bad\\vol.dds: the texture's shape isn't supported"));
  CHECK(failedWith(r, "bad\\nostate.dds: the texture's format isn't known"));
  CHECK(failedWith(r, "bad\\isfolder.dds: the texture can't be written"));
  bool noted = false;
  for (const QString& n : r.notes) {
    noted = noted || n.contains("textures resized");
  }
  CHECK(noted);
}

// ---- BSAs ---------------------------------------------------------------------------------

QJsonObject bsaDirective(const QString& to, const QString& id, const QJsonObject& state, const QJsonArray& files)
{
  return {{"$type", "CreateBSA, Wabbajack.Lib"}, {"Size", 0}, {"To", to}, {"TempID", id}, {"State", state}, {"FileStates", files}};
}

QJsonObject fileState(const QString& path, const QJsonObject& extra = {})
{
  QJsonObject o = extra;
  o.insert("Path", path);
  return o;
}

QByteArray firstBytes(const QString& path, int n = 4)
{
  QFile f(path);
  return f.open(QIODevice::ReadOnly) ? f.read(n) : QByteArray();
}

void testBsaBuild()
{
  Env env("bsabuild");
  auto& d = env.spec.directives;
  const QByteArray dds = ddsOf(DXGI_FORMAT_BC1_UNORM, 16, 16, 3);
  const QByteArray mesh(3000, 'm');
  // the files the BSAs hold, where the list gathers them
  auto gather = [&](const QString& id, const QString& path, const QByteArray& data) {
    const QString key = "blob-" + QString::number(env.spec.blobs.size());
    env.spec.blob(key, data);
    d.append(inlineFile(key, "TEMP_BSA_FILES\\" + id + "\\" + path, data));
  };
  for (const char* id : {"sse", "tes4", "fo3", "ba2", "ba2dx", "ba2dx2", "sf", "sfdx", "tes3", "flip"}) {
    gather(id, "meshes\\a.nif", mesh);
    gather(id, "sounds\\b.wav", QByteArray(500, 'w'));
  }
  for (const char* id : {"ba2dx", "ba2dx2", "sfdx"}) {
    gather(id, "textures\\t.dds", dds);
  }
  const QJsonArray two = {fileState("meshes\\a.nif"), fileState("sounds\\b.wav")};
  const QJsonArray ba2files = {fileState("meshes\\a.nif"), fileState("sounds\\b.wav", {{"Compressed", false}})};
  const QJsonArray texfiles = {fileState("textures\\t.dds")};
  d.append(bsaDirective("mods\\B\\sse.bsa", "sse", QJsonObject{{"$type", "BSAState, Wabbajack.Lib"}, {"Version", 105}, {"ArchiveFlags", 7}, {"FileFlags", 3}}, two));
  d.append(bsaDirective("mods\\B\\tes4.bsa", "tes4", QJsonObject{{"$type", "BSAState, Wabbajack.Lib"}, {"Version", 103}, {"ArchiveFlags", 3}, {"FileFlags", 1}}, two));
  d.append(bsaDirective("mods\\B\\fo3.bsa", "fo3", QJsonObject{{"$type", "BSAState, Wabbajack.Lib"}, {"Version", 104}, {"ArchiveFlags", 7}}, two));
  d.append(bsaDirective("mods\\B\\flip.bsa", "flip", QJsonObject{{"$type", "BSAState, Wabbajack.Lib"}, {"Version", 105}, {"ArchiveFlags", 7}},
                        QJsonArray{fileState("meshes\\a.nif"), fileState("sounds\\b.wav", {{"FlipCompression", true}})}));
  d.append(bsaDirective("mods\\B\\ba2.ba2", "ba2", QJsonObject{{"$type", "BA2State, Wabbajack.Lib"}, {"Version", 1}, {"Type", "GNRL"}}, ba2files));
  d.append(bsaDirective("mods\\B\\ba2dx.ba2", "ba2dx", QJsonObject{{"$type", "BA2State, Wabbajack.Lib"}, {"Version", 1}, {"Type", "DX10"}}, texfiles));
  d.append(bsaDirective("mods\\B\\ba2dx2.ba2", "ba2dx2", QJsonObject{{"$type", "BA2State, Wabbajack.Lib"}, {"Version", 1}, {"Type", 1}}, texfiles));
  d.append(bsaDirective("mods\\B\\sf.ba2", "sf", QJsonObject{{"$type", "BA2State, Wabbajack.Lib"}, {"Version", 2}, {"Type", 0}}, two));
  d.append(bsaDirective("mods\\B\\sfdx.ba2", "sfdx", QJsonObject{{"$type", "BA2State, Wabbajack.Lib"}, {"Version", 3}, {"Type", "DX10"}}, texfiles));
  d.append(bsaDirective("mods\\B\\tes3.bsa", "tes3", QJsonObject{{"$type", "TES3State, Wabbajack.Lib"}}, two));
  // problems
  d.append(bsaDirective("mods\\B\\unknown.bsa", "sse", QJsonObject{{"$type", "WeirdState, Wabbajack.Lib"}}, two));
  d.append(bsaDirective("mods\\B\\nostate.bsa", "sse", QJsonObject{}, two));
  d.append(bsaDirective("mods\\B\\missing.bsa", "sse", QJsonObject{{"$type", "BSAState"}, {"Version", 105}},
                        QJsonArray{fileState("meshes\\absent.nif")}));
  d.append(bsaDirective("mods\\B\\outside.bsa", "sse", QJsonObject{{"$type", "BSAState"}, {"Version", 105}},
                        QJsonArray{fileState("..\\..\\..\\escape.nif")}));
  d.append(bsaDirective("..\\leave.bsa", "sse", QJsonObject{{"$type", "BSAState"}, {"Version", 105}}, two));
  d.append(bsaDirective("mods\\B\\badid.bsa", "..\\..\\..\\up", QJsonObject{{"$type", "BSAState"}, {"Version", 105}}, two));
  QJsonObject badHash = bsaDirective("mods\\B\\badhash.bsa", "sse", QJsonObject{{"$type", "BSAState"}, {"Version", 105}}, two);
  badHash.insert("Hash", 5);
  d.append(badHash);
  d.append(bsaDirective("portable.exe", "sse", QJsonObject{{"$type", "BSAState"}, {"Version", 105}}, two));
  const auto r = env.run();
  CHECK(r.ok);
  for (const char* name : {"sse.bsa", "tes4.bsa", "fo3.bsa", "flip.bsa"}) {
    CHECK(firstBytes(env.at(QString("mods/B/") + name)) == QByteArray("BSA\0", 4));
  }
  for (const char* name : {"ba2.ba2", "ba2dx.ba2", "ba2dx2.ba2", "sf.ba2", "sfdx.ba2"}) {
    CHECK(firstBytes(env.at(QString("mods/B/") + name)) == "BTDX");
  }
  CHECK(QFileInfo(env.at("mods/B/tes3.bsa")).size() > 100);
  CHECK(failedWith(r, "mods\\B\\unknown.bsa: the archive's kind"));
  CHECK(failedWith(r, "mods\\B\\nostate.bsa: the archive's kind"));
  CHECK(failedWith(r, "mods\\B\\missing.bsa: a file that goes into it wasn't installed"));
  CHECK(failedWith(r, "mods\\B\\outside.bsa: a file that goes into it wasn't installed"));
  CHECK(failedWith(r, "..\\leave.bsa: its path leads out"));
  CHECK(failedWith(r, "mods\\B\\badid.bsa: its path leads out"));
  CHECK(failedWith(r, "mods\\B\\badhash.bsa: the list gives it a hash that isn't one"));
  CHECK(!env.has("portable.exe"));
  bool noted = false;
  for (const QString& n : r.notes) {
    noted = noted || n.contains("BSA archives built");
  }
  CHECK(noted);
  // failures keep the gathered files for the next try
  CHECK(QDir(env.at("TEMP_BSA_FILES")).exists());
}

// every kind of BSA and BA2 as a source of files
void testBsaSource()
{
  // the archives first: built by an install of their own
  Env build("bsasource-build");
  auto& bd = build.spec.directives;
  const QByteArray inner = zipOf({{"x.txt", "x in a zip in a bsa"}});
  const QByteArray one(2500, '1'), two(1500, '2'), three = "three";
  auto gather = [&](const QString& id, const QString& path, const QByteArray& data) {
    const QString key = "b-" + QString::number(build.spec.blobs.size());
    build.spec.blob(key, data);
    bd.append(inlineFile(key, "TEMP_BSA_FILES\\" + id + "\\" + path, data));
  };
  for (const char* id : {"bsa", "ba2"}) {
    gather(id, "meshes\\one.nif", one);
    gather(id, "scripts\\two.pex", two);
    gather(id, "misc\\inner.zip", inner);
    gather(id, "misc\\three.txt", three);
  }
  const QJsonArray files = {fileState("meshes\\one.nif"), fileState("scripts\\two.pex"), fileState("misc\\inner.zip"), fileState("misc\\three.txt")};
  bd.append(bsaDirective("Out\\Test.bsa", "bsa", QJsonObject{{"$type", "BSAState"}, {"Version", 105}, {"ArchiveFlags", 3}}, files));
  bd.append(bsaDirective("Out\\Test.ba2", "ba2", QJsonObject{{"$type", "BA2State"}, {"Version", 1}, {"Type", "GNRL"}}, files));
  const auto built = build.run();
  CHECK(built.ok && built.failed == 0);
  const QByteArray bsa = build.got("Out/Test.bsa"), ba2 = build.got("Out/Test.ba2");
  CHECK(!bsa.isEmpty() && !ba2.isEmpty());

  for (int kind = 0; kind < 2; ++kind) {
    Env env(kind == 0 ? "bsasource-bsa" : "bsasource-ba2");
    const QByteArray& archive = kind == 0 ? bsa : ba2;
    const QString name        = kind == 0 ? "Test.bsa" : "Test.ba2";
    env.archive(archive, name);
    auto& d = env.spec.directives;
    // two directives from one file: the second is a copy of the first
    d.append(fromArchive(archive, {"meshes\\one.nif"}, "m\\one.nif", one));
    d.append(fromArchive(archive, {"meshes/ONE.nif"}, "m\\one-copy.nif", one));
    d.append(fromArchive(archive, {"meshes\\one.nif"}, "m\\one-nohash.nif", one));
    d.append(fromArchive(archive, {"scripts\\two.pex"}, "m\\two.pex", QByteArray(two.size(), 'w')));
    d.append(fromArchive(archive, {"scripts\\two.pex"}, "m\\two-copy.pex", QByteArray(two.size(), 'x')));
    d.append(fromArchive(archive, {"misc\\three.txt"}, "m\\three.txt", three));
    // a copy that can't be made (a folder is in the way) and a first one that can't be written
    QDir().mkpath(env.at("m/blocked.txt"));
    d.append(fromArchive(archive, {"misc\\three.txt"}, "m\\blocked.txt", three));
    // a zip inside, a patch and a texture from a leaf
    d.append(fromArchive(archive, {"misc\\inner.zip", "x.txt"}, "m\\x.txt", "x in a zip in a bsa"));
    const QByteArray patched = three + " patched";
    env.spec.blob("pp", octoDelta(three, patched));
    QJsonObject p = fromArchive(archive, {"misc\\three.txt"}, "m\\patched.txt", patched, "PatchedFromArchive");
    p.insert("PatchID", "pp");
    d.append(p);
    d.append(textureDirective(archive, {"misc\\three.txt"}, "m\\tex.dds", QJsonObject{{"Format", "BC1_UNORM"}, {"Width", 4}, {"Height", 4}}));
    d.append(fromArchive(archive, {"misc\\inner.zip", "none.txt"}, "m\\none.txt", "x"));
    // the whole archive
    d.append(fromArchive(archive, {}, "m\\whole" + name.right(4), archive));
    const auto r = env.run();
    CHECK(r.ok);
    CHECK(env.got("m/one.nif") == one && env.got("m/one-copy.nif") == one && env.got("m/one-nohash.nif") == one);
    CHECK(!env.has("m/two.pex") && !env.has("m/two-copy.pex"));
    CHECK(env.got("m/three.txt") == three);
    CHECK(env.got("m/x.txt") == "x in a zip in a bsa");
    CHECK(env.got("m/patched.txt") == patched);
    CHECK(failedWith(r, "m\\two.pex: its hash isn't the list's") && failedWith(r, "m\\two-copy.pex: its hash isn't the list's"));
    CHECK(failedWith(r, "m\\blocked.txt: it can't be copied"));
    CHECK(failedWith(r, "m\\none.txt: none.txt isn't in its archive"));
  }

  // a folder where the extracted file goes
  Env blocked("bsasource-blocked");
  blocked.archive(bsa, "Test.bsa");
  QDir().mkpath(blocked.at("m/blocked.nif"));
  blocked.spec.directives.append(fromArchive(bsa, {"meshes\\one.nif"}, "m\\blocked.nif", one));
  const auto rb = blocked.run();
  CHECK(rb.ok && rb.failed == 1);
  CHECK(failedWith(rb, "m\\blocked.nif: meshes\\one.nif can't be taken out of its archive"));
}

// a file a BSA doesn't have, in a folder it has and in one it hasn't
void testBsaAbsent(const char* name, const QString& inner)
{
  Env build("bsaabsent-build");
  const QByteArray one(2500, '1');
  build.spec.blob("a", one);
  build.spec.directives.append(inlineFile("a", "TEMP_BSA_FILES\\x\\meshes\\one.nif", one));
  build.spec.directives.append(bsaDirective("Out\\Test.bsa", "x", QJsonObject{{"$type", "BSAState"}, {"Version", 105}, {"ArchiveFlags", 3}},
                                            QJsonArray{fileState("meshes\\one.nif")}));
  CHECK(build.run().ok);
  const QByteArray bsa = build.got("Out/Test.bsa");
  Env env(name);
  env.archive(bsa, "Test.bsa");
  env.spec.directives.append(fromArchive(bsa, {inner}, "m\\absent.txt", "x"));
  const auto r = env.run();
  CHECK(r.ok && r.failed == 1);
  CHECK(failedWith(r, "m\\absent.txt: "));
}

void testBsaAbsentFile()
{
  testBsaAbsent("bsaabsent-file", "meshes\\nothere.nif");
}

void testBsaAbsentFolder()
{
  testBsaAbsent("bsaabsent-folder", "nofolder\\nothere.nif");
}

// archives that aren't BSAs
void testBsaJunk(const char* name, const QByteArray& junk)
{
  Env bad(name);
  bad.archive(junk, "Junk.bsa");
  bad.spec.directives.append(fromArchive(junk, {"a.txt"}, "j\\a.txt", "x"));
  bad.spec.directives.append(fromArchive(junk, {}, "j\\whole.bsa", junk));
  const auto rb = bad.run();
  CHECK(rb.ok && rb.failed == 1);
  CHECK(failedWith(rb, "j\\a.txt: its archive can't be read"));
  CHECK(bad.got("j/whole.bsa") == junk);
}

void testBsaJunkText()
{
  testBsaJunk("bsajunk-text", "this is not a bsa");
}

void testBsaJunkHeader()
{
  testBsaJunk("bsajunk-header", QByteArray("BSA\0", 4) + QByteArray("\x69\0\0\0", 4) + QByteArray(100, '\x01'));
}

// an archive that can't be built: a folder where its file goes, a file held by another program
void testBsaBuildDir()
{
  Env env("bsabuild-dir");
  env.spec.blob("a", "mesh");
  env.spec.directives.append(inlineFile("a", "TEMP_BSA_FILES\\x\\meshes\\a.nif", "mesh"));
  QDir().mkpath(env.at("mods/isfolder.bsa/inside"));
  write(env.at("mods/isfolder.bsa/inside/x"), "x");
  env.spec.directives.append(bsaDirective("mods\\isfolder.bsa", "x", QJsonObject{{"$type", "BSAState"}, {"Version", 105}},
                                          QJsonArray{fileState("meshes\\a.nif")}));
  const auto r = env.run();
  CHECK(r.ok && r.failed == 1);
  CHECK(failedWith(r, "mods\\isfolder.bsa: it can't be built"));
}

void testBsaBuildLocked()
{
  Env env("bsabuild-locked");
  env.spec.blob("a", "mesh");
  env.spec.directives.append(inlineFile("a", "TEMP_BSA_FILES\\x\\meshes\\a.nif", "mesh"));
  env.spec.directives.append(bsaDirective("mods\\locked.bsa", "x", QJsonObject{{"$type", "BSAState"}, {"Version", 105}},
                                          QJsonArray{fileState("meshes\\a.nif")}));
  HANDLE held = INVALID_HANDLE_VALUE;
  const auto r = env.run([&](const QString& text) {
    if (text.startsWith("Building locked.bsa")) {
      write(env.at("mods/locked.bsa"), "held");
      const QString path = QDir::toNativeSeparators(env.at("mods/locked.bsa"));
      held = CreateFileW(reinterpret_cast<const wchar_t*>(path.utf16()), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    }
  });
  if (held != INVALID_HANDLE_VALUE) {
    CloseHandle(held);
  }
  CHECK(held != INVALID_HANDLE_VALUE);
  CHECK(r.ok && r.failed == 1);
  CHECK(failedWith(r, "mods\\locked.bsa: it can't be built"));
}

// a texture that isn't a DDS file goes into a BA2 of textures
void testBsaBrokenTexture()
{
  Env env("bsabuild-broken");
  env.spec.blob("a", "short");
  env.spec.blob("b", ddsOf(DXGI_FORMAT_BC1_UNORM, 16, 16, 1));
  env.spec.directives.append(inlineFile("a", "TEMP_BSA_FILES\\x\\textures\\broken.dds", "short"));
  env.spec.directives.append(inlineFile("b", "TEMP_BSA_FILES\\x\\textures\\good.dds", ddsOf(DXGI_FORMAT_BC1_UNORM, 16, 16, 1)));
  env.spec.directives.append(bsaDirective("mods\\tex.ba2", "x", QJsonObject{{"$type", "BA2State"}, {"Version", 1}, {"Type", "DX10"}},
                                          QJsonArray{fileState("textures\\broken.dds"), fileState("textures\\good.dds")}));
  const auto r = env.run();
  CHECK(r.ok);
  CHECK(failedWith(r, "mods\\tex.ba2: it can't be built"));
}

// ---- zEdit merges -------------------------------------------------------------------------

QByteArray plugin(const char* name, int records)
{
  QByteArray data("TES4");
  data.append(QByteArray(20, '\0'));
  for (int r = 0; r < records; ++r) {
    data.append(QStringLiteral("RECORD %1 of %2 with some data;").arg(r).arg(name).toUtf8());
  }
  return data;
}

void testMerge()
{
  Env env("merge");
  const QByteArray a = plugin("A", 40), b = plugin("B", 25);
  const QByteArray zip = zipOf({{"A.esp", a}, {"B.esp", b}});
  env.archive(zip, "plugins.zip");
  const QByteArray moExe = "ModOrganizer's exe";
  const QByteArray moZip = zipOf({{"ModOrganizer.exe", moExe}});
  env.archive(moZip, "MO2.zip");
  auto& d = env.spec.directives;
  d.append(fromArchive(moZip, {"ModOrganizer.exe"}, "ModOrganizer.exe", moExe));
  d.append(fromArchive(zip, {"A.esp"}, "mods\\A\\A.esp", a));
  d.append(fromArchive(zip, {"B.esp"}, "mods\\B\\B.esp", b));
  const QByteArray merged = QByteArray("TES4") + QByteArray(20, '\x01') + a.mid(24, 300) + QByteArray("NEW RECORD;") + b.mid(24);
  auto sources = [&](const QList<QPair<QString, QByteArray>>& list) {
    QJsonArray arr;
    for (const auto& [path, content] : list) {
      arr.append(QJsonObject{{"RelativePath", path}, {"Hash", b64(content)}});
    }
    return arr;
  };
  auto mergedDirective = [&](const QString& to, const QString& patchId, const QByteArray& content, const QJsonArray& src) {
    return QJsonObject{{"$type", "MergedPatch, Wabbajack.Lib"}, {"Hash", b64(content)}, {"Size", content.size()},
                       {"To", to}, {"PatchID", patchId}, {"Sources", src}};
  };
  const QJsonArray good = sources({{"mods\\A\\A.esp", a}, {"mods\\B\\B.esp", b}});
  env.spec.blob("merge-patch", octoDelta(a + b, merged));
  d.append(mergedDirective("mods\\M\\M.esp", "merge-patch", merged, good));
  // problems
  d.append(mergedDirective("mods\\M\\wrong.esp", "merge-patch", "different", good));
  d.append(mergedDirective("mods\\M\\nosource.esp", "merge-patch", merged, sources({{"mods\\Z\\Z.esp", "zzz"}})));
  d.append(mergedDirective("mods\\M\\mosource.esp", "merge-patch", merged, sources({{"ModOrganizer.exe", moExe}})));
  d.append(mergedDirective("..\\leave.esp", "merge-patch", merged, good));
  d.append(mergedDirective("mods\\M\\badid.esp", "a/b", merged, good));
  d.append(mergedDirective("mods\\M\\nopatch.esp", "no-such-patch", merged, good));
  QJsonObject badHash = mergedDirective("mods\\M\\badhash.esp", "merge-patch", merged, good);
  badHash.insert("Hash", 5);
  d.append(badHash);
  QJsonObject mo = mergedDirective("mods\\M\\mo.esp", "merge-patch", merged, good);
  mo.insert("ArchiveHashPath", QJsonArray{b64(moZip)});
  d.append(mo);

  const auto r = env.run();
  CHECK(r.ok);
  CHECK(env.got("mods/M/M.esp") == merged);
  CHECK(!env.has("mods/M/wrong.esp"));
  CHECK(failedWith(r, "mods\\M\\wrong.esp"));
  CHECK(failedWith(r, "mods\\M\\nosource.esp"));
  CHECK(failedWith(r, "mods\\M\\mosource.esp: its source ModOrganizer.exe is Mod Organizer's own file"));
  CHECK(failedWith(r, "..\\leave.esp: its path leads out"));
  CHECK(failedWith(r, "mods\\M\\badid.esp: the list's patch isn't in it"));
  CHECK(failedWith(r, "mods\\M\\nopatch.esp"));
  CHECK(failedWith(r, "mods\\M\\badhash.esp: the list gives it a hash that isn't one"));
  CHECK(!env.has("mods/M/mo.esp"));
  CHECK(r.modOrganizer >= 2);
  bool noted = false;
  for (const QString& n : r.notes) {
    noted = noted || n.contains("zEdit merges built");
  }
  CHECK(noted);
}

// ---- the screen size ----------------------------------------------------------------------

void testScreen()
{
  Env env("screen");
  env.plan.screenWidth  = 1920;
  env.plan.screenHeight = 1080;
  auto& d = env.spec.directives;
  // Mod Organizer's own files are left alone, prefs included
  const QByteArray moPrefs = "[Display]\r\niSize W=1\r\niSize H=2\r\n";
  const QByteArray moZip   = zipOf({{"ModOrganizer.exe", "exe"}, {"p.ini", moPrefs}});
  env.archive(moZip, "MO2.zip");
  d.append(fromArchive(moZip, {"ModOrganizer.exe"}, "ModOrganizer.exe", "exe"));
  d.append(fromArchive(moZip, {"p.ini"}, "profiles\\Mo\\SkyrimPrefs.ini", moPrefs));
  auto add = [&](const QString& to, const QByteArray& content) {
    const QString id = "s-" + QString::number(d.size());
    env.spec.blob(id, content);
    d.append(QJsonObject{{"$type", "InlineFile"}, {"Size", content.size()}, {"To", to}, {"SourceDataID", id}});
  };
  const QByteArray prefs = "[General]\r\nfoo=bar\r\n[Display]\r\niSize W=800\r\niSize H=600\r\nbFull=1\r\n";
  add("profiles\\One\\SkyrimPrefs.ini", prefs);
  add("profiles\\One\\SkyrimPrefs.ini", prefs);  // twice: once
  add("profiles\\Two\\Fallout4Prefs.ini", "[display]\niSize W=1\niSize H=2\n");
  add("profiles\\Three\\Oblivion.ini", "\xEF\xBB\xBF[Display] ; the window\r\niSize W = 1\r\niSize H = 2\r\n");
  add("profiles\\Four\\SkyrimPrefs.ini", "[Display]\r\nbFull=1\r\n");                           // no sizes: left
  add("profiles\\Five\\SkyrimPrefs.ini", "[Display]\r\niSize W=1920\r\niSize H=1080\r\n");       // already
  add("profiles\\Six\\SkyrimPrefs.ini", "[Display]\r\niSize W=800\r\n[Other]\r\niSize H=5\r\n"); // one of them in Display
  add("profiles\\Seven\\Skyrim.ini", "[Display]\r\niSize W=1\r\niSize H=2\r\n");                 // not a prefs file
  add("mods\\Tweaks\\SSEDisplayTweaks.ini", "[Render]\r\nResolution=1280x720\r\n");
  add("mods\\Tweaks2\\SSEDisplayTweaks.ini", "[Other]\r\nResolution=1x1\r\n[Render]\r\nResolution=1920x1080\r\n");
  add("mods\\Tweaks3\\SSEDisplayTweaks.ini", "[Other]\r\nResolution=1x1\r\n");
  add("other\\SSEDisplayTweaks.ini", "[Render]\r\nResolution=1x1\r\n");
  // a prefs file the list names that isn't written, and one outside
  d.append(QJsonObject{{"$type", "InlineFile"}, {"To", "profiles\\Gone\\SkyrimPrefs.ini"}, {"SourceDataID", "absent"}});
  d.append(QJsonObject{{"$type", "InlineFile"}, {"To", "profiles\\..\\..\\Out\\SkyrimPrefs.ini"}, {"SourceDataID", "s-0"}});

  const auto r = env.run();
  CHECK(r.ok);
  CHECK(env.got("profiles/One/SkyrimPrefs.ini") == "[General]\r\nfoo=bar\r\n[Display]\r\niSize W=1920\r\niSize H=1080\r\nbFull=1\r\n");
  CHECK(env.got("profiles/Two/Fallout4Prefs.ini") == "[display]\niSize W=1920\niSize H=1080\n");
  CHECK(env.got("profiles/Three/Oblivion.ini") == "\xEF\xBB\xBF[Display] ; the window\r\niSize W =1920\r\niSize H =1080\r\n");
  CHECK(env.got("profiles/Four/SkyrimPrefs.ini") == "[Display]\r\nbFull=1\r\n");
  CHECK(env.got("profiles/Five/SkyrimPrefs.ini") == "[Display]\r\niSize W=1920\r\niSize H=1080\r\n");
  CHECK(env.got("profiles/Six/SkyrimPrefs.ini") == "[Display]\r\niSize W=1920\r\n[Other]\r\niSize H=5\r\n");
  CHECK(env.got("profiles/Seven/Skyrim.ini") == "[Display]\r\niSize W=1\r\niSize H=2\r\n");
  CHECK(env.got("mods/Tweaks/SSEDisplayTweaks.ini") == "[Render]\r\nResolution=1920x1080\r\n");
  CHECK(env.got("mods/Tweaks2/SSEDisplayTweaks.ini") == "[Other]\r\nResolution=1x1\r\n[Render]\r\nResolution=1920x1080\r\n");
  CHECK(env.got("mods/Tweaks3/SSEDisplayTweaks.ini") == "[Other]\r\nResolution=1x1\r\n");
  CHECK(env.got("other/SSEDisplayTweaks.ini") == "[Render]\r\nResolution=1x1\r\n");

  // no screen size given: nothing changes
  Env none("screen-none");
  none.spec.blob("s-0", prefs);
  none.spec.directives.append(QJsonObject{{"$type", "InlineFile"}, {"To", "profiles\\One\\SkyrimPrefs.ini"}, {"SourceDataID", "s-0"}});
  none.plan.screenWidth = 1920;
  CHECK(none.run().ok && none.got("profiles/One/SkyrimPrefs.ini") == prefs);
  none.plan.screenHeight = -1;
  CHECK(none.run().ok && none.got("profiles/One/SkyrimPrefs.ini") == prefs);
}

// ---- notes, the folders, the end ----------------------------------------------------------

void testNotes()
{
  Env env("notes");
  auto& d = env.spec.directives;
  env.spec.blob("x", "x");
  auto add = [&](const QString& to) { d.append(inlineFile("x", to, "x")); };
  add("mods\\RootMod\\Root\\loader.exe");
  add("mods\\Other\\root\\x.dll");
  add("mods\\Other\\root\\sub\\deeper.dll");
  add("mods\\Plain\\Root\\readme.txt");
  add("mods\\NoRoot\\loader.exe");
  add("mods\\NotAFolder\\Root");
  add("__Files Requiring Manual Install\\nvse_loader.exe");
  add("Game Folder Files\\x.txt");
  const auto r = env.run();
  CHECK(r.ok);
  QString notes = r.notes.join("\n");
  CHECK(notes.contains("RootMod, Other") || notes.contains("Other, RootMod"));
  CHECK(!notes.contains("Plain") && !notes.contains("NoRoot"));
  CHECK(notes.contains("nothing has to be copied by hand"));
  CHECK(notes.contains("__Files Requiring Manual Install") && notes.contains("Game Folder Files"));
  env.plan.rootHandledByMo2 = false;
  const auto r2 = env.run();
  CHECK(r2.notes.join("\n").contains("Root Builder"));
}

void testEarly()
{
  // a list that isn't there
  {
    Env env("early-nolist");
    const auto r = env.run({}, nullptr, false);
    CHECK(!r.ok && !r.cancelled && r.error.contains("The list can't be read"));
  }
  // an install folder that can't be made
  {
    Env env("early-folder");
    write(env.dir + "/file", "x");
    env.plan.installFolder = env.dir + "/file/sub";
    const auto r = env.run();
    CHECK(!r.ok && r.error.contains("The install folder can't be written"));
  }
  // stopped before it begins
  {
    Env env("early-cancel");
    std::atomic_bool stop(true);
    const auto r = env.run({}, &stop);
    CHECK(!r.ok && r.cancelled);
  }
  // the list's file goes while the list's own files are taken out of it
  {
    Env env("early-vanish");
    env.spec.blob("x", "x");
    env.spec.directives.append(inlineFile("x", "a.txt", "x"));
    const auto r = env.run([&](const QString& text) {
      if (text.startsWith("Taking the list's own files")) {
        QFile::remove(env.listPath);
      }
    });
    CHECK(!r.ok && r.error.contains("The list's file can't be opened"));
  }
  // no one to tell: no progress function
  {
    Env env("early-quiet");
    env.spec.blob("x", "x");
    env.spec.directives.append(inlineFile("x", "a.txt", "x"));
    env.spec.write(env.listPath);
    std::atomic_bool never(false);
    const auto r = wj::install(env.plan, never, {});
    CHECK(r.ok && env.got("a.txt") == "x");
  }
  // a list with nothing of its own to take out
  {
    Env env("early-empty");
    const auto r = env.run();
    CHECK(r.ok && r.written == 0 && !wj::isFinishedInstall(env.install));
  }
  // a complete install: what makes its instance is kept, for that list and version only;
  // finished once the instance is made, and not any more when it installs again
  {
    Env env("early-complete");
    env.spec.blob("ini", "[General]\r\nselected_profile=Main\r\n");
    env.spec.directives.append(inlineFile("ini", "ModOrganizer.ini", "[General]\r\nselected_profile=Main\r\n",
                                          "RemappedInlineFile, Wabbajack.Lib"));
    env.spec.blob("m", "+A");
    env.spec.directives.append(inlineFile("m", "profiles\\Main\\modlist.txt", "+A"));
    const auto r = env.run();
    CHECK(r.ok && r.failed == 0 && !wj::isFinishedInstall(env.install));
    QString error;
    auto list = wj::readModList(env.listPath, &error);
    CHECK(list.has_value());
    const auto kept = wj::completeInstall(env.install, *list);
    CHECK(kept && kept->ok && kept->failed == 0 && kept->written == r.written);
    CHECK(kept && kept->profiles == r.profiles && kept->notes == r.notes && !r.profiles.isEmpty());
    CHECK(kept && !r.modOrganizerIni.isEmpty() && kept->modOrganizerIni == r.modOrganizerIni);
    wj::markFinished(env.install, list->name);
    CHECK(wj::isFinishedInstall(env.install));
    list->version += ".1";
    CHECK(!wj::completeInstall(env.install, *list));
    list->version.chop(2);
    CHECK(wj::completeInstall(env.install, *list).has_value());
    // its files deleted, this one left
    CHECK(QDir().rename(env.install + "/profiles", env.install + "/gone"));
    CHECK(!wj::completeInstall(env.install, *list));
    CHECK(QDir().rename(env.install + "/gone", env.install + "/profiles"));
    env.spec.directives.append(inlineFile("nothere", "lost.txt", "x"));
    CHECK(env.run().failed == 1);
    CHECK(!wj::isFinishedInstall(env.install) && !wj::completeInstall(env.install, *list));
  }
  // an install folder that has the state files as folders: the owner and finished marks are lost, nothing breaks
  {
    Env env("early-marks");
    QDir().mkpath(wj::installStateFolder(env.install) + "/list");
    QDir().mkpath(wj::installStateFolder(env.install) + "/finished");
    QDir().mkpath(wj::installStateFolder(env.install) + "/complete");
    const auto r = env.run();
    CHECK(r.ok);
    wj::markFinished(env.install, "x");
    CHECK(QFileInfo(wj::installStateFolder(env.install) + "/finished").isDir());
  }
  // exceptions from the progress function, at different points
  {
    Env env("early-throw");
    env.spec.blob("x", "x");
    env.spec.directives.append(inlineFile("x", "a.txt", "x"));
    auto throwAt = [&](const QString& prefix, int kind) {
      return env.run([&](const QString& text) {
        if (text.startsWith(prefix)) {
          if (kind == 0) {
            throw std::bad_alloc();
          } else if (kind == 1) {
            throw std::runtime_error("boom");
          }
          throw 5;
        }
      });
    };
    auto r = throwAt("Writing the list's own", 0);
    CHECK(!r.ok && r.error.contains("Not enough memory"));
    r = throwAt("Writing the list's own", 1);
    CHECK(!r.ok && r.error == "boom");
    r = throwAt("Reading the list", 1);
    CHECK(!r.ok && r.error == "boom");
    r = throwAt("Reading the list", 2);
    CHECK(!r.ok && r.error == "unknown error");
  }
}

// Use tiny files and a synthetic free-space probe, never a full drive.
void testInstallBudget()
{
  struct ResetProbe {
    ~ResetProbe() { wj::testing::setFreeSpace({}); }
  } reset;
  constexpr qint64 reserve = wj::DownloadLimits::reserve;
  const QByteArray text = "sample";
  const QByteArray zip = zipOf({{"item.txt", text}, {"unused.txt", QByteArray(12000, 'u')}});
  {
    Env env("budget-empty");
    const QByteArray files = zipOf({{"empty.txt", {}}, {"basis.txt", text}});
    env.archive(files, "local.zip");
    auto& d = env.spec.directives;
    auto empty = fromArchive(files, {"empty.txt"}, "m\\empty.txt", {});
    empty.remove("Hash");
    d.append(empty);
    empty.remove("Size");
    empty["To"] = "m\\unsized.txt";
    d.append(empty);
    env.spec.blob("empty", octoDelta(text, {}));
    env.spec.blob("one", octoDelta(text, "x"));
    auto patched = fromArchive(files, {"basis.txt"}, "m\\patched.txt", {},
                               "PatchedFromArchive, Wabbajack.Lib");
    patched["PatchID"] = "empty";
    d.append(patched);
    patched["PatchID"] = "one";
    patched["To"] = "m\\previous.txt";
    write(env.at("m/previous.txt"), "keep");
    d.append(patched);
    patched["PatchID"] = "empty";
    patched["To"] = "m\\missing.txt";
    patched.remove("Size");
    d.append(patched);
    const auto r = env.run();
    CHECK(r.ok && r.written == 2 && r.failed == 3);
    CHECK(env.has("m/empty.txt") && env.got("m/empty.txt").isEmpty());
    CHECK(!env.has("m/unsized.txt"));
    CHECK(env.has("m/patched.txt") && env.got("m/patched.txt").isEmpty());
    CHECK(env.got("m/previous.txt") == "keep");
    CHECK(!env.has("m/missing.txt"));
  }
  {
    Env env("budget-sizes");
    env.archive(zip, "local.zip");
    QJsonObject noHash = fromArchive(zip, {"item.txt"}, "m\\manual.txt", text);
    noHash.remove("Hash");
    auto& d = env.spec.directives;
    d.append(noHash);
    noHash.insert("Size", 1);
    noHash.insert("To", "m\\mismatch.txt");
    d.append(noHash);
    noHash.remove("Size");
    noHash.insert("To", "m\\unknown.txt");
    d.append(noHash);
    d.append(fromArchive(zip, {}, "m\\whole.zip", text));
    env.spec.blob("data", text);
    d.append(QJsonObject{{"$type", "InlineFile"}, {"Size", 2},
                         {"To", "m\\inline.txt"}, {"SourceDataID", "data"}});
    QDir().mkpath(env.at("m"));
    write(env.at("m/mismatch.txt"), "keep");
    const auto r = env.run();
    CHECK(r.ok && r.failed == 4 && r.written == 1);
    CHECK(env.got("m/manual.txt") == text);
    CHECK(env.got("m/mismatch.txt") == "keep");
    CHECK(!env.has("m/unknown.txt") && !env.has("m/whole.zip") && !env.has("m/inline.txt"));
    CHECK(failedWith(r, "m\\mismatch.txt: its size isn't the list's"));
    CHECK(failedWith(r, "m\\unknown.txt: its size isn't the list's"));
  }
  {
    Env env("budget-archive");
    const auto source = env.archive(zip, "local.zip");
    auto directive = fromArchive(zip, {"item.txt"}, "m\\test.txt", text);
    directive.remove("Hash");
    env.spec.directives.append(directive);
    write(source, QByteArray(zip.size(), 'z'));
    const auto r = env.run();
    CHECK(r.failed == 1 && failedWith(r, "its archive local.zip can't be verified"));
    CHECK(!env.has("m/test.txt"));
  }
  {
    Env env("budget-manual");
    env.archive(zip, "manual.zip");
    auto metadata = env.spec.archives.at(0).toObject();
    metadata.remove("Size");
    env.spec.archives[0] = metadata;
    auto item = fromArchive(zip, {"item.txt"}, "m\\manual.txt", text);
    item.remove("Hash");
    env.spec.directives.append(item);
    const auto r = env.run();
    CHECK(r.ok && r.written == 1 && r.failed == 0);
    CHECK(env.got("m/manual.txt") == text);
  }
  {
    Env env("budget-copies");
    env.archive(zip, "copies.zip");
    auto& d = env.spec.directives;
    d.append(fromArchive(zip, {"item.txt"}, "m\\a.txt", text));
    d.append(fromArchive(zip, {"item.txt"}, "m\\b.txt", text));
    wj::testing::setFreeSpace([](const QString&) { return reserve + 8191; });
    const auto stopped = env.run();
    CHECK(!stopped.ok && !stopped.cancelled && !stopped.error.isEmpty());
    CHECK(!env.has("m/a.txt") && !env.has("m/b.txt"));
    wj::testing::setFreeSpace([](const QString&) { return reserve + 8192; });
    const auto allowed = env.run();
    CHECK(allowed.ok && allowed.written == 2);
    CHECK(env.got("m/a.txt") == text && env.got("m/b.txt") == text);
  }
  {
    Env env("budget-inline");
    env.spec.blob("data", text);
    env.spec.directives.append(inlineFile("data", "m\\settings.txt", text));
    int probes = 0;
    wj::testing::setFreeSpace([&](const QString&) {
      return ++probes == 1 ? reserve + 4096 : reserve - 1;
    });
    const auto stopped = env.run();
    CHECK(!stopped.ok && !stopped.cancelled && !stopped.error.isEmpty());
    CHECK(probes > 1 && !env.has("m/settings.txt"));
    CHECK(!QDir(wj::installStateFolder(env.install) + "/inline").exists());
    wj::testing::setFreeSpace({});
  }
  {
    Env env("budget-unknown");
    env.archive(zip, "unknown.zip");
    env.spec.directives.append(fromArchive(zip, {"item.txt"}, "m\\item.txt", text));
    wj::testing::setFreeSpace([](const QString&) { return qint64(-1); });
    const auto r = env.run();
    CHECK(!r.ok && !r.error.isEmpty());
    CHECK(!env.has("m/item.txt"));
  }
}

// a full drive stops the install; many failures are counted, not all kept
void testDrive()
{
  {
    Env env("drive-full");
    wj::testing::setFreeSpace([](const QString&) { return qint64(1000); });
    const QByteArray zip = zipOf({{"a.txt", "a"}});
    env.archive(zip, "z.zip");
    env.archive("second", "second.zip");
    for (int i = 0; i < 4; ++i) {
      env.spec.directives.append(fromArchive(zip, {"missing.txt"}, QString("m\\missing%1.txt").arg(i), "x"));
    }
    env.spec.directives.append(fromArchive("second", {"a.txt"}, "m\\second.txt", "x"));
    const auto r = env.run();
    CHECK(!r.ok && r.error.contains("The install folder's drive is full"));
    CHECK(r.failed >= 1 && !wj::isFinishedInstall(env.install));
    wj::testing::setFreeSpace({});
  }
  {
    // a drive that isn't known, and one with room
    Env env("drive-room");
    const QByteArray zip = zipOf({{"a.txt", "a"}});
    env.archive(zip, "z.zip");
    env.spec.directives.append(fromArchive(zip, {"missing.txt"}, "m\\missing.txt", "x"));
    wj::testing::setFreeSpace([](const QString&) { return qint64(-1); });
    CHECK(env.run().error.isEmpty());
    wj::testing::setFreeSpace([](const QString&) { return qint64(1) << 40; });
    CHECK(env.run().error.isEmpty());
    wj::testing::setFreeSpace({});
  }
  {
    // thousands of files fail: the first are named, the rest counted
    Env env("drive-many");
    wj::testing::setFreeSpace([](const QString&) { return qint64(1) << 40; });
    env.spec.blob("x", "x");
    for (int i = 0; i < 5300; ++i) {
      env.spec.directives.append(inlineFile("absent", QString("many\\f%1.txt").arg(i), "x"));
    }
    const auto r = env.run();
    CHECK(r.ok && r.failed == 5300);
    CHECK(r.failures.size() == 5001 && r.failures.last().contains("and 300 more files"));
    wj::testing::setFreeSpace({});
  }
}

// ---- stopping ------------------------------------------------------------------------------

void testCancelBsa()
{
  Env build("cancelbsa-build");
  const QByteArray one(100, '1'), two(100, '2');
  build.spec.blob("a", one);
  build.spec.blob("b", two);
  build.spec.directives.append(inlineFile("a", "TEMP_BSA_FILES\\x\\f\\one.txt", one));
  build.spec.directives.append(inlineFile("b", "TEMP_BSA_FILES\\x\\f\\two.txt", two));
  build.spec.directives.append(bsaDirective("Test.bsa", "x", QJsonObject{{"$type", "BSAState"}, {"Version", 105}},
                                            QJsonArray{fileState("f\\one.txt"), fileState("f\\two.txt")}));
  CHECK(build.run().ok);
  const QByteArray bsa = build.got("Test.bsa");
  Env env("cancelbsa");
  env.archive(bsa, "Test.bsa");
  env.spec.directives.append(fromArchive(bsa, {"f\\one.txt"}, "o\\one.txt", one));
  env.spec.directives.append(fromArchive(bsa, {"f\\two.txt"}, "o\\two.txt", two));
  std::atomic_bool cancel(false);
  const auto r = env.run([&](const QString& text) {
    if (text.startsWith("Installing from Test.bsa")) {
      cancel.store(true);
    }
  }, &cancel);
  CHECK(r.cancelled && !r.ok);
}

void testCancel()
{
  const QStringList stops = {"Reading the list", "Taking the list's own", "Installing from First", "Installing from Second",
                             "Writing the list's own", "Building one.bsa", "Building two.bsa", "Building the zEdit"};
  int n = 0;
  for (const QString& stop : stops) {
    Env env(qPrintable(QString("cancel-%1").arg(n++)));
    const QByteArray a = "a file", b = "b file";
    const QByteArray zip = zipOf({{"a.txt", a}, {"b.txt", b}, {"c.txt", "c"}});
    env.archive(zip, "First.zip");
    env.archive(zipOf({{"x.txt", "x"}}), "Second.zip");
    const QByteArray zip2 = zipOf({{"x.txt", "x"}});
    auto& d = env.spec.directives;
    d.append(fromArchive(zip, {}, "w\\whole1.zip", zip));
    d.append(fromArchive(zip, {}, "w\\whole2.zip", zip));
    d.append(fromArchive(zip, {"a.txt"}, "w\\a.txt", a));
    d.append(fromArchive(zip, {"b.txt"}, "w\\b.txt", b));
    d.append(fromArchive(zip, {"c.txt"}, "w\\c.txt", "c"));
    d.append(fromArchive(zip2, {"x.txt"}, "w\\x.txt", "x"));
    const QByteArray content = "inline";
    env.spec.blob("in1", content);
    env.spec.blob("in2", content);
    d.append(inlineFile("in1", "w\\in1.txt", content));
    d.append(inlineFile("in2", "w\\in2.txt", content));
    d.append(inlineFile("in1", "TEMP_BSA_FILES\\b\\f\\x.txt", content));
    d.append(bsaDirective("w\\one.bsa", "b", QJsonObject{{"$type", "BSAState"}, {"Version", 105}}, QJsonArray{fileState("f\\x.txt")}));
    d.append(bsaDirective("w\\two.bsa", "b", QJsonObject{{"$type", "BSAState"}, {"Version", 105}}, QJsonArray{fileState("f\\x.txt")}));
    QJsonObject merged{{"$type", "MergedPatch"}, {"Size", 3}, {"To", "w\\m1.esp"}, {"PatchID", "in1"}, {"Sources", QJsonArray{QJsonObject{{"RelativePath", "w\\in1.txt"}}}}};
    d.append(merged);
    merged["To"] = "w\\m2.esp";
    d.append(merged);
    env.plan.screenWidth  = 800;
    env.plan.screenHeight = 600;
    std::atomic_bool cancel(false);
    const auto r = env.run([&](const QString& text) {
      if (text.startsWith(stop)) {
        cancel.store(true);
      }
    }, &cancel);
    CHECK(r.cancelled == cancel.load());
    CHECK(!r.ok == cancel.load());
    CHECK(!wj::isFinishedInstall(env.install) || !cancel.load());
  }
}

}  // namespace

int main(int argc, char** argv)
{
  kit::redirect(argc, argv);
  QCoreApplication app(argc, argv);
  // archive.dll loads dlls/7z.dll from the working folder
  QDir::setCurrent(QCoreApplication::applicationDirPath());
  kit::captureLog("wabbajackinstaller_test");
  g_work = kit::scratch("wabbajackinstaller");

  const QStringList only = QString::fromLocal8Bit(qgetenv("MO2R_WI_ONLY")).split(",", Qt::SkipEmptyParts);
  const auto run         = [&](const char* name, void (*scenario)()) {
    if (!only.isEmpty() && !only.contains(name)) {
      return;
    }
    QElapsedTimer took;
    took.start();
    std::printf("running %s\n", name);
    try {
      scenario();
    } catch (const std::exception& e) {
      CHECK(false && "an exception");
      std::printf("%s threw: %s\n", name, e.what());
    }
    std::printf("%s took %lld ms\n", name, took.elapsed());
  };
  run("testState", testState);
  run("testZip", testZip);
  run("testZipFailures", testZipFailures);
  run("testNested", testNested);
  run("testExtractFails", testExtractFails);
  run("testInline", testInline);
  run("testInlineTooLarge", testInlineTooLarge);
  run("testInlineDiskFull", testInlineDiskFull);
  run("testPatched", testPatched);
  run("testTextures", testTextures);
  run("testBsaBuild", testBsaBuild);
  run("testBsaSource", testBsaSource);
  run("testBsaBuildDir", testBsaBuildDir);
  run("testBsaBuildLocked", testBsaBuildLocked);
  run("testBsaBrokenTexture", testBsaBrokenTexture);
  run("testBsaJunkText", testBsaJunkText);
  run("testBsaJunkHeader", testBsaJunkHeader);
  run("testBsaAbsentFile", testBsaAbsentFile);
  run("testBsaAbsentFolder", testBsaAbsentFolder);
  run("testMerge", testMerge);
  run("testScreen", testScreen);
  run("testNotes", testNotes);
  run("testEarly", testEarly);
  run("testDrive", testDrive);
  run("testInstallBudget", testInstallBudget);
  run("testCancel", testCancel);
  run("testCancelBsa", testCancelBsa);
  return kit::finish("wabbajackinstaller_test");
}
