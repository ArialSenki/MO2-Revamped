// MO2 Revamped: tests for the deployment engine (deployengine.cpp, not shipped):
// junctions, hard links with the copy fallback, copies, files that appear while
// deployed, the lock, changes to a deployment in place, what a plan may not do,
// and a crash at every journaled step of a deployment, a change and a restore,
// each followed by a restore that must leave the folders as they were. Only on
// folders made below the folder given on the command line.
#include "deployengine.h"
#include "rootcopy.h"

#include "../fault_seam.h"

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QString>

#include <cstdio>
#include <functional>
#include <map>
#include <memory>
#include <type_traits>

#include <windows.h>

#include <winioctl.h>

using namespace Deploy;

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
    std::fflush(stdout);
  }
}

#define CHECK(...) check((__VA_ARGS__), #__VA_ARGS__, __LINE__)

QString g_root;
int g_case = 0;

void put(const QString& path, const QByteArray& bytes)
{
  QDir().mkpath(QFileInfo(path).absolutePath());
  QFile f(path);
  if (!f.open(QIODevice::WriteOnly) || f.write(bytes) != bytes.size()) {
    std::printf("can't write %s\n", qUtf8Printable(path));
  }
}

QByteArray get(const QString& path)
{
  QFile f(path);
  return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray("<missing>");
}

bool exists(const QString& path)
{
  return ::GetFileAttributesW(QDir::toNativeSeparators(path).toStdWString().c_str()) !=
         INVALID_FILE_ATTRIBUTES;
}

quint64 fileIndex(const QString& path)
{
  HANDLE h = ::CreateFileW(QDir::toNativeSeparators(path).toStdWString().c_str(), 0,
                           FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                           OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
  BY_HANDLE_FILE_INFORMATION bh = {};
  ::GetFileInformationByHandle(h, &bh);
  ::CloseHandle(h);
  return (quint64(bh.nFileIndexHigh) << 32) | bh.nFileIndexLow;
}

// a junction made the way the engine's tests need one (by hand)
bool junction(const QString& at, const QString& to)
{
  QDir().mkpath(QFileInfo(at).absolutePath());
  const QString cmd = QStringLiteral("cmd.exe /c mklink /J \"%1\" \"%2\" >nul")
                          .arg(QDir::toNativeSeparators(at), QDir::toNativeSeparators(to));
  STARTUPINFOW si         = {sizeof(si)};
  PROCESS_INFORMATION pi  = {};
  std::wstring line       = cmd.toStdWString();
  if (!::CreateProcessW(nullptr, line.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW,
                        nullptr, nullptr, &si, &pi)) {
    return false;
  }
  ::WaitForSingleObject(pi.hProcess, 10000);
  ::CloseHandle(pi.hThread);
  ::CloseHandle(pi.hProcess);
  return isJunction(at);
}

// a folder as text: every file with its contents, links as links, empty
// folders too; never through a link
void tree(const QString& root, const QString& rel, std::map<QString, QByteArray>& out)
{
  WIN32_FIND_DATAW fd = {};
  const QString dir   = rel.isEmpty() ? root : root + "/" + rel;
  HANDLE h = ::FindFirstFileW((QDir::toNativeSeparators(dir) + "\\*").toStdWString().c_str(), &fd);
  if (h == INVALID_HANDLE_VALUE) {
    return;
  }
  bool any = false;
  do {
    const QString name = QString::fromWCharArray(fd.cFileName);
    if (name == "." || name == "..") {
      continue;
    }
    any             = true;
    const QString r = rel.isEmpty() ? name : rel + "/" + name;
    if (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) {
      QString to;
      isJunction(root + "/" + r, &to);
      out[r.toLower()] = "<link " + to.toLower().toUtf8() + ">";
    } else if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
      tree(root, r, out);
    } else {
      out[r.toLower()] = get(root + "/" + r);
    }
  } while (::FindNextFileW(h, &fd));
  ::FindClose(h);
  if (!any && !rel.isEmpty()) {
    out[rel.toLower() + "/"] = "<empty>";
  }
}

std::map<QString, QByteArray> treeOf(const QString& root)
{
  std::map<QString, QByteArray> t;
  tree(root, QString(), t);
  return t;
}

void showDiff(const std::map<QString, QByteArray>& a, const std::map<QString, QByteArray>& b)
{
  for (const auto& [k, v] : a) {
    auto f = b.find(k);
    if (f == b.end()) {
      std::printf("   only before: %s\n", qUtf8Printable(k));
    } else if (f->second != v) {
      std::printf("   differs: %s\n", qUtf8Printable(k));
    }
  }
  for (const auto& [k, v] : b) {
    if (a.find(k) == a.end()) {
      std::printf("   only after: %s\n", qUtf8Printable(k));
    }
  }
}

bool sameTree(const std::map<QString, QByteArray>& a, const std::map<QString, QByteArray>& b)
{
  if (a == b) {
    return true;
  }
  showDiff(a, b);
  return false;
}

struct Env
{
  QString base, mods, over, state, user, lock;
  QString mod(const QString& rel) const { return mods + "/" + rel; }
  QString u(const QString& rel) const { return user + "/" + rel; }
};

Env newEnv()
{
  const QString base = g_root + "/c" + QString::number(++g_case);
  Env e{base,
        base + "/mods",
        base + "/overwrite",
        base + "/instance/deploy/game",
        base + "/user",
        base + "/user/docs/deploy.lock"};
  QDir().mkpath(e.mods);
  QDir().mkpath(e.over);
  QDir().mkpath(e.user + "/docs");
  return e;
}

Plan basePlan(const Env& e)
{
  Plan p;
  p.owner       = "Test instance";
  p.lockFile    = e.lock;
  p.sourceRoots = {e.mods, e.over};
  return p;
}

Target target(const QString& id, const QString& path, Technique t, const QString& capture)
{
  Target x;
  x.id         = id;
  x.path       = path;
  x.technique  = t;
  x.captureDir = capture;
  return x;
}

// ---- the scenario the crash tests run: every kind of target at once
struct Scenario
{
  Env e;
  Plan plan;
  std::map<QString, QByteArray> userBefore, modsBefore;
};

Scenario scenario()
{
  Scenario s{newEnv()};
  Env& e = s.e;
  // the user's folders: Mods with a file, bin with the game and a DLL the
  // mod replaces, config without the copied file; "SE" doesn't exist
  put(e.u("docs/Mods/mine.pak"), "users pak");
  put(e.u("game/bin/game.exe"), "MZ game");
  put(e.u("game/bin/DWrite.dll"), "users dwrite");
  put(e.u("game/bin/gold.2026.log"), "old log");
  put(e.u("docs/config/keep.json"), "users config");
  put(e.mod("A/Mods/a.pak"), "pak a");
  put(e.mod("A/Mods/sub/b.pak"), "pak b");
  put(e.mod("B/bin/DWrite.dll"), "se dwrite");
  put(e.mod("B/bin/NativeMods/cam.dll"), "cam");
  put(e.mod("C/config/mcm.json"), "mcm settings");
  put(e.over + "/SE/cfg.json", "se config");

  s.plan = basePlan(e);
  Target mods = target("mods", e.u("docs/Mods"), Technique::Junction, e.over + "/Mods");
  mods.files  = {{"a.pak", e.mod("A/Mods/a.pak")}, {"sub/b.pak", e.mod("A/Mods/sub/b.pak")}};
  mods.rules  = {{"LevelCache/*", NewFile::Leave}, {"*.tmp", NewFile::Collect}};
  Target bin  = target("bin", e.u("game/bin"), Technique::Link, e.over + "/Root/bin");
  bin.files   = {{"DWrite.dll", e.mod("B/bin/DWrite.dll")},
                 {"NativeMods/cam.dll", e.mod("B/bin/NativeMods/cam.dll")}};
  bin.rules   = {{"*.log", NewFile::Leave}, {"db/*", NewFile::Leave}};
  Target cfg  = target("cfg", e.u("docs/config"), Technique::Copy, e.over + "/config");
  cfg.files   = {{"mcm.json", e.mod("C/config/mcm.json")}};
  Target se   = target("se", e.u("docs/new/SE"), Technique::Junction, e.over + "/SE");
  se.files    = {{"cfg.json", e.over + "/SE/cfg.json"}};
  s.plan.targets = {mods, bin, cfg, se};
  s.userBefore   = treeOf(e.user);
  s.modsBefore   = treeOf(e.mods);
  return s;
}

// what a game run writes into the deployed folders
void play(const Env& e)
{
  put(e.u("docs/Mods/LevelCache/cache.bin"), "cache");
  put(e.u("docs/Mods/manager.pak"), "installed by the game");
  put(e.u("docs/Mods/x.tmp"), "temp");
  put(e.u("game/bin/gold.2026-12.log"), "new log");
  put(e.u("game/bin/NativeModLoader.log"), "nml log");
  put(e.u("game/bin/db/settings.dat"), "db");
  put(e.u("game/bin/newcfg.ini"), "written by the SE");
  put(e.u("docs/config/mcm.json"), "mcm changed by the game");
  put(e.u("docs/new/SE/log.txt"), "se log");
}

// open by a program that lets nobody rename or delete it
struct Held
{
  HANDLE file;
  explicit Held(const QString& path)
      : file(::CreateFileW(QDir::toNativeSeparators(path).toStdWString().c_str(), GENERIC_READ,
                           FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr))
  {
    CHECK(file != INVALID_HANDLE_VALUE);
  }
  ~Held() { ::CloseHandle(file); }
};

// a file with `part` in its path that Windows doesn't let anyone look at
struct Unread
    : faultseam::FailImport<HANDLE, LPCWSTR, DWORD, DWORD, LPSECURITY_ATTRIBUTES, DWORD, DWORD,
                            HANDLE>
{
  explicit Unread(const std::wstring& part)
      : FailImport("CreateFileW", nullptr, INVALID_HANDLE_VALUE, ERROR_ACCESS_DENIED,
                   [part](LPCWSTR path, DWORD access, DWORD, LPSECURITY_ATTRIBUTES, DWORD,
                          DWORD, HANDLE) {
                     return access == FILE_READ_ATTRIBUTES && faultseam::nameHas(path, part);
                   })
  {}
};

struct Crash
{};

int g_steps   = 0;
int g_crashAt = -1;

void armCrash(int at)
{
  g_steps   = 0;
  g_crashAt = at;
  setStepHook([](const QString&) {
    if (++g_steps == g_crashAt) {
      throw Crash{};
    }
  });
}

void disarm()
{
  setStepHook({});
  g_crashAt = -1;
}

// ---- cases

void testJunctionRoundTrip()
{
  Scenario s = scenario();
  const Env& e = s.e;
  Result r = deploy(s.plan, e.state);
  CHECK(r.ok);
  CHECK(r.error.isEmpty());
  CHECK(r.failed.isEmpty());
  CHECK(r.junctions == 2);
  CHECK(isJunction(e.u("docs/Mods")));
  CHECK(get(e.u("docs/Mods/a.pak")) == "pak a");
  CHECK(get(e.u("docs/Mods/sub/b.pak")) == "pak b");
  CHECK(!exists(e.u("docs/Mods/mine.pak")));
  CHECK(get(e.u("docs/Mods.mo2r-original/mine.pak")) == "users pak");
  // hard links: the same file as the mod's
  CHECK(fileIndex(e.u("docs/Mods/a.pak")) == fileIndex(e.mod("A/Mods/a.pak")));
  CHECK(get(e.u("game/bin/DWrite.dll")) == "se dwrite");
  CHECK(get(e.u("game/bin/DWrite.dll.mo2r-original")) == "users dwrite");
  CHECK(get(e.u("game/bin/NativeMods/cam.dll")) == "cam");
  CHECK(get(e.u("docs/config/mcm.json")) == "mcm settings");
  CHECK(fileIndex(e.u("docs/config/mcm.json")) != fileIndex(e.mod("C/config/mcm.json")));
  CHECK(get(e.u("docs/new/SE/cfg.json")) == "se config");
  CHECK(exists(e.lock));
  CHECK(lockOwner(e.lock) == "Test instance");
  CHECK(hasJournal(e.state));
  CHECK(pendingStates(e.base + "/instance/deploy").size() == 1);

  play(e);
  r = restore(e.state);
  CHECK(r.ok);
  CHECK(r.pending == 0);
  CHECK(r.conflicts.isEmpty());
  CHECK(!hasJournal(e.state));
  CHECK(!exists(e.lock));
  // the user's folders are back, with what the game keeps for itself
  auto expected = s.userBefore;
  expected["docs/mods/levelcache/cache.bin"] = "cache";
  expected["game/bin/gold.2026-12.log"]      = "new log";
  expected["game/bin/nativemodloader.log"]   = "nml log";
  expected["game/bin/db/settings.dat"]       = "db";
  CHECK(sameTree(expected, treeOf(e.user)));
  CHECK(sameTree(s.modsBefore, treeOf(e.mods)));
  // new files and the changed copy went to Overwrite, the temp file aside
  CHECK(get(e.over + "/Mods/manager.pak") == "installed by the game");
  CHECK(get(e.over + "/Root/bin/newcfg.ini") == "written by the SE");
  CHECK(get(e.over + "/config/mcm.json") == "mcm changed by the game");
  CHECK(get(e.over + "/SE/log.txt") == "se log");
  CHECK(get(e.over + "/SE/cfg.json") == "se config");
  CHECK(r.captured == 4);
  CHECK(r.collected == 1);
  CHECK(r.returned == 2);
  CHECK(r.modified.isEmpty());
  // the prepared folders keep their files for the next run
  CHECK(r.kept == 3);
  CHECK(fileIndex(e.state + "/prepared/mods/a.pak") == fileIndex(e.mod("A/Mods/a.pak")));
  CHECK(exists(e.state + "/cache.json"));
  CHECK(!exists(e.state + "/prepared/mods/manager.pak"));
  CHECK(!exists(e.u("docs/new")));
  // a second restore has nothing to do
  r = restore(e.state);
  CHECK(r.ok);
}

void testModifiedThroughLink()
{
  Env e    = newEnv();
  put(e.mod("A/a.pak"), "pak");
  Plan p   = basePlan(e);
  Target t = target("mods", e.u("Mods"), Technique::Junction, e.over);
  t.files  = {{"a.pak", e.mod("A/a.pak")}};
  p.targets = {t};
  CHECK(deploy(p, e.state).ok);
  put(e.u("Mods/a.pak"), "pak written through the link");
  Result r = restore(e.state);
  CHECK(r.ok);
  CHECK(r.modified.size() == 1);
  CHECK(!exists(e.u("Mods")));
  CHECK(get(e.mod("A/a.pak")) == "pak written through the link");
}

// a game's profile folder (in place, a copied file) holding its saves
// (a junction to the profile's): the outer target's sweep passes over them
void testNestedJunction()
{
  Env e = newEnv();
  put(e.u("docs/Public/profile.lsf"), "game profile");
  put(e.u("docs/Public/modsettings.lsx"), "users order");
  put(e.u("docs/Public/Savegames/Story/old/old.lsv"), "users save");
  put(e.mod("P/modsettings.lsx"), "profile order");
  put(e.mod("P/saves/p1/p1.lsv"), "profile save");
  Plan p        = basePlan(e);
  Target pub    = target("public", e.u("docs/Public"), Technique::Copy, QString());
  pub.files     = {{"modsettings.lsx", e.mod("P/modsettings.lsx")}};
  pub.rules     = {{"*", NewFile::Leave}};
  Target saves  = target("saves", e.u("docs/Public/Savegames/Story"), Technique::Junction,
                         e.over + "/saves");
  saves.linkTo  = e.mod("P/saves");
  p.targets     = {pub, saves};
  const auto before = treeOf(e.user);
  Result r      = deploy(p, e.state);
  CHECK(r.ok);
  CHECK(r.error.isEmpty());
  CHECK(get(e.u("docs/Public/modsettings.lsx")) == "profile order");
  CHECK(isJunction(e.u("docs/Public/Savegames/Story")));
  CHECK(get(e.u("docs/Public/Savegames/Story/p1/p1.lsv")) == "profile save");
  CHECK(!exists(e.u("docs/Public/Savegames/Story/old/old.lsv")));
  // the game writes a new save, its profile and a changed order
  put(e.u("docs/Public/Savegames/Story/p2/p2.lsv"), "new save");
  put(e.u("docs/Public/profile.lsf"), "game profile changed");
  put(e.u("docs/Public/new.lsf"), "new game file");
  put(e.u("docs/Public/modsettings.lsx"), "order changed by the game");
  r = restore(e.state);
  CHECK(r.ok);
  CHECK(r.conflicts.isEmpty());
  CHECK(!hasJournal(e.state));
  CHECK(!isJunction(e.u("docs/Public/Savegames/Story")));
  CHECK(get(e.u("docs/Public/Savegames/Story/old/old.lsv")) == "users save");
  CHECK(!exists(e.u("docs/Public/Savegames/Story/p2")));
  CHECK(get(e.u("docs/Public/modsettings.lsx")) == "users order");
  CHECK(get(e.u("docs/Public/profile.lsf")) == "game profile changed");
  CHECK(get(e.u("docs/Public/new.lsf")) == "new game file");
  // the new save went straight to the profile's folder
  CHECK(get(e.mod("P/saves/p2/p2.lsv")) == "new save");
  CHECK(get(e.mod("P/saves/p1/p1.lsv")) == "profile save");
  // the changed copy is collected aside (no capture folder), not in Overwrite
  CHECK(r.collected == 1);
  CHECK(r.left == 1);
  (void)before;

  // a junction to a folder takes no files, and only a folder of MO2's
  Plan odd      = basePlan(e);
  Target f      = target("f", e.u("docs/Other"), Technique::Junction, QString());
  f.linkTo      = e.mod("P/saves");
  f.files       = {{"x", e.mod("P/modsettings.lsx")}};
  odd.targets   = {f};
  CHECK(!deploy(odd, e.state).ok);
  f.files.clear();
  f.linkTo      = e.u("docs/Public");
  odd.targets   = {f};
  CHECK(!deploy(odd, e.state).ok);
  CHECK(!hasJournal(e.state));

  // two in-place targets on one folder, or a junction holding another target, still overlap
  // (an in-place target holding another one is testNestedInPlace)
  Plan bad      = basePlan(e);
  Target a      = target("a", e.u("docs/Public"), Technique::Copy, QString());
  Target b      = target("b", e.u("docs/public"), Technique::Copy, QString());
  bad.targets   = {a, b};
  CHECK(!deploy(bad, e.state).ok);
  Target j      = target("j", e.u("docs/Public"), Technique::Junction, QString());
  Target k      = target("k", e.u("docs/Public/y"), Technique::Junction, QString());
  bad.targets   = {j, k};
  CHECK(!deploy(bad, e.state).ok);
}

// a game folder target with the game's bin inside it: each takes its own
// files, the outer one can't put any into the inner one, and what the game
// writes is dealt with by the target it is in
void testNestedInPlace()
{
  Env e = newEnv();
  put(e.u("game/bin/game.exe"), "MZ game");
  put(e.u("game/top.ini"), "users top");
  put(e.u("game/Data/x.pak"), "data");
  put(e.mod("R/Root/top.ini"), "mod top");
  put(e.mod("R/Root/Tools/t.exe"), "tool");
  put(e.mod("R/Root/bin/d.dll"), "dll");
  Plan p      = basePlan(e);
  Target root = target("root", e.u("game"), Technique::Copy, e.over + "/Root");
  root.files  = {{"top.ini", e.mod("R/Root/top.ini")},
                 {"Tools/t.exe", e.mod("R/Root/Tools/t.exe")},
                 {"bin/sneaky.dll", e.mod("R/Root/bin/d.dll")}};
  root.rules  = {{"*", NewFile::Leave}};
  Target bin  = target("bin", e.u("game/bin"), Technique::Copy, e.over + "/Root/bin");
  bin.files   = {{"d.dll", e.mod("R/Root/bin/d.dll")}};
  p.targets   = {root, bin};
  const auto before = treeOf(e.user);

  Result r = deploy(p, e.state);
  CHECK(r.ok);
  CHECK(r.failed.size() == 1);
  CHECK(get(e.u("game/top.ini")) == "mod top");
  CHECK(get(e.u("game/top.ini.mo2r-original")) == "users top");
  CHECK(get(e.u("game/Tools/t.exe")) == "tool");
  CHECK(get(e.u("game/bin/d.dll")) == "dll");
  CHECK(!exists(e.u("game/bin/sneaky.dll")));
  put(e.u("game/crash.dmp"), "dump");
  put(e.u("game/bin/new.ini"), "written by a mod");
  r = restore(e.state);
  CHECK(r.ok);
  auto expected               = before;
  expected["game/crash.dmp"] = "dump";
  CHECK(sameTree(expected, treeOf(e.user)));
  CHECK(get(e.over + "/Root/bin/new.ini") == "written by a mod");
  CHECK(!exists(e.over + "/Root/crash.dmp"));
  CHECK(!exists(e.over + "/Root/bin/d.dll"));
}

void testCopyFallback()
{
  Scenario s = scenario();
  {
    faultseam::FailImport<BOOL, LPCWSTR, LPCWSTR, LPSECURITY_ATTRIBUTES> noLinks(
        "CreateHardLinkW", nullptr, FALSE, ERROR_NOT_SAME_DEVICE);
    Result r = deploy(s.plan, s.e.state);
    CHECK(r.ok);
    CHECK(r.linked == 0);
    CHECK(r.copied == 6);
    CHECK(r.copiedForLinks == 5);
    CHECK(noLinks.failed() == 5);
  }
  CHECK(get(s.e.u("docs/Mods/a.pak")) == "pak a");
  CHECK(fileIndex(s.e.u("docs/Mods/a.pak")) != fileIndex(s.e.mod("A/Mods/a.pak")));
  CHECK(get(s.e.u("game/bin/DWrite.dll")) == "se dwrite");
  Result r = restore(s.e.state);
  CHECK(r.ok);
  CHECK(r.captured == 0);
  CHECK(sameTree(s.userBefore, treeOf(s.e.user)));
}

void testReadOnlySourceCopy()
{
  Env e = newEnv();
  put(e.mod("A/cfg.json"), "cfg");
  ::SetFileAttributesW(QDir::toNativeSeparators(e.mod("A/cfg.json")).toStdWString().c_str(),
                       FILE_ATTRIBUTE_READONLY);
  QDir().mkpath(e.u("cfg"));
  Plan p   = basePlan(e);
  Target t = target("cfg", e.u("cfg"), Technique::Copy, e.over);
  t.files  = {{"cfg.json", e.mod("A/cfg.json")}};
  p.targets = {t};
  CHECK(deploy(p, e.state).ok);
  QFile f(e.u("cfg/cfg.json"));
  CHECK(f.open(QIODevice::ReadWrite));
  f.close();
  CHECK(restore(e.state).ok);
  CHECK(!exists(e.u("cfg/cfg.json")));
  ::SetFileAttributesW(QDir::toNativeSeparators(e.mod("A/cfg.json")).toStdWString().c_str(),
                       FILE_ATTRIBUTE_NORMAL);
}

void testContainment()
{
  Env e = newEnv();
  put(e.mod("A/ok.dll"), "ok");
  put(e.base + "/outside/secret.txt", "secret");
  put(e.base + "/outside2/other.txt", "other");
  CHECK(junction(e.mod("A/linked"), e.base + "/outside"));
  QDir().mkpath(e.u("bin"));
  CHECK(junction(e.u("bin/redirect"), e.base + "/outside2"));
  const auto outsideBefore  = treeOf(e.base + "/outside");
  const auto outside2Before = treeOf(e.base + "/outside2");

  Plan p   = basePlan(e);
  Target t = target("bin", e.u("bin"), Technique::Link, e.over);
  t.files  = {{"../escape.dll", e.mod("A/ok.dll")},
              {"a/../../escape2.dll", e.mod("A/ok.dll")},
              {"C:/Windows/escape3.dll", e.mod("A/ok.dll")},
              {"x.dll:stream", e.mod("A/ok.dll")},
              {"con.dll", e.mod("A/ok.dll")},
              {"NUL", e.mod("A/ok.dll")},
              {"trail.", e.mod("A/ok.dll")},
              {"sub\\..\\..\\esc.dll", e.mod("A/ok.dll")},
              {"/abs.dll", e.mod("A/ok.dll")},
              {"fake.mo2r-original", e.mod("A/ok.dll")},
              {"secret.txt", e.mod("A/linked/secret.txt")},
              {"system.dll", "C:/Windows/System32/kernel32.dll"},
              {"redirect/into.dll", e.mod("A/ok.dll")},
              {"ok.dll", e.mod("A/ok.dll")},
              {"OK.dll", e.mod("A/ok.dll")}};
  p.targets = {t};
  Result r  = deploy(p, e.state);
  CHECK(r.ok);
  CHECK(r.failed.size() == 14);
  CHECK(r.linked == 1);
  CHECK(get(e.u("bin/ok.dll")) == "ok");
  CHECK(sameTree(outsideBefore, treeOf(e.base + "/outside")));
  CHECK(sameTree(outside2Before, treeOf(e.base + "/outside2")));
  CHECK(!exists(e.base + "/escape.dll"));
  CHECK(!exists(e.u("escape.dll")));
  CHECK(!exists(e.u("bin/secret.txt")));
  CHECK(restore(e.state).ok);
  CHECK(!exists(e.u("bin/ok.dll")));
  CHECK(isJunction(e.u("bin/redirect")));
  CHECK(sameTree(outside2Before, treeOf(e.base + "/outside2")));

  // targets that overlap MO2's folders, the mods or each other: nothing done
  auto refused = [&](const Target& bad) {
    Plan q    = basePlan(e);
    q.targets = {bad};
    Result x  = deploy(q, e.state);
    return !x.ok && !x.error.isEmpty() && !hasJournal(e.state);
  };
  CHECK(refused(target("m", e.mods + "/A", Technique::Junction, e.over)));
  CHECK(refused(target("m", e.base, Technique::Junction, e.over)));
  CHECK(refused(target("m", e.state + "/x", Technique::Junction, e.over)));
  CHECK(refused(target("m", e.u("docs"), Technique::Link, e.over)));   // holds the lock
  CHECK(refused(target("m", e.over + "/x", Technique::Link, e.over)));
  CHECK(refused(target("m", "relative/path", Technique::Link, e.over)));
  CHECK(refused(target("bad id", e.u("x"), Technique::Link, e.over)));
  CHECK(refused(target("m", "C:/", Technique::Junction, e.over)));
  Plan q    = basePlan(e);
  q.targets = {target("a", e.u("x"), Technique::Link, e.over),
               target("b", e.u("X"), Technique::Link, e.over)};
  CHECK(!deploy(q, e.state).ok);
  q.targets = {target("a", e.u("x"), Technique::Link, e.over),
               target("a", e.u("z"), Technique::Link, e.over)};
  CHECK(!deploy(q, e.state).ok);
  // without source roots every file is refused
  Plan noRoots        = p;
  noRoots.sourceRoots = {};
  noRoots.targets[0].files = {{"ok.dll", e.mod("A/ok.dll")}};
  r = deploy(noRoots, e.state);
  CHECK(r.failed.size() == 1);
  CHECK(!exists(e.u("bin/ok.dll")));
  CHECK(restore(e.state).ok);
}

void testUsersFolderIsJunction()
{
  // the user keeps Mods on another drive through a junction of their own
  Env e = newEnv();
  put(e.base + "/elsewhere/users.pak", "users");
  CHECK(junction(e.u("Mods"), e.base + "/elsewhere"));
  put(e.mod("A/a.pak"), "a");
  Plan p   = basePlan(e);
  Target t = target("mods", e.u("Mods"), Technique::Junction, e.over);
  t.files  = {{"a.pak", e.mod("A/a.pak")}};
  p.targets = {t};
  CHECK(deploy(p, e.state).ok);
  CHECK(get(e.u("Mods/a.pak")) == "a");
  CHECK(get(e.base + "/elsewhere/users.pak") == "users");
  CHECK(!exists(e.base + "/elsewhere/a.pak"));
  CHECK(restore(e.state).ok);
  QString to;
  CHECK(isJunction(e.u("Mods"), &to));
  CHECK(to.compare(e.base + "/elsewhere", Qt::CaseInsensitive) == 0);
  CHECK(get(e.u("Mods/users.pak")) == "users");
}

// Overwrite on another drive than the game: what the game made is copied there, and the
// original goes, also when it is read-only. Older Windows leave a read-only or held
// original where it was and say it moved: `leaves` does that here
void overwriteOnAnotherDrive(bool leaves)
{
  std::unique_ptr<faultseam::FailImport<BOOL, LPCWSTR, LPCWSTR, DWORD>> old;
  if (leaves) {
    old = std::make_unique<faultseam::FailImport<BOOL, LPCWSTR, LPCWSTR, DWORD>>(
        "MoveFileExW", nullptr, TRUE, ERROR_SUCCESS,
        [](LPCWSTR from, LPCWSTR to, DWORD flags) {
          return (flags & MOVEFILE_COPY_ALLOWED) != 0 && faultseam::nameHas(from, L".pak") &&
                 ::CopyFileW(from, to, TRUE);
        });
  }
  Env e             = newEnv();
  const QString own = e.base.left(1).toUpper();
  QString other;
  for (const QString& folder :
       {QDir::tempPath(), qEnvironmentVariable("PUBLIC"), QStringLiteral("D:/")}) {
    if (!folder.isEmpty() && folder.left(1).toUpper() != own &&
        QFileInfo(folder).isWritable()) {
      other = folder + "/mo2r-deploy-test-" + QString::number(::GetCurrentProcessId());
      break;
    }
  }
  if (other.isEmpty()) {
    printf("only one drive here: Overwrite on another one isn't tested\n");
    return;
  }
  const auto attributes = [](const QString& path, DWORD value) {
    return ::SetFileAttributesW(reinterpret_cast<const wchar_t*>(path.utf16()), value);
  };
  QDir().mkpath(other);
  put(e.mod("A/a.pak"), "a");
  Plan p        = basePlan(e);
  p.sourceRoots = {e.mods, other};
  Target t      = target("mods", e.u("Mods"), Technique::Junction, other + "/Mods");
  t.files       = {{"a.pak", e.mod("A/a.pak")}};
  p.targets     = {t};
  CHECK(deploy(p, e.state).ok);
  put(e.u("Mods/new.pak"), "new");
  put(e.u("Mods/held.pak"), "held");
  CHECK(attributes(e.u("Mods/new.pak"), FILE_ATTRIBUTE_READONLY));
  CHECK(attributes(e.u("Mods/held.pak"), FILE_ATTRIBUTE_READONLY));
  // one that is open can be read but not removed yet: it waits, in one place only
  HANDLE h = ::CreateFileW(reinterpret_cast<const wchar_t*>(e.u("Mods/held.pak").utf16()),
                           GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0,
                           nullptr);
  CHECK(h != INVALID_HANDLE_VALUE);
  CHECK(!restore(e.state).ok);
  CHECK(!exists(other + "/Mods/held.pak"));
  ::CloseHandle(h);
  CHECK(restore(e.state).ok);
  CHECK(!hasJournal(e.state));
  CHECK(get(other + "/Mods/new.pak") == "new");
  CHECK(get(other + "/Mods/held.pak") == "held");
  CHECK(!exists(e.u("Mods/new.pak")));
  CHECK(!exists(e.u("Mods/held.pak")));
  attributes(other + "/Mods/new.pak", FILE_ATTRIBUTE_NORMAL);
  attributes(other + "/Mods/held.pak", FILE_ATTRIBUTE_NORMAL);
  QDir(other).removeRecursively();
}

void testOverwriteOnAnotherDrive()
{
  overwriteOnAnotherDrive(false);
  overwriteOnAnotherDrive(true);
}

void testLock()
{
  Scenario s = scenario();
  const QString otherState = s.e.base + "/instance2/deploy/game";
  Plan other               = s.plan;
  other.owner              = "Other instance";
  CHECK(deploy(s.plan, s.e.state).ok);
  const auto deployed = treeOf(s.e.user);
  Result r            = deploy(other, otherState);
  CHECK(!r.ok);
  CHECK(r.busy);
  CHECK(r.error.contains("Test instance"));
  CHECK(!hasJournal(otherState));
  CHECK(sameTree(deployed, treeOf(s.e.user)));
  QString holder;
  CHECK(lockOwner(s.e.lock, &holder) == "Test instance");
  CHECK(restore(s.e.state).ok);
  CHECK(sameTree(s.userBefore, treeOf(s.e.user)));
  CHECK(deploy(other, otherState).ok);
  CHECK(lockOwner(s.e.lock) == "Other instance");
  CHECK(restore(otherState).ok);
  // a lock left by an owner with no deployment is taken over
  put(s.e.lock, QJsonDocument(QJsonObject{{"owner", "Gone"}, {"stateDir", s.e.base + "/gone"}})
                    .toJson());
  CHECK(deploy(s.plan, s.e.state).ok);
  CHECK(lockOwner(s.e.lock) == "Test instance");
  CHECK(restore(s.e.state).ok);
  CHECK(sameTree(s.userBefore, treeOf(s.e.user)));
}

Plan changedPlan(const Scenario& s)
{
  // a.pak goes, c.pak comes, b.pak's source changes; bin loses the DLL that
  // replaced the user's and gets its program; cfg becomes a link target; se is dropped; a new
  // target appears
  Plan p = s.plan;
  put(s.e.mod("A/Mods/c.pak"), "pak c");
  p.targets[0].files = {{"sub/b.pak", s.e.mod("A/Mods/sub/b.pak")},
                        {"c.pak", s.e.mod("A/Mods/c.pak")}};
  put(s.e.mod("D/bin/game.exe"), "MZ patched");
  p.targets[1].files = {{"NativeMods/cam.dll", s.e.mod("B/bin/NativeMods/cam.dll")},
                        {"game.exe", s.e.mod("D/bin/game.exe")}};
  p.targets[2].technique = Technique::Link;
  p.targets.pop_back();
  Target extra = target("extra", s.e.u("docs/Extra"), Technique::Junction, s.e.over);
  put(s.e.mod("D/e.txt"), "extra");
  extra.files = {{"e.txt", s.e.mod("D/e.txt")}};
  p.targets.push_back(extra);
  return p;
}

void testIncremental()
{
  Scenario s   = scenario();
  const Env& e = s.e;
  CHECK(deploy(s.plan, e.state).ok);
  Result r = deploy(s.plan, e.state);
  CHECK(r.ok);
  CHECK(r.unchanged);
  CHECK(r.changes == 0);

  Plan p = changedPlan(s);
  put(e.mod("A/Mods/sub/b.pak"), "pak b, version 2");
  r = deploy(p, e.state);
  CHECK(r.ok);
  CHECK(!r.unchanged);
  CHECK(r.changes > 0);
  CHECK(!exists(e.u("docs/Mods/a.pak")));
  CHECK(get(e.u("docs/Mods/c.pak")) == "pak c");
  CHECK(get(e.u("docs/Mods/sub/b.pak")) == "pak b, version 2");
  CHECK(get(e.u("game/bin/DWrite.dll")) == "users dwrite");
  CHECK(!exists(e.u("game/bin/DWrite.dll.mo2r-original")));
  CHECK(get(e.u("game/bin/NativeMods/cam.dll")) == "cam");
  CHECK(fileIndex(e.u("docs/config/mcm.json")) == fileIndex(e.mod("C/config/mcm.json")));
  CHECK(!exists(e.u("docs/new")));
  CHECK(get(e.u("docs/Extra/e.txt")) == "extra");
  CHECK(deploy(p, e.state).unchanged);

  // while a program it started runs, only the same plan is accepted
  const auto start = processCreated(::GetCurrentProcess());
  CHECK(start > 0);
  CHECK(!addProcess(e.state, ::GetCurrentProcessId(), 0));
  CHECK(!addProcess(e.state, 0, start));
  CHECK(addProcess(e.state, ::GetCurrentProcessId(), start - 1));
  CHECK(!programsRunning(e.state));
  CHECK(addProcess(e.state, ::GetCurrentProcessId()));
  CHECK(programsRunning(e.state));
  CHECK(deploy(p, e.state).unchanged);
  r = deploy(s.plan, e.state);
  CHECK(!r.ok && r.busy);
  r = restore(e.state);
  CHECK(!r.ok && r.busy);
  CHECK(hasJournal(e.state));
  r = restore(e.state, true);
  CHECK(r.ok);
  CHECK(sameTree(s.userBefore, treeOf(e.user)));
  CHECK(!programsRunning(e.state));
}

void testInUse()
{
  Scenario s   = scenario();
  const Env& e = s.e;
  CHECK(deploy(s.plan, e.state).ok);
  // the copy is open without delete sharing, as a game holding its config
  HANDLE h = ::CreateFileW(QDir::toNativeSeparators(e.u("docs/config/mcm.json")).toStdWString().c_str(),
                           GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
  CHECK(h != INVALID_HANDLE_VALUE);
  Result r = restore(e.state);
  CHECK(!r.ok);
  CHECK(r.pending == 1);
  CHECK(hasJournal(e.state));
  ::CloseHandle(h);
  r = restore(e.state);
  CHECK(r.ok);
  CHECK(sameTree(s.userBefore, treeOf(e.user)));
}

void testConflictKeepsBoth()
{
  Scenario s   = scenario();
  const Env& e = s.e;
  CHECK(deploy(s.plan, e.state).ok);
  // something removes the junction and makes a Mods of its own
  CHECK(::RemoveDirectoryW(QDir::toNativeSeparators(e.u("docs/Mods")).toStdWString().c_str()));
  put(e.u("docs/Mods/other.pak"), "someone else's");
  Result r = restore(e.state);
  CHECK(r.ok);
  CHECK(r.conflicts.size() == 1);
  CHECK(get(e.u("docs/Mods/other.pak")) == "someone else's");
  CHECK(get(e.u("docs/Mods.mo2r-original/mine.pak")) == "users pak");
  CHECK(sameTree(s.modsBefore, treeOf(e.mods)));
}

void testTornJournal()
{
  Scenario s = scenario();
  CHECK(deploy(s.plan, s.e.state).ok);
  QFile j(journalPath(s.e.state));
  CHECK(j.open(QIODevice::Append));
  j.write("{\"op\":\"aside\",\"id\":\"mods\",\"fr");
  j.close();
  Result r = restore(s.e.state);
  CHECK(r.ok);
  CHECK(sameTree(s.userBefore, treeOf(s.e.user)));
}

void testOverwriteNeverWrittenOver()
{
  Env e = newEnv();
  put(e.mod("A/a.pak"), "a");
  put(e.over + "/new.txt", "already in overwrite");
  Plan p   = basePlan(e);
  Target t = target("mods", e.u("Mods"), Technique::Junction, e.over);
  t.files  = {{"a.pak", e.mod("A/a.pak")}};
  p.targets = {t};
  CHECK(deploy(p, e.state).ok);
  put(e.u("Mods/new.txt"), "written by the game");
  Result r = restore(e.state);
  CHECK(r.ok);
  CHECK(get(e.over + "/new.txt") == "written by the game");
  bool keptOld = false;
  for (const QString& d : QDir(e.state + "/replaced").entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
    keptOld = keptOld || get(e.state + "/replaced/" + d + "/mods/new.txt") == "already in overwrite";
  }
  CHECK(keptOld);
}

// ---- a crash at every step

int countSteps(const std::function<void()>& run)
{
  g_steps = 0;
  setStepHook([](const QString&) {
    ++g_steps;
  });
  run();
  const int n = g_steps;
  disarm();
  return n;
}

void testCrashDuringDeploy()
{
  int total = 0;
  {
    Scenario s = scenario();
    total      = countSteps([&] {
      CHECK(deploy(s.plan, s.e.state).ok);
    });
    CHECK(restore(s.e.state).ok);
  }
  CHECK(total > 20);
  int bad = 0;
  for (int at = 1; at <= total; ++at) {
    Scenario s = scenario();
    armCrash(at);
    bool crashed = false;
    try {
      deploy(s.plan, s.e.state);
    } catch (const Crash&) {
      crashed = true;
    }
    disarm();
    // the next start
    const Result r = restore(s.e.state);
    const bool ok  = crashed && r.ok && !hasJournal(s.e.state) && !exists(s.e.lock) &&
                    treeOf(s.e.user) == s.userBefore && treeOf(s.e.mods) == s.modsBefore;
    if (!ok) {
      ++bad;
      std::printf("  deploy crash at step %d: crashed %d, restored %d\n", at, crashed, r.ok);
      showDiff(s.userBefore, treeOf(s.e.user));
    }
  }
  CHECK(bad == 0);
  std::printf("deploy: crash at each of %d steps\n", total);
}

void testCrashDuringRestore()
{
  int total = 0;
  std::map<QString, QByteArray> expectedUser, expectedOver;
  {
    Scenario s = scenario();
    CHECK(deploy(s.plan, s.e.state).ok);
    play(s.e);
    total = countSteps([&] {
      CHECK(restore(s.e.state).ok);
    });
    expectedUser = treeOf(s.e.user);
    expectedOver = treeOf(s.e.over);
  }
  CHECK(total > 20);
  int bad = 0;
  for (int at = 1; at <= total; ++at) {
    Scenario s = scenario();
    CHECK(deploy(s.plan, s.e.state).ok);
    play(s.e);
    armCrash(at);
    bool crashed = false;
    try {
      restore(s.e.state);
    } catch (const Crash&) {
      crashed = true;
    }
    disarm();
    const Result r = restore(s.e.state);
    const bool ok  = crashed && r.ok && !hasJournal(s.e.state) && !exists(s.e.lock) &&
                    treeOf(s.e.user) == expectedUser && treeOf(s.e.over) == expectedOver &&
                    treeOf(s.e.mods) == s.modsBefore;
    if (!ok) {
      ++bad;
      std::printf("  restore crash at step %d: crashed %d, restored %d\n", at, crashed, r.ok);
      showDiff(expectedUser, treeOf(s.e.user));
      showDiff(expectedOver, treeOf(s.e.over));
    }
  }
  CHECK(bad == 0);
  std::printf("restore: crash at each of %d steps\n", total);
}

// a power cut: the journal keeps only what reached the disk (the lines up to
// its last flush), whatever step it came at. Restoring then gives the user's
// files back as they were and puts nothing of theirs in Overwrite; a deploy cut
// may only leave mod files MO2 added where nothing was (unrecorded)
qint64 g_flushed = 0;

void armPowerCut(int at, const QString& state)
{
  armCrash(at);
  g_flushed = 0;
  setFlushHook([state] {
    g_flushed = QFileInfo(journalPath(state)).size();
  });
}

void cutPower(const QString& state)
{
  setFlushHook({});
  QFile f(journalPath(state));
  if (f.exists()) {
    CHECK(f.resize(g_flushed));
  }
}

void testPowerCut()
{
  int deploySteps = 0, restoreSteps = 0;
  std::map<QString, QByteArray> expectedUser, expectedOver;
  {
    Scenario s  = scenario();
    deploySteps = countSteps([&] {
      CHECK(deploy(s.plan, s.e.state).ok);
    });
    play(s.e);
    restoreSteps = countSteps([&] {
      CHECK(restore(s.e.state).ok);
    });
    expectedUser = treeOf(s.e.user);
    expectedOver = treeOf(s.e.over);
  }
  int bad = 0;
  for (int at = 1; at <= deploySteps; ++at) {
    Scenario s = scenario();
    armPowerCut(at, s.e.state);
    try {
      deploy(s.plan, s.e.state);
    } catch (const Crash&) {
    }
    disarm();
    cutPower(s.e.state);
    const Result r = restore(s.e.state);
    // every file of the user's is back, unchanged, and nothing of MO2's is
    // left: the snapshot lists what was about to be placed
    const auto now = treeOf(s.e.user);
    const bool ok  = r.ok && !hasJournal(s.e.state) && treeOf(s.e.mods) == s.modsBefore &&
                    now == s.userBefore;
    if (!ok) {
      ++bad;
      std::printf("  power cut in deploy at step %d: restored %d\n", at, r.ok);
      showDiff(s.userBefore, now);
    }
  }
  for (int at = 1; at <= restoreSteps; ++at) {
    Scenario s = scenario();
    CHECK(deploy(s.plan, s.e.state).ok);
    play(s.e);
    armPowerCut(at, s.e.state);
    try {
      restore(s.e.state);
    } catch (const Crash&) {
    }
    disarm();
    cutPower(s.e.state);
    const Result r = restore(s.e.state);
    const bool ok  = r.ok && !hasJournal(s.e.state) && treeOf(s.e.user) == expectedUser &&
                    treeOf(s.e.over) == expectedOver && treeOf(s.e.mods) == s.modsBefore;
    if (!ok) {
      ++bad;
      std::printf("  power cut in restore at step %d: restored %d\n", at, r.ok);
      showDiff(expectedUser, treeOf(s.e.user));
      showDiff(expectedOver, treeOf(s.e.over));
    }
  }
  CHECK(bad == 0);
  std::printf("power cut: at each of %d deploy and %d restore steps\n", deploySteps, restoreSteps);
}

void testCrashDuringChange()
{
  int total = 0;
  {
    Scenario s = scenario();
    CHECK(deploy(s.plan, s.e.state).ok);
    const Plan p = changedPlan(s);
    total        = countSteps([&] {
      CHECK(deploy(p, s.e.state).ok);
    });
    CHECK(restore(s.e.state).ok);
  }
  CHECK(total > 10);
  int bad = 0;
  for (int at = 1; at <= total; ++at) {
    Scenario s = scenario();
    CHECK(deploy(s.plan, s.e.state).ok);
    const Plan p = changedPlan(s);
    armCrash(at);
    bool crashed = false;
    try {
      deploy(p, s.e.state);
    } catch (const Crash&) {
      crashed = true;
    }
    disarm();
    const Result r = restore(s.e.state);
    // changedPlan added mods files: compare the user's side only
    const bool ok = crashed && r.ok && !hasJournal(s.e.state) && !exists(s.e.lock) &&
                    treeOf(s.e.user) == s.userBefore;
    if (!ok) {
      ++bad;
      std::printf("  change crash at step %d: crashed %d, restored %d\n", at, crashed, r.ok);
      showDiff(s.userBefore, treeOf(s.e.user));
    }
  }
  CHECK(bad == 0);
  std::printf("change: crash at each of %d steps\n", total);
}

// a second run takes what the prepared folders kept; what changed is
// placed again, what went is taken out, and a file MO2 didn't put there is
// moved aside, never deleted
void testPreparedKept()
{
  Scenario s   = scenario();
  const Env& e = s.e;
  CHECK(deploy(s.plan, e.state).ok);
  CHECK(restore(e.state).ok);
  Result r = deploy(s.plan, e.state);
  CHECK(r.ok);
  CHECK(r.reused == 3);
  // only the in-place targets' files were placed again
  CHECK(r.linked == 2);
  CHECK(r.copied == 1);
  CHECK(get(e.u("docs/Mods/sub/b.pak")) == "pak b");
  CHECK(restore(e.state).ok);
  CHECK(sameTree(s.userBefore, treeOf(e.user)));

  // b.pak replaced by a new file, a.pak gone from the plan, c.pak new, and a
  // stranger in the prepared folder
  QFile::remove(e.mod("A/Mods/sub/b.pak"));
  put(e.mod("A/Mods/sub/b.pak"), "pak b, version 2");
  put(e.mod("A/Mods/c.pak"), "pak c");
  put(e.state + "/prepared/mods/stranger.pak", "not MO2's");
  Plan p = s.plan;
  p.targets[0].files = {{"sub/b.pak", e.mod("A/Mods/sub/b.pak")},
                        {"c.pak", e.mod("A/Mods/c.pak")}};
  r = deploy(p, e.state);
  CHECK(r.ok);
  CHECK(r.reused == 1);
  CHECK(get(e.u("docs/Mods/sub/b.pak")) == "pak b, version 2");
  CHECK(fileIndex(e.u("docs/Mods/sub/b.pak")) == fileIndex(e.mod("A/Mods/sub/b.pak")));
  CHECK(get(e.u("docs/Mods/c.pak")) == "pak c");
  CHECK(!exists(e.u("docs/Mods/a.pak")));
  CHECK(!exists(e.u("docs/Mods/stranger.pak")));
  CHECK(get(e.mod("A/Mods/a.pak")) == "pak a");
  QStringList stale = QDir(e.state + "/stale").entryList(QDir::Dirs | QDir::NoDotAndDotDot);
  CHECK(stale.size() == 1);
  CHECK(!stale.isEmpty() && get(e.state + "/stale/" + stale[0] + "/stranger.pak") == "not MO2's");
  CHECK(restore(e.state).ok);
  CHECK(sameTree(s.userBefore, treeOf(e.user)));
  CHECK(treeOf(e.over).count("mods/stranger.pak") == 0);

  // copies (no hard links) are kept too, by size and time
  Scenario c = scenario();
  {
    faultseam::FailImport<BOOL, LPCWSTR, LPCWSTR, LPSECURITY_ATTRIBUTES> noLinks(
        "CreateHardLinkW", nullptr, FALSE, ERROR_NOT_SAME_DEVICE);
    CHECK(deploy(c.plan, c.e.state).ok);
    CHECK(restore(c.e.state).ok);
    r = deploy(c.plan, c.e.state);
    CHECK(r.ok);
    CHECK(r.reused == 3);
    CHECK(r.copied == 3);
    CHECK(restore(c.e.state).ok);
    // a copy the game wrote to isn't kept: it went to Overwrite
    r = deploy(c.plan, c.e.state);
    put(c.e.u("docs/Mods/a.pak"), "pak a, changed by the game");
    r = restore(c.e.state);
    CHECK(r.ok);
    CHECK(get(c.e.over + "/Mods/a.pak") == "pak a, changed by the game");
    r = deploy(c.plan, c.e.state);
    CHECK(r.reused == 2);
    CHECK(get(c.e.u("docs/Mods/a.pak")) == "pak a");
    CHECK(restore(c.e.state).ok);
  }
  CHECK(sameTree(c.userBefore, treeOf(c.e.user)));
}

// a crash at every step of a deployment that starts from kept prepared
// folders and changes them, then a restore and a clean deploy
void testCrashDuringKeptDeploy()
{
  auto changed = [](Scenario& s) {
    QFile::remove(s.e.mod("A/Mods/sub/b.pak"));
    put(s.e.mod("A/Mods/sub/b.pak"), "pak b, version 2");
    put(s.e.mod("A/Mods/c.pak"), "pak c");
    Plan p             = s.plan;
    p.targets[0].files = {{"sub/b.pak", s.e.mod("A/Mods/sub/b.pak")},
                          {"c.pak", s.e.mod("A/Mods/c.pak")}};
    return p;
  };
  int total = 0;
  {
    Scenario s = scenario();
    CHECK(deploy(s.plan, s.e.state).ok);
    CHECK(restore(s.e.state).ok);
    const Plan p = changed(s);
    total        = countSteps([&] {
      CHECK(deploy(p, s.e.state).ok);
    });
    CHECK(restore(s.e.state).ok);
  }
  CHECK(total > 10);
  int bad = 0;
  for (int at = 1; at <= total; ++at) {
    Scenario s = scenario();
    CHECK(deploy(s.plan, s.e.state).ok);
    CHECK(restore(s.e.state).ok);
    const Plan p = changed(s);
    armCrash(at);
    bool crashed = false;
    try {
      deploy(p, s.e.state);
    } catch (const Crash&) {
      crashed = true;
    }
    disarm();
    const Result r = restore(s.e.state);
    bool ok = crashed && r.ok && !hasJournal(s.e.state) && !exists(s.e.lock) &&
              treeOf(s.e.user) == s.userBefore;
    // nothing of the mods' went to Overwrite, and the next run is right
    const auto over = treeOf(s.e.over);
    ok = ok && over.count("mods/a.pak") == 0 && over.count("mods/c.pak") == 0 &&
         over.count("mods/sub/b.pak") == 0;
    const Result again = deploy(p, s.e.state);
    ok = ok && again.ok && get(s.e.u("docs/Mods/sub/b.pak")) == "pak b, version 2" &&
         get(s.e.u("docs/Mods/c.pak")) == "pak c" && !exists(s.e.u("docs/Mods/a.pak"));
    ok = ok && restore(s.e.state).ok && treeOf(s.e.user) == s.userBefore;
    if (!ok) {
      ++bad;
      std::printf("  kept deploy crash at step %d: crashed %d, restored %d\n", at, crashed, r.ok);
      showDiff(s.userBefore, treeOf(s.e.user));
    }
  }
  CHECK(bad == 0);
  std::printf("kept deploy: crash at each of %d steps\n", total);
}

// where junctions can't be made (Wine without reparse points, as Proton runs
// MO2 on Linux) the folder links are directory symbolic links; Windows makes
// those only in developer mode or as an administrator, else this is skipped
void testSymlinkFallback()
{
  Scenario s   = scenario();
  const Env& e = s.e;
  setNoJunctions(true);
  Result r = deploy(s.plan, e.state);
  setNoJunctions(false);
  if (!r.ok) {
    CHECK(r.error.contains("junction"));
    CHECK(sameTree(s.userBefore, treeOf(e.user)));
    std::printf("symbolic links: not allowed here, skipped\n");
    return;
  }
  QString to;
  CHECK(isJunction(e.u("docs/Mods"), &to));
  CHECK(to.compare(e.state + "/prepared/mods", Qt::CaseInsensitive) == 0);
  CHECK(get(e.u("docs/Mods/a.pak")) == "pak a");
  play(e);
  r = restore(e.state);
  CHECK(r.ok);
  CHECK(!isJunction(e.u("docs/Mods")));
  CHECK(get(e.u("docs/Mods/mine.pak")) == "users pak");
  CHECK(get(e.over + "/Mods/manager.pak") == "installed by the game");
  std::printf("symbolic links: deployed and given back\n");
}

// a crash cut short, then a deploy: it gives back first, then deploys
void testDeployAfterCrash()
{
  Scenario s = scenario();
  armCrash(12);
  try {
    deploy(s.plan, s.e.state);
  } catch (const Crash&) {
  }
  disarm();
  Result r = deploy(s.plan, s.e.state);
  CHECK(r.ok);
  CHECK(get(s.e.u("docs/Mods/a.pak")) == "pak a");
  CHECK(restore(s.e.state).ok);
  CHECK(sameTree(s.userBefore, treeOf(s.e.user)));
}

}  // namespace

// <folder> --bench: a deployment the size of a large BG3 list (281 hard links
// in a junction's folder and in place, 80 copies, 68 new folders), deployed
// and given back five times; prints the times in ms
int bench()
{
  Env e = newEnv();
  for (int i = 0; i < 220; ++i) {
    put(e.mod(QString("M%1/Mods/p%2.pak").arg(i % 40).arg(i)), QByteArray(4096, 'p'));
  }
  for (int i = 0; i < 61; ++i) {
    put(e.mod(QString("L/Data/Public/f%1/x%2.lsx").arg(i % 34).arg(i)), "loose");
  }
  for (int i = 0; i < 80; ++i) {
    put(e.mod(QString("B/bin/NativeMods/d%1/n%2.dll").arg(i % 34).arg(i)), QByteArray(2048, 'd'));
  }
  put(e.u("game/bin/bg3.exe"), "game");
  for (int i = 0; i < 4; ++i) {
    put(e.u(QString("game/bin/NativeMods/d%1/n%1.dll").arg(i)), "users");
  }
  QDir().mkpath(e.u("game/Data"));
  Plan p   = basePlan(e);
  Target m = target("mods", e.u("docs/Mods"), Technique::Junction, e.over + "/Mods");
  for (int i = 0; i < 220; ++i) {
    m.files.push_back({QString("p%1.pak").arg(i), e.mod(QString("M%1/Mods/p%2.pak").arg(i % 40).arg(i))});
  }
  Target d = target("data", e.u("game/Data"), Technique::Link, e.over + "/Data");
  for (int i = 0; i < 61; ++i) {
    d.files.push_back({QString("Public/f%1/x%2.lsx").arg(i % 34).arg(i),
                       e.mod(QString("L/Data/Public/f%1/x%2.lsx").arg(i % 34).arg(i))});
  }
  Target b = target("bin", e.u("game/bin"), Technique::Copy, e.over + "/Root/bin");
  for (int i = 0; i < 80; ++i) {
    b.files.push_back({QString("NativeMods/d%1/n%2.dll").arg(i % 34).arg(i),
                       e.mod(QString("B/bin/NativeMods/d%1/n%2.dll").arg(i % 34).arg(i))});
  }
  p.targets = {m, d, b};
  const auto before = treeOf(e.user);
  QElapsedTimer t;
  for (int round = 0; round < 5; ++round) {
    t.start();
    const Result r = deploy(p, e.state);
    const qint64 dep = t.elapsed();
    t.start();
    const Result back = restore(e.state);
    const qint64 res = t.elapsed();
    std::printf("bench: deploy %lld ms (%d linked, %d copied, %d aside, %d kept from the last run), "
                "give back %lld ms%s\n",
                dep, r.linked, r.copied, r.setAside, r.reused, res,
                r.ok && back.ok ? "" : " FAILED");
  }
  CHECK(sameTree(before, treeOf(e.user)));
  return failed == 0 ? 0 : 1;
}

// Steam updated the game while it was deployed (a crash left the deployment
// in place): what appeared in its folders stays, a game file put where a mod's
// was stays, and the original that place held (the game's file before the
// update) is collected, never put back over the new one, nor in Overwrite
void testGameUpdatedWhileDeployed()
{
  Scenario s = scenario();
  Env& e     = s.e;
  s.plan.updateMarkers = {e.u("game/bin/game.exe")};
  CHECK(deploy(s.plan, e.state).ok);
  put(e.u("game/bin/game.exe"), "MZ game, updated");
  put(e.u("game/bin/newgame.dll"), "new in the update");
  CHECK(::DeleteFileW(QDir::toNativeSeparators(e.u("game/bin/DWrite.dll")).toStdWString().c_str()));
  put(e.u("game/bin/DWrite.dll"), "the update's dwrite");
  Result r;
  {
    // the user's own file, open when it is taken to where it is kept
    Held held(e.u("game/bin/DWrite.dll.mo2r-original"));
    CHECK(!restore(e.state).ok);
  }
  r = restore(e.state);
  CHECK(r.ok);
  CHECK(get(e.u("game/bin/newgame.dll")) == "new in the update");
  CHECK(get(e.u("game/bin/DWrite.dll")) == "the update's dwrite");
  CHECK(!exists(e.u("game/bin/DWrite.dll.mo2r-original")));
  CHECK(!exists(e.u("game/bin/NativeMods/cam.dll")));
  CHECK(!exists(e.over + "/Root/bin/newgame.dll"));
  CHECK(!exists(e.over + "/Root/bin/DWrite.dll"));
  CHECK(get(e.mod("B/bin/DWrite.dll")) == "se dwrite");
  bool collected = false;
  std::map<QString, QByteArray> kept = treeOf(e.state + "/collected");
  for (const auto& [path, bytes] : kept) {
    collected = collected || bytes == "users dwrite";
  }
  CHECK(collected);
  // without an update the same new file is mod output, as before
  Scenario t = scenario();
  t.plan.updateMarkers = {t.e.u("game/bin/game.exe")};
  CHECK(deploy(t.plan, t.e.state).ok);
  put(t.e.u("game/bin/newgame.dll"), "written by a mod");
  {
    // a game file nobody can look at just then doesn't mean an update
    Unread unread(L"user\\game\\bin\\game.exe");
    CHECK(restore(t.e.state).ok);
    CHECK(unread.failed() > 0);
  }
  CHECK(!exists(t.e.u("game/bin/newgame.dll")));
  CHECK(get(t.e.over + "/Root/bin/newgame.dll") == "written by a mod");
}

// a damaged line in the middle of the journal (a write that failed and
// couldn't be taken back): the records keep their own numbers
void testDamagedJournalLine()
{
  Scenario s = scenario();
  CHECK(deploy(s.plan, s.e.state).ok);
  QFile j(journalPath(s.e.state));
  CHECK(j.open(QIODevice::ReadOnly));
  QList<QByteArray> lines = j.readAll().split('\n');
  j.close();
  CHECK(lines.size() > 4);
  lines.insert(2, "{\"op\":\"aside\",\"id\":\"bi");
  CHECK(j.open(QIODevice::WriteOnly | QIODevice::Truncate));
  j.write(lines.join('\n'));
  j.close();
  Result r = restore(s.e.state);
  CHECK(r.ok);
  CHECK(sameTree(s.userBefore, treeOf(s.e.user)));
  CHECK(treeOf(s.e.mods) == s.modsBefore);
}

// a mod's file replaced by another of the same size and time (a reinstall
// whose archive keeps its times) is placed again
void testSameSizeAndTimeSourceReplaced()
{
  Env e = newEnv();
  put(e.mod("A/a.pak"), "pak a");
  put(e.mod("A/bin/x.dll"), "dll a");
  Plan p   = basePlan(e);
  Target t = target("mods", e.u("Mods"), Technique::Junction, e.over + "/Mods");
  t.files  = {{"a.pak", e.mod("A/a.pak")}};
  Target b = target("bin", e.u("bin"), Technique::Copy, e.over + "/bin");
  b.files  = {{"x.dll", e.mod("A/bin/x.dll")}};
  QDir().mkpath(e.u("bin"));
  p.targets = {t, b};
  CHECK(deploy(p, e.state).ok);
  const QDateTime when = QFileInfo(e.mod("A/a.pak")).lastModified();
  const QDateTime dllWhen = QFileInfo(e.mod("A/bin/x.dll")).lastModified();
  for (const auto& [path, bytes, at] :
       {std::tuple{e.mod("A/a.pak"), QByteArray("pak A"), when},
        std::tuple{e.mod("A/bin/x.dll"), QByteArray("dll A"), dllWhen}}) {
    CHECK(::DeleteFileW(QDir::toNativeSeparators(path).toStdWString().c_str()));
    put(path, bytes);
    QFile f(path);
    CHECK(f.open(QIODevice::ReadWrite));
    CHECK(f.setFileTime(at, QFileDevice::FileModificationTime));
    f.close();
  }
  // a change while deployed
  CHECK(deploy(p, e.state).ok);
  CHECK(get(e.u("Mods/a.pak")) == "pak A");
  CHECK(get(e.u("bin/x.dll")) == "dll A");
  CHECK(restore(e.state).ok);
}

// a folder the game makes in an in-place target goes with what it holds; one
// the user had stays, empty or not; a mod's settings written back unchanged
// leave nothing in replaced
void testGameMadeFolders()
{
  Env e = newEnv();
  put(e.mod("A/cfg/a.json"), "a");
  QDir().mkpath(e.u("cfg/empty"));
  put(e.u("cfg/mine/keep.txt"), "mine");
  put(e.over + "/cfg/same/s.json", "same settings");
  Plan p   = basePlan(e);
  Target t = target("cfg", e.u("cfg"), Technique::Copy, e.over + "/cfg");
  t.files  = {{"a.json", e.mod("A/cfg/a.json")}};
  p.targets = {t};
  CHECK(deploy(p, e.state).ok);
  put(e.u("cfg/new/deep/n.json"), "made by a mod");
  put(e.u("cfg/mine/sub/x.json"), "in the user's folder");
  put(e.u("cfg/same/s.json"), "same settings");
  CHECK(restore(e.state).ok);
  CHECK(!exists(e.u("cfg/new")));
  CHECK(!exists(e.u("cfg/same")));
  CHECK(!exists(e.u("cfg/mine/sub")));
  CHECK(QFileInfo(e.u("cfg/empty")).isDir());
  CHECK(get(e.u("cfg/mine/keep.txt")) == "mine");
  CHECK(get(e.over + "/cfg/new/deep/n.json") == "made by a mod");
  CHECK(get(e.over + "/cfg/mine/sub/x.json") == "in the user's folder");
  CHECK(get(e.over + "/cfg/same/s.json") == "same settings");
  CHECK(treeOf(e.state + "/replaced").empty());
}

// a folder of the user's that can't be listed when the mods are put in place: what it
// holds isn't known, so nothing of it is taken away as if the game had made it
void testFolderThatCantBeListed()
{
  Env e = newEnv();
  put(e.mod("A/cfg/a.json"), "a");
  put(e.u("cfg/closed/keep.txt"), "mine");
  put(e.u("cfg/closed/sub/keep.txt"), "mine too");
  Plan p    = basePlan(e);
  Target t  = target("cfg", e.u("cfg"), Technique::Copy, e.over + "/cfg");
  t.files   = {{"a.json", e.mod("A/cfg/a.json")}};
  p.targets = {t};
  const QString closed = QDir::toNativeSeparators(e.u("cfg/closed"));
  CHECK(QProcess::execute("icacls", {closed, "/deny", "*S-1-1-0:(RD)"}) == 0);
  CHECK(QDir(closed).entryList(QDir::AllEntries | QDir::NoDotAndDotDot).isEmpty());
  CHECK(deploy(p, e.state).ok);
  CHECK(QProcess::execute("icacls", {closed, "/remove:d", "*S-1-1-0"}) == 0);
  put(e.u("cfg/new.json"), "made by the game");
  CHECK(restore(e.state).ok);
  CHECK(get(e.u("cfg/closed/keep.txt")) == "mine");
  CHECK(get(e.u("cfg/closed/sub/keep.txt")) == "mine too");
  CHECK(!exists(e.over + "/cfg/closed"));
  CHECK(get(e.over + "/cfg/new.json") == "made by the game");
}

// ---- a Windows call that fails, each of them once

// every file's contents below these folders, wherever they are now
QList<QByteArray> contentsBelow(const QStringList& roots)
{
  QList<QByteArray> all;
  for (const QString& root : roots) {
    for (const auto& [name, bytes] : treeOf(root)) {
      all.append(bytes);
    }
  }
  return all;
}

// the Nth call `module` makes to `function` fails, for each N until none is left to
// fail, in a deployment, in a change of one and in a restore after a game run. The next
// restore then has the user's folders as they were, the mods untouched, and everything
// the game wrote somewhere
template <class R, class... Args>
int failEach(const char* function, R result, DWORD error,
             std::type_identity_t<std::function<bool(Args...)>> when = {})
{
  using Fault      = faultseam::FailImport<R, Args...>;
  const QList<QByteArray> written = {"cache", "installed by the game", "temp", "new log",
                                     "nml log", "db", "written by the SE",
                                     "mcm changed by the game", "se log"};
  int bad = 0, calls = 0;
  for (const int scene : {0, 1, 2}) {
    for (int at = 1; at < 2000; ++at) {
      Scenario s = scenario();
      Plan plan  = s.plan;
      if (scene > 0) {
        CHECK(deploy(s.plan, s.e.state).ok);
      }
      if (scene == 1) {
        plan         = changedPlan(s);
        s.modsBefore = treeOf(s.e.mods);
      } else if (scene == 2) {
        play(s.e);
      }
      int seen = 0, hit = 0;
      {
        Fault fault(function, nullptr, result, error, [&](Args... args) {
          return (!when || when(args...)) && ++seen == at;
        });
        if (scene == 2) {
          restore(s.e.state);
        } else {
          deploy(plan, s.e.state);
        }
        hit = fault.failed();
      }
      const Result r = restore(s.e.state);
      bool ok   = r.ok && !hasJournal(s.e.state) && treeOf(s.e.mods) == s.modsBefore;
      auto user = treeOf(s.e.user);
      // a lock with no deployment behind it is taken over, and an empty folder is only
      // untidy: they may stay when Windows refused to delete them
      const QByteArray name(function);
      if (name == "DeleteFileW") {
        user.erase("docs/deploy.lock");
      } else if (name == "RemoveDirectoryW") {
        std::erase_if(user, [](const auto& entry) {
          return entry.second == "<empty>";
        });
      }
      ok = ok && user.find("docs/deploy.lock") == user.end();
      if (scene < 2) {
        ok = ok && user == s.userBefore;
      } else {
        for (const auto& [name, bytes] : s.userBefore) {
          const auto found = user.find(name);
          ok = ok && found != user.end() && found->second == bytes;
        }
        const auto everything = contentsBelow({s.e.base});
        for (const QByteArray& bytes : written) {
          ok = ok && everything.contains(bytes);
        }
      }
      if (!ok) {
        ++bad;
        std::printf("  %s (error %lu) failing at call %d of scene %d: restored %d %s\n",
                    function, error, at, scene, r.ok, qUtf8Printable(r.error));
        showDiff(s.userBefore, user);
      }
      QDir(s.e.base).removeRecursively();
      if (hit == 0) {
        calls += at - 1;
        break;
      }
    }
  }
  std::printf("%s (error %lu): each of %d calls failed once\n", function, error, calls);
  CHECK(calls > 0);
  return bad;
}

void testEachCallFails()
{
  int bad = 0;
  for (const DWORD error : {DWORD(ERROR_ACCESS_DENIED), DWORD(ERROR_SHARING_VIOLATION)}) {
    bad += failEach<HANDLE, LPCWSTR, DWORD, DWORD, LPSECURITY_ATTRIBUTES, DWORD, DWORD, HANDLE>(
        "CreateFileW", INVALID_HANDLE_VALUE, error);
    bad += failEach<BOOL, LPCWSTR, LPCWSTR, DWORD>("MoveFileExW", FALSE, error);
    bad += failEach<BOOL, LPCWSTR>("DeleteFileW", FALSE, error);
    bad += failEach<BOOL, LPCWSTR>("RemoveDirectoryW", FALSE, error);
  }
  bad += failEach<BOOL, LPCWSTR, LPSECURITY_ATTRIBUTES>("CreateDirectoryW", FALSE,
                                                        ERROR_DISK_FULL);
  bad += failEach<BOOL, LPCWSTR, LPCWSTR, BOOL>("CopyFileW", FALSE, ERROR_DISK_FULL);
  bad += failEach<BOOL, LPCWSTR, LPCWSTR, LPSECURITY_ATTRIBUTES>("CreateHardLinkW", FALSE,
                                                                 ERROR_DISK_FULL);
  bad += failEach<BOOL, HANDLE>("FlushFileBuffers", FALSE, ERROR_DISK_FULL,
                                [](HANDLE) { return true; });
  bad += failEach<BOOL, HANDLE, LPCVOID, DWORD, LPDWORD, LPOVERLAPPED>("WriteFile", FALSE,
                                                                       ERROR_DISK_FULL);
  bad += failEach<BOOL, HANDLE, LPVOID, DWORD, LPDWORD, LPOVERLAPPED>("ReadFile", FALSE,
                                                                      ERROR_CRC);
  bad += failEach<DWORD, HANDLE, LPWSTR, DWORD, DWORD>("GetFinalPathNameByHandleW", 0,
                                                       ERROR_ACCESS_DENIED);
  bad += failEach<BOOL, HANDLE, DWORD, LPVOID, DWORD, LPVOID, DWORD, LPDWORD, LPOVERLAPPED>(
      "DeviceIoControl", FALSE, ERROR_ACCESS_DENIED);
  CHECK(bad == 0);
}

// what stands where a file or folder should go, names already taken, and sources that
// aren't files
void testInTheWay()
{
  Env e = newEnv();
  put(e.mod("A/a.dll"), "a");
  put(e.mod("A/real.dll"), "real");
  put(e.u("bin/a.dll"), "users");
  put(e.u("bin/a.dll.mo2r-original"), "users own copy");
  put(e.u("bin/a.dll.mo2r-original2"), "and another");
  put(e.u("bin/folder.dll/keep.txt"), "a folder");
  put(e.u("bin/plain"), "a file");
  const auto before = treeOf(e.user);
  Plan p    = basePlan(e);
  Target t  = target("bin", e.u("bin"), Technique::Link, e.over);
  t.files   = {{"a.dll", e.mod("A/a.dll")},
               {"folder.dll", e.mod("A/a.dll")},
               {"plain/x.dll", e.mod("A/a.dll")},
               {"gone.dll", e.mod("A/gone.dll")},
               {"dir.dll", e.mods + "/A"}};
  const bool linked = ::CreateSymbolicLinkW(
      QDir::toNativeSeparators(e.mod("A/link.dll")).toStdWString().c_str(),
      QDir::toNativeSeparators(e.mod("A/real.dll")).toStdWString().c_str(),
      SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE);
  if (linked) {
    t.files.push_back({"link.dll", e.mod("A/link.dll")});
  }
  p.targets = {t};
  Result r  = deploy(p, e.state);
  CHECK(r.ok);
  CHECK(r.failed.size() == (linked ? 5 : 4));
  CHECK(get(e.u("bin/a.dll")) == "a");
  CHECK(get(e.u("bin/a.dll.mo2r-original3")) == "users");
  CHECK(restore(e.state).ok);
  CHECK(sameTree(before, treeOf(e.user)));

  // a target that is a file, a folder that can't be, a state or a lock that isn't a path
  auto refused = [&](const Plan& q, const QString& state) {
    const Result x = deploy(q, state);
    const bool ok  = !x.ok && !x.error.isEmpty() && !hasJournal(state);
    return ok && treeOf(e.user) == before;
  };
  Plan q    = p;
  q.targets = {target("bin", e.u("bin/plain"), Technique::Link, e.over)};
  CHECK(refused(q, e.state));
  QString none;
  for (char c = 'Z'; c > 'D' && none.isEmpty(); --c) {
    if (!QFileInfo::exists(QString(c) + ":/")) {
      none = QString(c) + ":/nowhere/bin";
    }
  }
  q.targets = {target("bin", none, Technique::Link, e.over)};
  CHECK(none.isEmpty() || refused(q, e.state));
  q.targets = {target("mods", none, Technique::Junction, e.over)};
  CHECK(none.isEmpty() || refused(q, e.state));
  CHECK(refused(p, "relative/state"));
  q          = p;
  q.lockFile = "lock";
  CHECK(refused(q, e.state));
  q.lockFile = none;
  CHECK(none.isEmpty() || refused(q, e.state));
  // no journal where the state can't be a folder
  put(e.base + "/file", "x");
  CHECK(refused(p, e.base + "/file/game"));
  CHECK(!addProcess(e.state + "/none", ::GetCurrentProcessId()));
  CHECK(!isJunction(e.u("bin")));
}

// the same size and not the same bytes, and the same file where Overwrite has a folder
// that is a link; the journal with numbers out of their place
void testOddJournal()
{
  Scenario s = scenario();
  CHECK(deploy(s.plan, s.e.state).ok);
  QFile j(journalPath(s.e.state));
  CHECK(j.open(QIODevice::ReadOnly));
  QList<QByteArray> lines = j.readAll().split('\n');
  j.close();
  CHECK(lines.size() > 6);
  // a line without its number, the line of a placed file gone and one written twice
  const auto item = std::find_if(lines.begin(), lines.end(), [](const QByteArray& line) {
    return line.contains("\"op\":\"item\"") && line.contains("cam.dll");
  });
  CHECK(item != lines.end());
  lines.erase(item);
  lines.insert(1, "{\"op\":\"item\",\"id\":\"bin\",\"seq\":-1}");
  lines.append(lines[2]);
  CHECK(j.open(QIODevice::WriteOnly | QIODevice::Truncate));
  j.write(lines.join('\n') + "\n");
  j.close();
  // the file without its line is MO2's all the same; while it is held, or can't be
  // looked at, it waits
  {
    Held held(s.e.u("game/bin/NativeMods/cam.dll"));
    CHECK(!restore(s.e.state).ok);
  }
  {
    Unread unread(L"user\\game\\bin\\NativeMods\\cam.dll");
    CHECK(!restore(s.e.state).ok);
    CHECK(unread.failed() > 0);
  }
  CHECK(restore(s.e.state).ok);
  CHECK(sameTree(s.userBefore, treeOf(s.e.user)));
  CHECK(treeOf(s.e.mods) == s.modsBefore);

  // the line that says what a folder is has gone: what the game changed there is kept
  // in the state's folder, since nobody knows where else
  Scenario lost = scenario();
  CHECK(deploy(lost.plan, lost.e.state).ok);
  put(lost.e.u("docs/config/mcm.json"), "mcm changed by the game");
  QFile k(journalPath(lost.e.state));
  CHECK(k.open(QIODevice::ReadOnly));
  lines = k.readAll().split('\n');
  k.close();
  lines.removeIf([](const QByteArray& line) {
    return line.contains("\"op\":\"target\"") && line.contains("\"cfg\"");
  });
  CHECK(k.open(QIODevice::WriteOnly | QIODevice::Truncate));
  k.write(lines.join('\n'));
  k.close();
  CHECK(restore(lost.e.state).ok);
  CHECK(sameTree(lost.userBefore, treeOf(lost.e.user)));
  CHECK(contentsBelow({lost.e.state + "/collected"}).contains("mcm changed by the game"));

  // a journal that says nothing was begun: it is given back, and the deployment goes on
  Scenario odd = scenario();
  put(journalPath(odd.e.state), "{\"op\":\"mkdir\",\"id\":\"\",\"path\":\"C:/mo2r none\",\"seq\":0}\n");
  CHECK(deploy(odd.plan, odd.e.state).ok);
  CHECK(restore(odd.e.state).ok);
  CHECK(sameTree(odd.userBefore, treeOf(odd.e.user)));

  // a program that ended isn't running, whoever has its number now
  Scenario ended = scenario();
  CHECK(deploy(ended.plan, ended.e.state).ok);
  QProcess gone;
  gone.start("cmd.exe", {"/c", "exit"});
  CHECK(gone.waitForStarted());
  const auto pid = static_cast<unsigned long>(gone.processId());
  addProcess(ended.e.state, pid);
  CHECK(gone.waitForFinished());
  CHECK(!programsRunning(ended.e.state));
  // a number nobody has, and a program that doesn't say when it started
  CHECK(addProcess(ended.e.state, 0xFFFFFFF0));
  {
    faultseam::FailImport<BOOL, HANDLE, LPFILETIME, LPFILETIME, LPFILETIME, LPFILETIME> noTimes(
        "GetProcessTimes", nullptr, FALSE, ERROR_ACCESS_DENIED);
    CHECK(addProcess(ended.e.state, ::GetCurrentProcessId()));
    CHECK(noTimes.failed() == 1);
  }
  CHECK(!programsRunning(ended.e.state));
  CHECK(restore(ended.e.state).ok);
}

// files and folders held, changed or put in the way while the mods are in place
void testHeldAndChanged()
{
  // a deployment cut short: with its program still running nothing is done, and while a
  // file of it is held neither
  const auto cutShort = [](const Scenario& x) {
    setStepHook([&](const QString& step) {
      if (step == "placed" && exists(x.e.u("game/bin/DWrite.dll.mo2r-original"))) {
        throw Crash{};
      }
    });
    bool crashed = false;
    try {
      deploy(x.plan, x.e.state);
    } catch (const Crash&) {
      crashed = true;
    }
    disarm();
    return crashed;
  };
  Scenario s = scenario();
  CHECK(cutShort(s));
  CHECK(exists(s.e.u("game/bin/DWrite.dll.mo2r-original")));
  Scenario running = scenario();
  CHECK(cutShort(running));
  CHECK(addProcess(running.e.state, ::GetCurrentProcessId()));
  Result r = deploy(running.plan, running.e.state);
  CHECK(!r.ok && r.busy);
  CHECK(restore(running.e.state, true).ok);
  CHECK(sameTree(running.userBefore, treeOf(running.e.user)));
  {
    Held held(s.e.u("game/bin/DWrite.dll.mo2r-original"));
    r = deploy(s.plan, s.e.state);
    CHECK(!r.ok && r.pending == 1);
  }
  CHECK(restore(s.e.state).ok);
  CHECK(sameTree(s.userBefore, treeOf(s.e.user)));

  // a lock left by nobody that can't be taken out
  put(s.e.lock, "not a lock");
  {
    Held held(s.e.lock);
    r = deploy(s.plan, s.e.state);
    CHECK(!r.ok && r.error.contains("deploy.lock"));
  }
  CHECK(QFile::remove(s.e.lock));
  // a file where the folder of a junction's mods goes
  QDir(s.e.state + "/prepared/mods").removeRecursively();
  put(s.e.state + "/prepared/mods", "in the way");
  r = deploy(s.plan, s.e.state);
  CHECK(!r.ok && !r.error.isEmpty());
  CHECK(QFile::remove(s.e.state + "/prepared/mods"));
  CHECK(sameTree(s.userBefore, treeOf(s.e.user)));

  // what the last run kept and isn't wanted, held: it can't be taken out, and the
  // deployment goes on
  CHECK(deploy(s.plan, s.e.state).ok);
  CHECK(restore(s.e.state).ok);
  Plan fewer             = s.plan;
  fewer.targets[0].files = {{"sub/b.pak", s.e.mod("A/Mods/sub/b.pak")}};
  {
    Held held(s.e.state + "/prepared/mods/a.pak");
    CHECK(deploy(fewer, s.e.state).ok);
  }
  CHECK(get(s.e.u("docs/Mods/sub/b.pak")) == "pak b");
  // a new mod file where the game wrote one it has open: that file waits
  put(s.e.mod("A/Mods/late.pak"), "late");
  put(s.e.u("docs/Mods/late.pak"), "the game's");
  Plan more = fewer;
  more.targets[0].files.push_back({"late.pak", s.e.mod("A/Mods/late.pak")});
  {
    Held held(s.e.u("docs/Mods/late.pak"));
    r = deploy(more, s.e.state);
    CHECK(r.failed.size() == 1 && r.failed[0].contains("late.pak"));
    CHECK(get(s.e.u("docs/Mods/late.pak")) == "the game's");
  }
  CHECK(restore(s.e.state).ok);
  CHECK(sameTree(s.userBefore, treeOf(s.e.user)));
  CHECK(get(s.e.over + "/Mods/late.pak") == "the game's");

  // what a game run may leave: a deployed file made read-only, one whose place a folder
  // took, a link, files Overwrite had already, and a file the rules leave where the user
  // has another
  Scenario t = scenario();
  put(t.e.u("docs/Mods/LevelCache/cache.bin"), "users cache");
  put(t.e.over + "/config/same.json", "same");
  put(t.e.over + "/config/other.json", "AAAA");
  t.userBefore = treeOf(t.e.user);
  CHECK(deploy(t.plan, t.e.state).ok);
  play(t.e);
  CHECK(::SetFileAttributesW(
      QDir::toNativeSeparators(t.e.u("docs/config/mcm.json")).toStdWString().c_str(),
      FILE_ATTRIBUTE_READONLY));
  CHECK(QFile::remove(t.e.u("game/bin/NativeMods/cam.dll")));
  put(t.e.u("game/bin/NativeMods/cam.dll/inside.txt"), "a folder now");
  put(t.e.base + "/elsewhere/far.txt", "far");
  CHECK(junction(t.e.u("game/bin/link"), t.e.base + "/elsewhere"));
  put(t.e.u("docs/config/same.json"), "same");
  put(t.e.u("docs/config/other.json"), "BBBB");
  for (int i = 0; i < 8; ++i) {
    put(t.e.u("docs/config/many/%1.json").arg(i), "x");
  }
  // (each is reached once the ones before it are done)
  for (const QString& path : {t.e.u("docs/config/many/7.json"), t.e.over + "/config/other.json",
                              t.e.over + "/config/same.json"}) {
    Held held(path);
    CHECK(!restore(t.e.state).ok);
  }
  {
    // a deployed file nobody can look at isn't taken for the game's
    Unread unread(L"prepared\\mods\\sub\\b.pak");
    restore(t.e.state);
  }
  r = restore(t.e.state);
  CHECK(r.ok);
  CHECK(get(t.e.u("docs/Mods/LevelCache/cache.bin")) == "users cache");
  CHECK(get(t.e.over + "/config/same.json") == "same");
  CHECK(get(t.e.over + "/config/other.json") == "BBBB");
  CHECK(contentsBelow({t.e.state + "/replaced"}).contains("AAAA"));
  CHECK(contentsBelow({t.e.state + "/collected"}).contains("cache"));
  CHECK(get(t.e.over + "/config/mcm.json") == "mcm changed by the game");
  CHECK(get(t.e.base + "/elsewhere/far.txt") == "far");
  CHECK(!exists(t.e.u("game/bin/link")));
  CHECK(contentsBelow({t.e.base}).contains("a folder now"));
  for (const auto& [name, bytes] : t.userBefore) {
    const auto user = treeOf(t.e.user);
    CHECK(user.contains(name) && user.at(name) == bytes);
  }

  // a copy made read-only and not changed goes; one that can't be placed, whose original
  // can't go back either, waits
  Scenario ro = scenario();
  CHECK(deploy(ro.plan, ro.e.state).ok);
  CHECK(::SetFileAttributesW(
      QDir::toNativeSeparators(ro.e.u("docs/config/mcm.json")).toStdWString().c_str(),
      FILE_ATTRIBUTE_READONLY));
  CHECK(restore(ro.e.state).ok);
  CHECK(sameTree(ro.userBefore, treeOf(ro.e.user)));
  {
    faultseam::FailImport<BOOL, LPCWSTR, LPCWSTR, LPSECURITY_ATTRIBUTES> noLink(
        "CreateHardLinkW", nullptr, FALSE, ERROR_DISK_FULL,
        [](LPCWSTR to, LPCWSTR, LPSECURITY_ATTRIBUTES) {
          return faultseam::nameHas(to, L"DWrite.dll");
        });
    faultseam::FailImport<BOOL, LPCWSTR, LPCWSTR, DWORD> noMove(
        "MoveFileExW", nullptr, FALSE, ERROR_SHARING_VIOLATION,
        [](LPCWSTR from, LPCWSTR, DWORD) {
          return faultseam::nameHas(from, L"DWrite.dll.mo2r-original");
        });
    r = deploy(ro.plan, ro.e.state);
    CHECK(!r.ok && hasJournal(ro.e.state));
  }
  CHECK(restore(ro.e.state).ok);
  CHECK(sameTree(ro.userBefore, treeOf(ro.e.user)));

  // a game and mods reached through the network
  Scenario net        = scenario();
  const auto onTheNet = [](QString path) {
    return path.replace(0, 2, "//localhost/" + path.left(1) + "$");
  };
  CHECK(!isJunction("//localhost/mo2r none/folder"));
  CHECK(!isJunction("//?/" + net.e.user));
  CHECK(!isJunction("//?/Volume{mo2r-none}/folder"));
  if (exists(onTheNet(net.e.user))) {
    Plan p        = net.plan;
    p.lockFile    = onTheNet(p.lockFile);
    p.sourceRoots = {onTheNet(net.e.mods), onTheNet(net.e.over)};
    p.targets     = {p.targets[1], p.targets[2]};
    for (Target& x : p.targets) {
      x.path       = onTheNet(x.path);
      x.captureDir = onTheNet(x.captureDir);
      for (auto& f : x.files) {
        f.source = onTheNet(f.source);
      }
    }
    CHECK(deploy(p, net.e.state).ok);
    CHECK(get(net.e.u("game/bin/DWrite.dll")) == "se dwrite");
    CHECK(get(net.e.u("docs/config/mcm.json")) == "mcm settings");
    CHECK(restore(net.e.state).ok);
    CHECK(sameTree(net.userBefore, treeOf(net.e.user)));
  } else {
    std::printf("no access to this drive through the network: that isn't tested\n");
  }

  // a kind of link MO2 doesn't know (as OneDrive's) isn't a junction
  Env e = newEnv();
  QDir().mkpath(e.u("cloud"));
  HANDLE h = ::CreateFileW(QDir::toNativeSeparators(e.u("cloud")).toStdWString().c_str(),
                           GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
                           FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, nullptr);
  REPARSE_GUID_DATA_BUFFER data = {};
  data.ReparseTag               = 0x1234;
  data.ReparseDataLength        = 4;
  data.ReparseGuid              = {0x2d1f0c31, 0x7a11, 0x4c7e, {1, 2, 3, 4, 5, 6, 7, 8}};
  DWORD done                    = 0;
  CHECK(::DeviceIoControl(h, FSCTL_SET_REPARSE_POINT, &data,
                          REPARSE_GUID_DATA_BUFFER_HEADER_SIZE + 4, nullptr, 0, &done, nullptr));
  ::CloseHandle(h);
  CHECK(!isJunction(e.u("cloud")));
  ::RemoveDirectoryW(QDir::toNativeSeparators(e.u("cloud")).toStdWString().c_str());

  // where neither a junction nor a symbolic link can be made, the folder stays the user's
  Scenario n = scenario();
  {
    faultseam::FailImport<BOOLEAN, LPCWSTR, LPCWSTR, DWORD> noLinks(
        "CreateSymbolicLinkW", nullptr, FALSE, ERROR_PRIVILEGE_NOT_HELD);
    setNoJunctions(true);
    r = deploy(n.plan, n.e.state);
    setNoJunctions(false);
    CHECK(noLinks.failed() > 0);
  }
  CHECK(!r.ok && r.error.contains("junction"));
  CHECK(sameTree(n.userBefore, treeOf(n.e.user)));
}

// a shell that runs with the backup privilege on (Git Bash's does) hands it down, and with
// it no folder is closed to anyone
void withoutBackupPrivilege()
{
  HANDLE token = nullptr;
  CHECK(::OpenProcessToken(::GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES, &token));
  for (const wchar_t* name : {L"SeBackupPrivilege", L"SeRestorePrivilege"}) {
    TOKEN_PRIVILEGES off = {1};
    ::LookupPrivilegeValueW(nullptr, name, &off.Privileges[0].Luid);
    ::AdjustTokenPrivileges(token, FALSE, &off, 0, nullptr, nullptr);
  }
  ::CloseHandle(token);
}

int main(int argc, char* argv[])
{
  if (argc < 2) {
    std::printf("usage: deployengine_test <empty work folder>\n");
    return 2;
  }
  g_root = QDir::fromNativeSeparators(QString::fromLocal8Bit(argv[1]));
  QDir(g_root).removeRecursively();
  QDir().mkpath(g_root);
  RootCopy::setLogger([](bool, const QString&) {});
  withoutBackupPrivilege();
  if (argc > 2 && QString(argv[2]) == "--bench") {
    return bench();
  }

  testJunctionRoundTrip();
  testModifiedThroughLink();
  testCopyFallback();
  testNestedJunction();
  testNestedInPlace();
  testReadOnlySourceCopy();
  testContainment();
  testUsersFolderIsJunction();
  testOverwriteOnAnotherDrive();
  testLock();
  testIncremental();
  testInUse();
  testConflictKeepsBoth();
  testTornJournal();
  testOverwriteNeverWrittenOver();
  testDeployAfterCrash();
  testPreparedKept();
  testSymlinkFallback();
  testCrashDuringKeptDeploy();
  testCrashDuringDeploy();
  testCrashDuringRestore();
  testCrashDuringChange();
  testPowerCut();
  testGameUpdatedWhileDeployed();
  testDamagedJournalLine();
  testSameSizeAndTimeSourceReplaced();
  testGameMadeFolders();
  testFolderThatCantBeListed();
  testInTheWay();
  testOddJournal();
  testHeldAndChanged();
  testEachCallFails();

  std::printf("deployengine_test: %d passed, %d failed\n", passed, failed);
  return failed == 0 ? 0 : 1;
}
