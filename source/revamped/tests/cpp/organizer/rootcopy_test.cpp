// MO2 Revamped: tests for the Root copy fallback (not shipped): deploy, restore,
// settleConflicts, the other instances' state folders, the hash cache, the
// "are programs running" decision and the PE and string helpers
// (rootcopy.cpp), on folders made for each case. rootlaunch_test covers the
// launch planning that calls them.
// Build and run: run.ps1 in this folder.
#include "rootcopy.h"

#include "../fault_seam.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QString>

#include <atomic>
#include <cstdio>
#include <thread>
#include <functional>
#include <vector>

#include <windows.h>

#include <sddl.h>

using namespace RootCopy;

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
QStringList g_log;

bool logged(const QString& part)
{
  for (const QString& m : g_log) {
    if (m.contains(part)) {
      return true;
    }
  }
  return false;
}

struct Env
{
  QString game, state, over, mods;
  QString mod(const QString& name) const { return mods + "/" + name; }
};

Env newEnv()
{
  const QString base = g_root + "/c" + QString::number(++g_case);
  Env e{base + "/game", base + "/state", base + "/overwrite", base + "/mods"};
  QDir().mkpath(e.game);
  QDir().mkpath(e.mods);
  g_log.clear();
  return e;
}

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
  return QFileInfo::exists(path);
}

// the rights of a folder, as an SDDL list
bool setRights(const QString& path, const wchar_t* sddl)
{
  PSECURITY_DESCRIPTOR sd = nullptr;
  if (!::ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl, SDDL_REVISION_1,
                                                              &sd, nullptr)) {
    return false;
  }
  const bool ok =
      ::SetFileSecurityW(QDir::toNativeSeparators(path).toStdWString().c_str(),
                         DACL_SECURITY_INFORMATION, sd) != FALSE;
  ::LocalFree(sd);
  return ok;
}

File file(const QString& rel, const QString& source)
{
  return File{rel, source, "test"};
}

QByteArray sha(const QByteArray& b)
{
  return QCryptographicHash::hash(b, QCryptographicHash::Sha256).toHex();
}

QJsonObject manifestOf(const QString& state)
{
  QFile f(manifestPath(state));
  return f.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(f.readAll()).object()
                                     : QJsonObject();
}

void editManifest(const QString& state, const std::function<void(QJsonObject&, QJsonArray&)>& fn)
{
  QJsonObject o  = manifestOf(state);
  QJsonArray arr = o.value("files").toArray();
  fn(o, arr);
  o.insert("files", arr);
  QFile f(manifestPath(state));
  (void)f.open(QIODevice::WriteOnly | QIODevice::Truncate);
  f.write(QJsonDocument(o).toJson());
}

void setState(const QString& state, int i, const QString& value)
{
  editManifest(state, [&](QJsonObject&, QJsonArray& a) {
    QJsonObject e = a.at(i).toObject();
    e.insert("state", value);
    a.replace(i, e);
  });
}

// a handle on a file that nothing else can open
HANDLE lockFile(const QString& path, DWORD share = 0)
{
  const std::wstring p = QDir::toNativeSeparators(path).toStdWString();
  return ::CreateFileW(p.c_str(), GENERIC_READ, share, nullptr, OPEN_EXISTING, 0, nullptr);
}

void testBasic()
{
  Env e = newEnv();
  put(e.mod("a.dll"), "MODA");
  put(e.mod("b.ini"), "MODB");

  CHECK(deploy({}, e.game, e.state, e.over).copied == 0);

  auto r = deploy({file("bin/a.dll", e.mod("a.dll")), file("b.ini", e.mod("b.ini"))}, e.game,
                  e.state, e.over);
  CHECK(r.copied == 2 && r.backedUp == 0 && r.failed == 0 && r.error.isEmpty());
  CHECK(get(e.game + "/bin/a.dll") == "MODA" && get(e.game + "/b.ini") == "MODB");
  CHECK(hasManifest(e.state) && QFileInfo(manifestPath(e.state)).isFile());
  const QJsonObject m = manifestOf(e.state);
  CHECK(m.value("files").toArray().size() == 2);
  CHECK(m.value("files").toArray().at(0).toObject().value("state") == "copied");
  CHECK(m.value("dirs").toArray().size() == 1 && m.value("dirs").toArray().at(0) == "bin");
  CHECK(m.value("gameDir").toString() == e.game);
  // no stray temporary files
  CHECK(!exists(e.game + "/bin/.a.dll.mo2r-part"));

  auto back = restore(e.state);
  CHECK(back.removed == 2 && back.restored == 0 && back.conflicts == 0 && back.pending == 0);
  CHECK(!exists(e.game + "/bin/a.dll") && !exists(e.game + "/b.ini"));
  CHECK(!exists(e.game + "/bin"));  // the folder the copy made goes too
  CHECK(!hasManifest(e.state) && !exists(e.state));
  CHECK(logged("is as it was"));

  // nothing to restore
  auto none = restore(e.state);
  CHECK(none.removed == 0 && none.error.isEmpty());
}

void testBackups()
{
  Env e = newEnv();
  put(e.mod("a.dll"), "MODA");
  put(e.mod("same.dll"), "SAME");
  put(e.game + "/bin/a.dll", "ORIG");
  put(e.game + "/same.dll", "SAME");

  auto r = deploy({file("bin/a.dll", e.mod("a.dll")), file("same.dll", e.mod("same.dll"))},
                  e.game, e.state, e.over);
  CHECK(r.backedUp == 1 && r.copied == 1 && r.failed == 0);
  CHECK(get(e.game + "/bin/a.dll") == "MODA");
  CHECK(get(e.state + "/files/bin/a.dll") == "ORIG");
  CHECK(logged("already the same"));
  // the folder existed: not listed
  CHECK(manifestOf(e.state).value("dirs").toArray().isEmpty());

  auto back = restore(e.state);
  CHECK(back.removed == 1 && back.restored == 1);
  CHECK(get(e.game + "/bin/a.dll") == "ORIG" && get(e.game + "/same.dll") == "SAME");
  CHECK(!exists(e.state));
  CHECK(exists(e.game + "/bin"));
}

void testSkippedEntries()
{
  Env e = newEnv();
  put(e.mod("a.dll"), "MODA");
  const QString src = e.mod("a.dll");

  // not a place in the game folder, or the same one twice
  auto r = deploy({file("", src), file(".", src), file("../out.dll", src), file("C:/abs.dll", src),
                   file("ok.dll", src), file("OK.dll", src), file("sub/../ok2.dll", src)},
                  e.game, e.state, e.over);
  CHECK(r.copied == 2 && r.failed == 0);
  CHECK(exists(e.game + "/ok.dll") && exists(e.game + "/ok2.dll"));
  CHECK(!exists(e.game + "/../out.dll"));

  // a source that isn't there
  Env f  = newEnv();
  auto q = deploy({file("x.dll", f.mod("missing.dll"))}, f.game, f.state, f.over);
  CHECK(q.failed == 1 && q.failedFiles == QStringList({"x.dll"}) && q.copied == 0);
  CHECK(!hasManifest(f.state) && logged("can't read"));

  // a game folder that can't be written to
  Env g  = newEnv();
  put(g.mod("a.dll"), "A");
  auto n = deploy({file("a.dll", g.mod("a.dll"))}, g.game + "/nope", g.state, g.over);
  CHECK(n.notWritable && n.copied == 0 && logged("can't be written"));
  CHECK(!gameDirWritable(g.game + "/nope") && gameDirWritable(g.game));
  put(g.game + "/afile", "x");
  CHECK(!gameDirWritable(g.game + "/afile"));
  CHECK(!exists(g.game + "/.mo2r-rootcopy-test"));

  // the game's file can't be read: not copied
  Env h = newEnv();
  put(h.mod("a.dll"), "A");
  put(h.game + "/a.dll", "G");
  HANDLE lock = lockFile(h.game + "/a.dll");
  auto lk     = deploy({file("a.dll", h.mod("a.dll"))}, h.game, h.state, h.over);
  CHECK(lk.failed == 1 && lk.copied == 0 && logged("can't read the game's"));
  if (lock != INVALID_HANDLE_VALUE) {
    ::CloseHandle(lock);
  }
  CHECK(get(h.game + "/a.dll") == "G");

  // a copy that can't be made: a folder that is a file
  Env i = newEnv();
  put(i.mod("a.dll"), "A");
  put(i.game + "/sub", "i am a file");
  auto fl = deploy({file("sub/a.dll", i.mod("a.dll"))}, i.game, i.state, i.over);
  CHECK(fl.failed == 1 && fl.copied == 0 && logged("can't copy"));
  CHECK(manifestOf(i.state).value("files").toArray().isEmpty());
  auto fb = restore(i.state);
  CHECK(fb.removed == 0 && !hasManifest(i.state));
  CHECK(get(i.game + "/sub") == "i am a file");
}

void testAddToManifest()
{
  Env e = newEnv();
  put(e.mod("a.dll"), "MODA");
  put(e.mod("a2.dll"), "MODA2");
  put(e.mod("b.dll"), "MODB");

  CHECK(deploy({file("a.dll", e.mod("a.dll"))}, e.game, e.state, e.over).copied == 1);

  // a second program starts while the first runs: only what the manifest lacks
  auto r = deploy({file("a.dll", e.mod("a.dll")), file("b.dll", e.mod("b.dll"))}, e.game, e.state,
                  e.over);
  CHECK(r.copied == 1 && r.failed == 0);
  CHECK(manifestOf(e.state).value("files").toArray().size() == 2);

  // the same file from another source stays as it is
  g_log.clear();
  r = deploy({file("a.dll", e.mod("a2.dll"))}, e.game, e.state, e.over);
  CHECK(r.copied == 0 && get(e.game + "/a.dll") == "MODA" && logged("from another file"));

  auto back = restore(e.state);
  CHECK(back.removed == 2 && !exists(e.state));

  // the manifest is for another game folder
  Env f = newEnv();
  put(f.mod("a.dll"), "A");
  CHECK(deploy({file("a.dll", f.mod("a.dll"))}, f.game, f.state, f.over).copied == 1);
  QDir().mkpath(f.game + "2");
  auto other = deploy({file("c.dll", f.mod("a.dll"))}, f.game + "2", f.state, f.over);
  CHECK(other.copied == 0 && other.error.contains("another game folder"));
  CHECK(!exists(f.game + "2/c.dll"));

  // a manifest that can't be read
  put(manifestPath(f.state), "{ not json");
  auto bad = deploy({file("c.dll", f.mod("a.dll"))}, f.game, f.state, f.over);
  CHECK(bad.copied == 0 && bad.error.contains("can't be read"));
  auto rb = restore(f.state);
  CHECK(rb.error.contains("can't be read"));
  put(manifestPath(f.state), "[1, 2]");
  CHECK(restore(f.state).error.contains("can't be read"));
}

void testRestoreChangedFiles()
{
  // a setting the program changed goes to Overwrite
  {
    Env e = newEnv();
    put(e.mod("enb.ini"), "MOD");
    deploy({file("enb.ini", e.mod("enb.ini"))}, e.game, e.state, e.over);
    put(e.game + "/enb.ini", "CHANGED");
    auto r = restore(e.state);
    CHECK(r.kept == 1 && r.removed == 0 && r.conflicts == 0);
    CHECK(get(e.over + "/enb.ini") == "CHANGED" && !exists(e.game + "/enb.ini"));
    CHECK(!hasManifest(e.state));
  }
  // the same where the game had a file: the game's comes back
  {
    Env e = newEnv();
    put(e.mod("enb.ini"), "MOD");
    put(e.game + "/enb.ini", "ORIG");
    deploy({file("enb.ini", e.mod("enb.ini"))}, e.game, e.state, e.over);
    put(e.game + "/enb.ini", "CHANGED");
    auto r = restore(e.state);
    CHECK(r.kept == 1 && r.restored == 1 && r.conflicts == 0);
    CHECK(get(e.over + "/enb.ini") == "CHANGED" && get(e.game + "/enb.ini") == "ORIG");
    CHECK(!hasManifest(e.state));
  }
  // a program that was changed isn't a setting: left, with a conflict
  {
    Env e = newEnv();
    put(e.mod("a.dll"), "MOD");
    deploy({file("a.dll", e.mod("a.dll"))}, e.game, e.state, e.over);
    put(e.game + "/a.dll", "CHANGED");
    auto r = restore(e.state);
    CHECK(r.conflicts == 1 && r.conflictFiles.size() == 1 && r.removed == 0);
    CHECK(get(e.game + "/a.dll") == "CHANGED" && hasManifest(e.state));
    CHECK(manifestOf(e.state).value("files").toArray().size() == 1);
    CHECK(logged("neither the copied file nor the game's"));
    CHECK(!exists(e.over));
    // once nothing runs, the entry is settled and dropped
    CHECK(settleConflicts(e.state) == 1);
    CHECK(!hasManifest(e.state) && get(e.game + "/a.dll") == "CHANGED");
    CHECK(settleConflicts(e.state) == 0);
  }
  // the same with a backup: the game's own file is kept for the user
  {
    Env e = newEnv();
    put(e.mod("a.dll"), "MOD");
    put(e.game + "/a.dll", "ORIG");
    deploy({file("a.dll", e.mod("a.dll"))}, e.game, e.state, e.over);
    put(e.game + "/a.dll", "OTHER");
    auto r = restore(e.state);
    CHECK(r.conflicts == 1 && get(e.state + "/files/a.dll") == "ORIG");
    CHECK(logged("is kept in"));
    CHECK(settleConflicts(e.state) == 1);
    CHECK(!hasManifest(e.state) && !exists(e.state + "/files/a.dll"));
    bool kept = false;
    QDirIterator it(e.state + "/conflicts", QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
      kept = kept || get(it.next()) == "ORIG";
    }
    CHECK(kept);
    CHECK(logged("game's earlier file is kept in"));
  }
  // the game's own file is back by itself: the backup isn't needed
  {
    Env e = newEnv();
    put(e.mod("a.dll"), "MOD");
    put(e.game + "/a.dll", "ORIG");
    deploy({file("a.dll", e.mod("a.dll"))}, e.game, e.state, e.over);
    put(e.game + "/a.dll", "ORIG");
    auto r = restore(e.state);
    CHECK(r.removed == 0 && r.conflicts == 0 && get(e.game + "/a.dll") == "ORIG");
    CHECK(!hasManifest(e.state) && !exists(e.state));
  }
  // the copy is gone: the game's file comes back from the backup
  {
    Env e = newEnv();
    put(e.mod("a.dll"), "MOD");
    put(e.game + "/a.dll", "ORIG");
    deploy({file("a.dll", e.mod("a.dll"))}, e.game, e.state, e.over);
    QFile::remove(e.game + "/a.dll");
    auto r = restore(e.state);
    CHECK(r.restored == 1 && r.removed == 0 && get(e.game + "/a.dll") == "ORIG");
  }
  // the copy is gone and where the game had nothing: nothing to do
  {
    Env e = newEnv();
    put(e.mod("a.dll"), "MOD");
    deploy({file("a.dll", e.mod("a.dll"))}, e.game, e.state, e.over);
    QFile::remove(e.game + "/a.dll");
    auto r = restore(e.state);
    CHECK(r.removed == 0 && r.conflicts == 0 && !hasManifest(e.state));
  }
  // the copy and its backup are both gone
  {
    Env e = newEnv();
    put(e.mod("a.dll"), "MOD");
    put(e.game + "/a.dll", "ORIG");
    deploy({file("a.dll", e.mod("a.dll"))}, e.game, e.state, e.over);
    QFile::remove(e.game + "/a.dll");
    QFile::remove(e.state + "/files/a.dll");
    auto r = restore(e.state);
    CHECK(r.conflicts == 1 && logged("both missing"));
  }
  // the same, but the step hadn't got past planning: nothing was lost
  {
    Env e = newEnv();
    put(e.mod("a.dll"), "MOD");
    put(e.game + "/a.dll", "ORIG");
    deploy({file("a.dll", e.mod("a.dll"))}, e.game, e.state, e.over);
    QFile::remove(e.game + "/a.dll");
    QFile::remove(e.state + "/files/a.dll");
    setState(e.state, 0, "planned");
    auto r = restore(e.state);
    CHECK(r.conflicts == 0 && !hasManifest(e.state));
  }
  // a backup that isn't whole: the copy stays
  {
    Env e = newEnv();
    put(e.mod("a.dll"), "MOD");
    put(e.game + "/a.dll", "ORIG");
    deploy({file("a.dll", e.mod("a.dll"))}, e.game, e.state, e.over);
    put(e.state + "/files/a.dll", "BAD");
    auto r = restore(e.state);
    CHECK(r.conflicts == 1 && get(e.game + "/a.dll") == "MOD" && logged("isn't whole"));
    CHECK(hasManifest(e.state));
    // and when the copy is gone too
    QFile::remove(e.game + "/a.dll");
    g_log.clear();
    auto r2 = restore(e.state);
    CHECK(r2.conflicts == 1 && logged("isn't whole") && !exists(e.game + "/a.dll"));
  }
  // leftovers of a cut copy are removed, and a manifest without states is read as copied
  {
    Env e = newEnv();
    put(e.game + "/old.cfg", "COPY");
    put(e.game + "/.old.cfg.mo2r-part", "PART");
    QJsonObject entry{{"path", "old.cfg"}, {"hash", QString::fromLatin1(sha("COPY"))}, {"backup", false}};
    QJsonObject m{{"version", 1}, {"gameDir", e.game}, {"overwriteRoot", e.over},
                  {"files", QJsonArray{entry}}};
    put(manifestPath(e.state), QJsonDocument(m).toJson());
    auto r = restore(e.state);
    CHECK(r.removed == 1 && !exists(e.game + "/old.cfg") && !exists(e.game + "/.old.cfg.mo2r-part"));
  }
  // a file in use is left for later, then taken out
  {
    Env e = newEnv();
    put(e.mod("a.dll"), "MOD");
    deploy({file("a.dll", e.mod("a.dll"))}, e.game, e.state, e.over);
    HANDLE lock = lockFile(e.game + "/a.dll", FILE_SHARE_READ);
    auto r      = restore(e.state);
    if (lock != INVALID_HANDLE_VALUE) {
      CHECK(r.pending == 1 && hasManifest(e.state) && logged("in use"));
      ::CloseHandle(lock);
      auto r2 = restore(e.state);
      CHECK(r2.removed == 1 && !hasManifest(e.state));
    }
  }
  {
    Env e = newEnv();
    put(e.mod("a.dll"), "MOD");
    put(e.game + "/a.dll", "ORIG");
    deploy({file("a.dll", e.mod("a.dll"))}, e.game, e.state, e.over);
    HANDLE lock = lockFile(e.game + "/a.dll", FILE_SHARE_READ);
    auto r      = restore(e.state);
    if (lock != INVALID_HANDLE_VALUE) {
      CHECK(r.pending == 1 && get(e.state + "/files/a.dll") == "ORIG");
      ::CloseHandle(lock);
      auto r2 = restore(e.state);
      CHECK(r2.restored == 1 && get(e.game + "/a.dll") == "ORIG");
    }
  }
  // a setting that can't be moved to Overwrite (it's a file there) waits
  {
    Env e = newEnv();
    put(e.mod("enb.ini"), "MOD");
    deploy({file("enb.ini", e.mod("enb.ini"))}, e.game, e.state, e.over);
    put(e.game + "/enb.ini", "CHANGED");
    put(e.over, "a file where the folder should be");
    auto r = restore(e.state);
    CHECK(r.pending == 1 && logged("can't be moved"));
    CHECK(get(e.game + "/enb.ini") == "CHANGED");
  }
  {
    Env e = newEnv();
    put(e.mod("enb.ini"), "MOD");
    put(e.game + "/enb.ini", "ORIG");
    deploy({file("enb.ini", e.mod("enb.ini"))}, e.game, e.state, e.over);
    put(e.game + "/enb.ini", "CHANGED");
    put(e.over, "a file where the folder should be");
    auto r = restore(e.state);
    CHECK(r.pending == 1 && logged("can't be moved"));
  }
  // no Overwrite folder known: a changed setting is a conflict like a program
  {
    Env e = newEnv();
    put(e.mod("enb.ini"), "MOD");
    deploy({file("enb.ini", e.mod("enb.ini"))}, e.game, e.state, QString());
    put(e.game + "/enb.ini", "CHANGED");
    auto r = restore(e.state);
    CHECK(r.conflicts == 1 && get(e.game + "/enb.ini") == "CHANGED");
  }
  // an unknown file with an MZ header is a program whatever its name
  {
    Env e = newEnv();
    put(e.mod("tool.dat"), "MOD");
    deploy({file("tool.dat", e.mod("tool.dat"))}, e.game, e.state, e.over);
    put(e.game + "/tool.dat", "MZ and more");
    auto r = restore(e.state);
    CHECK(r.conflicts == 1 && r.kept == 0);
  }
}

void testSettleOnDeploy()
{
  Env e = newEnv();
  put(e.mod("a.dll"), "MOD");
  put(e.mod("b.dll"), "MODB");
  deploy({file("a.dll", e.mod("a.dll"))}, e.game, e.state, e.over);
  put(e.game + "/a.dll", "CHANGED");
  CHECK(restore(e.state).conflicts == 1);

  // others still run: the entry waits (and its file isn't copied over)
  DeployOptions busy;
  busy.othersRunning = true;
  auto r = deploy({file("a.dll", e.mod("a.dll"))}, e.game, e.state, e.over, busy);
  CHECK(r.settled == 0 && hasManifest(e.state));

  // nothing runs: settled first
  auto s = deploy({file("b.dll", e.mod("b.dll"))}, e.game, e.state, e.over);
  CHECK(s.settled == 1 && s.copied == 1);
  CHECK(get(e.game + "/a.dll") == "CHANGED" && get(e.game + "/b.dll") == "MODB");
  CHECK(restore(e.state).removed == 1);
}

void testForeign()
{
  Env e = newEnv();
  const QString stateA = e.state + "A";
  const QString stateB = e.state + "B";
  put(e.mod("a.dll"), "FROM-A");
  put(e.mod("b.dll"), "FROM-B");

  CHECK(deploy({file("a.dll", e.mod("a.dll"))}, e.game, stateA, e.over).copied == 1);

  // instance B sees a file that is A's copy, not the game's
  DeployOptions options;
  options.otherStateDirs = {stateA, e.state + "-none"};
  auto r = deploy({file("a.dll", e.mod("b.dll"))}, e.game, stateB, e.over, options);
  CHECK(r.foreign == 1 && r.copied == 0 && r.foreignFiles == QStringList({"a.dll"}));
  CHECK(r.foreignStates == QStringList({stateA}));
  CHECK(!hasManifest(stateB) && get(e.game + "/a.dll") == "FROM-A");

  // without that knowledge it would be taken for the game's file
  auto w = deploy({file("a.dll", e.mod("b.dll"))}, e.game, stateB, e.over);
  CHECK(w.backedUp == 1 && w.foreign == 0);
  CHECK(restore(stateB).restored == 1);
  CHECK(restore(stateA).removed == 1);

  // another game folder's manifest isn't this one's
  Env f = newEnv();
  put(f.mod("a.dll"), "A");
  put(f.mod("b.dll"), "B");
  QDir().mkpath(f.game + "2");
  deploy({file("a.dll", f.mod("a.dll"))}, f.game + "2", f.state + "A", f.over);
  put(f.game + "/a.dll", "A");  // the same bytes, but in this game folder
  DeployOptions o2;
  o2.otherStateDirs = {f.state + "A"};
  put(f.game + "/a.dll", "GAME");
  auto q = deploy({file("a.dll", f.mod("b.dll"))}, f.game, f.state + "B", f.over, o2);
  CHECK(q.foreign == 0 && q.backedUp == 1);
}

void testHashCache()
{
  Env e = newEnv();
  const QString cache = e.state + "-cache/hashes.json";
  put(e.mod("a.dll"), "ABCD");
  DeployOptions options;
  options.hashCache = cache;

  CHECK(deploy({file("a.dll", e.mod("a.dll"))}, e.game, e.state, e.over, options).copied == 1);
  CHECK(exists(cache) && QJsonDocument::fromJson(get(cache)).object().size() == 1);
  CHECK(restore(e.state).removed == 1);

  // from the cache the second time
  CHECK(deploy({file("a.dll", e.mod("a.dll"))}, e.game, e.state, e.over, options).copied == 1);
  CHECK(restore(e.state).removed == 1);

  // the game already has the same bytes: a cached hash is checked again, then it's left
  put(e.game + "/a.dll", "ABCD");
  auto same = deploy({file("a.dll", e.mod("a.dll"))}, e.game, e.state, e.over, options);
  CHECK(same.copied == 0 && same.backedUp == 0 && logged("already the same"));
  QFile::remove(e.game + "/a.dll");

  // a source changed without its size, times or id: the stale hash is found out
  const QDateTime time = QFileInfo(e.mod("a.dll")).lastModified();
  {
    QFile f(e.mod("a.dll"));
    (void)f.open(QIODevice::ReadWrite);
    f.write("WXYZ");
    f.setFileTime(time, QFileDevice::FileModificationTime);
  }
  g_log.clear();
  auto stale = deploy({file("a.dll", e.mod("a.dll"))}, e.game, e.state, e.over, options);
  CHECK(stale.copied == 1 && get(e.game + "/a.dll") == "WXYZ");
  CHECK(logged("changed since its hash was kept"));
  CHECK(restore(e.state).removed == 1);

  // an unreadable cache file is no cache
  put(cache, "garbage");
  CHECK(deploy({file("a.dll", e.mod("a.dll"))}, e.game, e.state, e.over, options).copied == 1);
  CHECK(restore(e.state).removed == 1);
}

void testStateDirs()
{
  const QString base = g_root + "/instances";
  QDir().mkpath(base);

  // instance A: default base folder; B: another one; own: left out; D: no state
  const QString a   = base + "/A";
  const QString b   = base + "/B";
  const QString own = base + "/Own";
  const QString d   = base + "/D";
  const QString bBase = base + "/B-base";
  QDir().mkpath(a + "/rootcopy-backup/Skyrim");
  QDir().mkpath(a + "/rootcopy-backup/Fallout4");
  QDir().mkpath(bBase + "/rootcopy-backup/Skyrim");
  QDir().mkpath(own + "/rootcopy-backup/Skyrim");
  QDir().mkpath(d);
  put(b + "/ModOrganizer.ini", "[Settings]\nbase_directory=" + bBase.toUtf8() + "\n");
  put(a + "/ModOrganizer.ini", "[General]\ngameName=Skyrim\n");

  auto found = instanceStateDirs({a, b, own, d, base + "/missing"}, own + "/rootcopy-backup");
  found.sort();
  CHECK(found == QStringList({a + "/rootcopy-backup/Fallout4", a + "/rootcopy-backup/Skyrim",
                              bBase + "/rootcopy-backup/Skyrim"}));
  CHECK(instanceStateDirs({}, own).isEmpty());

  // anyManifest: a manifest in one of the base's folders
  CHECK(!anyManifest(a + "/rootcopy-backup"));
  CHECK(!anyManifest(base + "/missing"));
  put(manifestPath(a + "/rootcopy-backup/Skyrim"), "{}");
  CHECK(anyManifest(a + "/rootcopy-backup"));
}

void testPrograms()
{
  std::vector<void*> none;
  auto yes = []() { return std::optional<bool>(true); };
  auto no  = []() { return std::optional<bool>(false); };
  auto cant = []() { return std::optional<bool>(); };

  CHECK(programsRunning(1, none, -1, 0, no));
  CHECK(!programsRunning(0, none, -1, 0, no));
  CHECK(programsRunning(0, none, -1, 0, yes));
  CHECK(programsRunning(0, none, -1, 0, cant));  // can't tell: counts as running
  CHECK(programsRunning(0, none, -1, 0, {}));
  // a start within the grace time
  CHECK(programsRunning(0, none, 100, 5000, no));
  CHECK(!programsRunning(0, none, 6000, 5000, no));
  CHECK(!programsRunning(0, none, -1, 5000, no));

  // processes: a handle that isn't signalled is alive, a signalled one is dropped and closed
  HANDLE alive = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
  HANDLE ended = ::CreateEventW(nullptr, TRUE, TRUE, nullptr);
  std::vector<void*> handles = {alive, ended};
  CHECK(programsRunning(0, handles, -1, 0, no));
  CHECK(handles.size() == 1 && handles[0] == alive);
  ::SetEvent(alive);
  CHECK(!programsRunning(0, handles, -1, 0, no) && handles.empty());

  HANDLE a2 = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
  HANDLE e2 = ::CreateEventW(nullptr, TRUE, TRUE, nullptr);
  handles   = {a2, e2};
  closeEnded(handles);
  CHECK(handles.size() == 1 && handles[0] == a2);
  closeEnded(handles);
  CHECK(handles.size() == 1);
  ::CloseHandle(a2);
  handles.clear();
  closeEnded(handles);

  // endedWithin: a process that ended at once, one that runs, and none
  const QString cmd = qEnvironmentVariable("ComSpec", "C:\\Windows\\System32\\cmd.exe");
  std::wstring line = (QStringLiteral("\"") + cmd + QStringLiteral("\" /c exit 0")).toStdWString();
  STARTUPINFOW si{};
  si.cb = sizeof(si);
  PROCESS_INFORMATION pi{};
  if (::CreateProcessW(nullptr, line.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr,
                       nullptr, &si, &pi)) {
    ::WaitForSingleObject(pi.hProcess, 10000);
    CHECK(endedWithin(pi.hProcess, 600000));
    CHECK(!endedWithin(pi.hProcess, 0));
    ::CloseHandle(pi.hProcess);
    ::CloseHandle(pi.hThread);
  } else {
    CHECK(false);
  }
  std::wstring line2 = (QStringLiteral("\"") + cmd + QStringLiteral("\" /c exit 0")).toStdWString();
  PROCESS_INFORMATION pj{};
  if (::CreateProcessW(nullptr, line2.data(), nullptr, nullptr, FALSE,
                       CREATE_NO_WINDOW | CREATE_SUSPENDED, nullptr, nullptr, &si, &pj)) {
    CHECK(!endedWithin(pj.hProcess, 600000));  // still running
    ::TerminateProcess(pj.hProcess, 1);
    ::CloseHandle(pj.hProcess);
    ::CloseHandle(pj.hThread);
  } else {
    CHECK(false);
  }
  CHECK(!endedWithin(nullptr, 1000));
}

void testPeAndNames()
{
  const QString sys = qEnvironmentVariable("SystemRoot", "C:\\Windows") + "\\System32\\";

  const auto k = readPe(sys + "kernel32.dll");
  CHECK(k.valid && k.is64 && !k.imports.isEmpty() && k.hasExports);
  CHECK(!k.exportName.isEmpty() && k.exportOrdinal > 0 && k.sections.contains(".text"));
  CHECK(k.entryInSection && !isSteamStub(k));
  const auto n = readPe(sys + "notepad.exe");
  CHECK(n.valid && n.is64 && !n.imports.isEmpty());
  // a file that can't be mapped (no address space left): no program, nothing from it
  {
    faultseam::FailImport<HANDLE, HANDLE, LPSECURITY_ATTRIBUTES, DWORD, DWORD, DWORD,
                          LPCWSTR>
        maps("CreateFileMappingW", L"Qt6Core.dll", nullptr, ERROR_NOT_ENOUGH_MEMORY);
    const auto unmapped = readPe(sys + "notepad.exe");
    CHECK(maps.failed() > 0 && !unmapped.valid && unmapped.imports.isEmpty());
  }

  PeFile stub;
  CHECK(!isSteamStub(stub));
  stub.valid = true;
  CHECK(!isSteamStub(stub));
  stub.sections = {".text", ".BIND"};
  CHECK(isSteamStub(stub));
  stub.sections = {".text"};
  stub.entryInSection = false;
  CHECK(isSteamStub(stub));

  // names a file's bytes mention, as ASCII or UTF-16, without case
  Env e = newEnv();
  QByteArray bytes = "xx D3D11.DLL yy";
  QByteArray utf16;
  for (char c : QByteArray("DXGI.dll")) {
    utf16.append(c);
    utf16.append('\0');
  }
  put(e.game + "/m.bin", bytes + utf16);
  CHECK(mentionedNames(e.game + "/m.bin", {"d3d11.dll", "dxgi.dll", "other.dll"}) ==
        QStringList({"d3d11.dll", "dxgi.dll"}));
  CHECK(mentionedNames(e.game + "/m.bin", {}).isEmpty());
  CHECK(mentionedNames(e.game + "/missing.bin", {"d3d11.dll"}).isEmpty());
  const QByteArray lowered = loweredBytes(e.game + "/m.bin");
  CHECK(lowered.startsWith("xx d3d11.dll yy") && loweredBytes(e.game + "/missing.bin").isEmpty());
  CHECK(mentionedNames(lowered, {"D3D11.dll"}) == QStringList({"D3D11.dll"}));
  CHECK(mentionedNames(lowered, {}).isEmpty());

  // the default logger writes through Qt
  setLogger({});
  info("test info line (expected in the output)");
  warn("test warning line (expected in the output)");
  setLogger([](bool, const QString& m) { g_log.append(m); });
}
// open for writing by another program, sharing as most programs do
HANDLE holdWrite(const QString& path)
{
  const std::wstring p = QDir::toNativeSeparators(path).toStdWString();
  return ::CreateFileW(p.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                       OPEN_EXISTING, 0, nullptr);
}

// open for reading, shared, but nobody may rename or delete the file
HANDLE holdNoDelete(const QString& path)
{
  return lockFile(path, FILE_SHARE_READ | FILE_SHARE_WRITE);
}

void closeHandle(HANDLE h)
{
  if (h != INVALID_HANDLE_VALUE) {
    ::CloseHandle(h);
  }
}

// takes hold of a file (no renames or deletes) the moment it appears
struct Watcher
{
  std::atomic_bool stop{false};
  std::atomic<HANDLE> held{INVALID_HANDLE_VALUE};
  std::thread thread;
  explicit Watcher(const QString& path)
  {
    thread = std::thread([this, path] {
      while (!stop && held == INVALID_HANDLE_VALUE) {
        if (QFileInfo::exists(path)) {
          held = holdNoDelete(path);
        }
      }
    });
  }
  bool got() const { return held != INVALID_HANDLE_VALUE; }
  void finish()
  {
    stop = true;
    thread.join();
    closeHandle(held);
    held = INVALID_HANDLE_VALUE;
  }
};

QByteArray bigBytes(qint64 size, char fill)
{
  return QByteArray(int(size), fill);
}

void testFailures()
{
  // the state folder can't be made: a file is in its place
  {
    Env e = newEnv();
    put(e.mod("a.dll"), "A");
    put(e.state, "a file where the folder goes");
    const auto r = deploy({file("a.dll", e.mod("a.dll"))}, e.game, e.state, e.over);
    CHECK(r.copied == 0 && !r.error.isEmpty());
    CHECK(!exists(e.game + "/a.dll") && logged("nothing copied"));
  }
  // the game folder can't be tested for writing: a folder has the test file's name
  {
    Env e = newEnv();
    QDir().mkpath(e.game + "/.mo2r-rootcopy-test");
    CHECK(!gameDirWritable(e.game));
    put(e.mod("a.dll"), "A");
    CHECK(deploy({file("a.dll", e.mod("a.dll"))}, e.game, e.state, e.over).notWritable);
  }
  // a read-only game file is backed up, replaced and put back
  {
    Env e = newEnv();
    put(e.mod("a.dll"), "MODA");
    put(e.game + "/a.dll", "ORIG");
    QFile::setPermissions(e.game + "/a.dll", QFileDevice::ReadOwner | QFileDevice::ReadUser);
    const auto r = deploy({file("a.dll", e.mod("a.dll"))}, e.game, e.state, e.over);
    CHECK(r.copied == 1 && r.backedUp == 1 && get(e.game + "/a.dll") == "MODA");
    CHECK(restore(e.state).restored == 1 && get(e.game + "/a.dll") == "ORIG");
  }
  // a backup that can't be made: a folder is where its temporary file goes
  {
    Env e = newEnv();
    put(e.mod("a.dll"), "MODA");
    put(e.game + "/a.dll", "ORIG");
    QDir().mkpath(e.state + "/files/.a.dll.mo2r-part");
    const auto r = deploy({file("a.dll", e.mod("a.dll"))}, e.game, e.state, e.over);
    CHECK(r.failed == 1 && r.copied == 0 && get(e.game + "/a.dll") == "ORIG");
  }
  // a copy that fails: the mod's file is open for writing by another program. The game's
  // own file stays, and its backup isn't kept; a file the game had none of is dropped
  for (bool game : {true, false}) {
    Env e = newEnv();
    put(e.mod("a.dll"), "MODA");
    if (game) {
      put(e.game + "/a.dll", "ORIG");
    }
    // the cache has its hash, so the file isn't read to be hashed; only the copy fails
    DeployOptions options;
    options.hashCache = e.state + "-cache/hashes.json";
    CHECK(deploy({file("a.dll", e.mod("a.dll"))}, e.game, e.state, e.over, options).copied == 1);
    CHECK(restore(e.state).removed == 1);
    HANDLE h     = lockFile(e.mod("a.dll"));
    const auto r = deploy({file("a.dll", e.mod("a.dll"))}, e.game, e.state, e.over, options);
    closeHandle(h);
    CHECK(r.failed == 1 && r.copied == 0);
    CHECK(game ? get(e.game + "/a.dll") == "ORIG" : !exists(e.game + "/a.dll"));
    CHECK(!exists(e.state + "/files/a.dll"));
  }
  // the manifest held by someone else after it was first written: the next saves fail
  {
    // while the game's big file is being backed up
    Env e = newEnv();
    put(e.game + "/big.bin", bigBytes(40 << 20, 'g'));
    put(e.mod("big.bin"), "small mod file");
    Watcher w(manifestPath(e.state));
    const auto r = deploy({file("big.bin", e.mod("big.bin"))}, e.game, e.state, e.over);
    const bool got = w.got();
    w.finish();
    CHECK(!got || (!r.error.isEmpty() && r.copied == 0));
  }
  {
    // while the second of two files is being copied; the first one failed and is dropped
    Env e = newEnv();
    put(e.mod("a-fail.dll"), "A");
    put(e.mod("z-big.bin"), bigBytes(40 << 20, 'm'));
    DeployOptions options;
    options.hashCache = e.state + "-cache/hashes.json";
    const std::vector<File> both = {file("a-fail.dll", e.mod("a-fail.dll")),
                                    file("z-big.bin", e.mod("z-big.bin"))};
    CHECK(deploy(both, e.game, e.state, e.over, options).copied == 2);
    CHECK(restore(e.state).removed == 2);
    HANDLE h = lockFile(e.mod("a-fail.dll"));
    Watcher w(manifestPath(e.state));
    const auto r = deploy(both, e.game, e.state, e.over, options);
    const bool got = w.got();
    w.finish();
    closeHandle(h);
    CHECK(r.failed == 1);
    CHECK(!got || !r.error.isEmpty());
  }
  // a hash cache that has the file under another size
  {
    Env e = newEnv();
    const QString cache = e.state + "-cache/hashes.json";
    put(e.mod("a.dll"), "ABCD");
    DeployOptions options;
    options.hashCache = cache;
    CHECK(deploy({file("a.dll", e.mod("a.dll"))}, e.game, e.state, e.over, options).copied == 1);
    CHECK(restore(e.state).removed == 1);
    put(e.mod("a.dll"), "A LONGER FILE");
    CHECK(deploy({file("a.dll", e.mod("a.dll"))}, e.game, e.state, e.over, options).copied == 1);
    CHECK(get(e.game + "/a.dll") == "A LONGER FILE");
    CHECK(restore(e.state).removed == 1);
  }
  // folders the copies made, known from the manifest on the next deploy, then undone
  {
    Env e = newEnv();
    put(e.mod("a.dll"), "A");
    put(e.mod("b.dll"), "B");
    put(e.mod("c.dll"), "C");
    CHECK(deploy({file("bin/a.dll", e.mod("a.dll"))}, e.game, e.state, e.over).copied == 1);
    CHECK(deploy({file("bin/b.dll", e.mod("b.dll")), file("lib/x/c.dll", e.mod("c.dll"))},
                 e.game, e.state, e.over)
              .copied == 2);
    CHECK(manifestOf(e.state).value("dirs").toArray().size() >= 2);
    CHECK(restore(e.state).removed == 3);
    CHECK(!exists(e.game + "/bin") && !exists(e.game + "/lib"));
  }
}

// an entry whose game file is gone and whose backup was changed: left for the user
void makeConflict(Env& e, const QString& rel)
{
  put(e.mod(rel), "MOD " + rel.toUtf8());
  put(e.game + "/" + rel, "ORIG " + rel.toUtf8());
}

void testSettleAndRestoreFailures()
{
  // a conflict whose backup can't be moved (open for writing): the entry stays
  {
    Env e = newEnv();
    makeConflict(e, "a.dll");
    CHECK(deploy({file("a.dll", e.mod("a.dll"))}, e.game, e.state, e.over).copied == 1);
    QFile::remove(e.game + "/a.dll");
    put(e.state + "/files/a.dll", "the backup, damaged");
    HANDLE h = holdWrite(e.state + "/files/a.dll");
    CHECK(settleConflicts(e.state) == 0);
    closeHandle(h);
    CHECK(settleConflicts(e.state) == 1);
  }
  // some entries settled and some kept, and the manifest can't be saved
  {
    Env e = newEnv();
    makeConflict(e, "a.dll");
    put(e.mod("b.dll"), "MODB");
    CHECK(deploy({file("a.dll", e.mod("a.dll")), file("b.dll", e.mod("b.dll"))}, e.game, e.state,
                 e.over)
              .copied == 2);
    QFile::remove(e.game + "/a.dll");
    put(e.state + "/files/a.dll", "the backup, damaged");
    HANDLE h = holdNoDelete(manifestPath(e.state));
    CHECK(settleConflicts(e.state) == 1);
    closeHandle(h);
    CHECK(logged("can't write"));
  }
  // every entry settled, in folders: the backup folders go, deepest first
  {
    Env e = newEnv();
    makeConflict(e, "sub/x/a.dll");
    makeConflict(e, "sub/b.dll");
    CHECK(deploy({file("sub/x/a.dll", e.mod("sub/x/a.dll")), file("sub/b.dll", e.mod("sub/b.dll"))},
                 e.game, e.state, e.over)
              .copied == 2);
    QFile::remove(e.game + "/sub/x/a.dll");
    QFile::remove(e.game + "/sub/b.dll");
    put(e.state + "/files/sub/x/a.dll", "damaged a");
    put(e.state + "/files/sub/b.dll", "damaged b");
    CHECK(settleConflicts(e.state) == 2);
    CHECK(!hasManifest(e.state) && !exists(e.state + "/files"));
  }
  // a restore that can't put the game's file back (it is open), the manifest held too
  {
    Env e = newEnv();
    makeConflict(e, "a.dll");
    CHECK(deploy({file("a.dll", e.mod("a.dll"))}, e.game, e.state, e.over).copied == 1);
    HANDLE target   = holdNoDelete(e.game + "/a.dll");
    HANDLE manifest = holdNoDelete(manifestPath(e.state));
    const auto r    = restore(e.state);
    closeHandle(target);
    closeHandle(manifest);
    CHECK(r.pending == 1 && !r.error.isEmpty());
    CHECK(restore(e.state).restored == 1 && get(e.game + "/a.dll") == "ORIG a.dll");
  }
  // a finished restore that can't remove the manifest
  {
    Env e = newEnv();
    put(e.mod("a.dll"), "A");
    CHECK(deploy({file("a.dll", e.mod("a.dll"))}, e.game, e.state, e.over).copied == 1);
    HANDLE manifest = holdNoDelete(manifestPath(e.state));
    const auto r    = restore(e.state);
    closeHandle(manifest);
    CHECK(r.removed == 1 && r.error.contains("can't remove"));
    CHECK(restore(e.state).error.isEmpty());
  }
}

// a small PE32+ file with one section, its import and export tables where the test says
struct MiniPe
{
  quint32 entry          = 0x1000;
  quint32 virtualSize    = 0x1000;
  quint32 rawSize        = 0x400;
  quint32 importRva      = 0x1000;  // the descriptor; 0x1060 holds the name "x.dll"
  quint32 importNameRva  = 0x1060;
  QList<quint32> functions = {0x1180};
  quint32 functionsRva   = 0x1200;
  quint32 base           = 1;

  QByteArray build() const
  {
    QByteArray b(int(0x200 + rawSize), '\0');
    auto put16 = [&](int at, quint16 v) { qToLittleEndian<quint16>(v, reinterpret_cast<uchar*>(b.data()) + at); };
    auto put32 = [&](int at, quint32 v) { qToLittleEndian<quint32>(v, reinterpret_cast<uchar*>(b.data()) + at); };
    b[0] = 'M';
    b[1] = 'Z';
    put32(0x3C, 0x40);
    put32(0x40, 0x4550);
    put16(0x44 + 2, 1);       // one section
    put16(0x44 + 16, 0xF0);   // optional header size
    const int opt = 0x58;
    put16(opt, 0x20b);
    put32(opt + 16, entry);
    put32(opt + 108, 16);
    const int dirs = opt + 112;
    put32(dirs + 0, 0x1100);  // exports
    put32(dirs + 8, importRva);
    const int table = opt + 0xF0;
    std::memcpy(b.data() + table, ".rdata", 6);
    put32(table + 8, virtualSize);
    put32(table + 12, 0x1000);
    put32(table + 16, rawSize);
    put32(table + 20, 0x200);
    const auto at = [&](quint32 rva) { return int(0x200 + rva - 0x1000); };
    if (importRva >= 0x1000 && importRva + 40 <= 0x1000 + rawSize) {
      put32(at(importRva) + 0, 0x1090);
      put32(at(importRva) + 12, importNameRva);
      put32(at(importRva) + 16, 0x1090);
    }
    if (importNameRva >= 0x1000 && importNameRva + 8 <= 0x1000 + rawSize) {
      std::memcpy(b.data() + at(importNameRva), "x.dll", 5);
    }
    const int exp = at(0x1100);
    put32(exp + 16, base);
    put32(exp + 20, quint32(functions.size()));
    put32(exp + 24, 1);
    put32(exp + 28, functionsRva);
    put32(exp + 32, 0x1140);
    put32(at(0x1140), 0x1160);
    std::memcpy(b.data() + at(0x1160), "Fn", 2);
    if (functionsRva >= 0x1000 && functionsRva + 4 * quint32(functions.size()) <= 0x1000 + rawSize) {
      for (int i = 0; i < functions.size(); ++i) {
        put32(at(functionsRva) + i * 4, functions[i]);
      }
    }
    return b;
  }
};

void testCraftedPe()
{
  Env e = newEnv();
  auto read = [&](const MiniPe& m) {
    put(e.game + "/mini.dll", m.build());
    return readPe(e.game + "/mini.dll");
  };
  {
    const auto pe = read(MiniPe());
    CHECK(pe.valid && pe.is64 && pe.imports == QStringList({"x.dll"}));
    CHECK(pe.hasExports && pe.exportOrdinal == 1 && pe.exportName == "Fn" && pe.entryInSection);
  }
  {
    MiniPe m;
    m.entry = 0;  // a DLL without an entry point
    CHECK(read(m).entryInSection);
  }
  {
    MiniPe m;
    m.entry = 0x9000;  // an entry outside every section
    CHECK(!read(m).entryInSection);
  }
  {
    // an import table in the part of the section that has no bytes in the file
    MiniPe m;
    m.virtualSize = 0x2000;
    m.importRva   = 0x1000 + 0x800;
    const auto pe = read(m);
    CHECK(pe.valid && pe.imports.isEmpty());
  }
  {
    // an import whose name is nowhere
    MiniPe m;
    m.importNameRva = 0x7FFF0000;
    const auto pe   = read(m);
    CHECK(pe.valid && pe.imports.isEmpty());
  }
  {
    // exports: the first slots are empty, the third is the one
    MiniPe m;
    m.functions = {0, 0, 0x1180};
    m.base      = 5;
    const auto pe = read(m);
    CHECK(pe.hasExports && pe.exportOrdinal == 7);
  }
  {
    // a function table that runs past the end of the file
    MiniPe m;
    m.functions     = QList<quint32>(100, 0);
    m.functionsRva  = 0x1000 + m.rawSize - 8;
    const auto pe   = read(m);
    CHECK(pe.valid && !pe.hasExports);
  }
}

void testMoreFailures()
{
  // a source whose bytes are locked can't be hashed: nothing is copied
  {
    Env e = newEnv();
    put(e.mod("a.dll"), QByteArray(1000, 'a'));
    const std::wstring path = QDir::toNativeSeparators(e.mod("a.dll")).toStdWString();
    HANDLE h = ::CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE,
                             FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h != INVALID_HANDLE_VALUE) {
      ::LockFile(h, 0, 0, 0xFFFFFFFFu, 0x7FFFFFFFu);
    }
    const auto r = deploy({file("a.dll", e.mod("a.dll"))}, e.game, e.state, e.over);
    closeHandle(h);
    CHECK(r.copied == 0 && !exists(e.game + "/a.dll"));
  }
  // the game's file is gone and the place its copy is made first is taken: it can't go back yet
  {
    Env e = newEnv();
    put(e.mod("a.dll"), "MODA");
    put(e.game + "/a.dll", "ORIG");
    CHECK(deploy({file("a.dll", e.mod("a.dll"))}, e.game, e.state, e.over).backedUp == 1);
    QFile::remove(e.game + "/a.dll");
    QDir().mkpath(e.game + "/.a.dll.mo2r-part");  // where the copy back goes first
    const auto r = restore(e.state);
    QDir().rmdir(e.game + "/.a.dll.mo2r-part");
    CHECK(r.pending == 1 && r.restored == 0);
    CHECK(restore(e.state).restored == 1 && get(e.game + "/a.dll") == "ORIG");
  }
  // a state folder that takes no new file: the manifest can't be written, so the game
  // folder isn't touched
  {
    Env e = newEnv();
    put(e.mod("a.dll"), "MODA");
    put(e.game + "/a.dll", "ORIG");
    CHECK(QDir().mkpath(e.state));
    CHECK(setRights(e.state, L"D:P(D;;0x2;;;WD)(A;OICI;FA;;;WD)"));
    const auto r = deploy({file("a.dll", e.mod("a.dll"))}, e.game, e.state, e.over);
    CHECK(setRights(e.state, L"D:P(A;OICI;FA;;;WD)"));
    CHECK(r.copied == 0 && r.backedUp == 0 && r.error.contains("can't write"));
    CHECK(get(e.game + "/a.dll") == "ORIG" && !hasManifest(e.state));
    CHECK(logged("nothing copied"));
    CHECK(deploy({file("a.dll", e.mod("a.dll"))}, e.game, e.state, e.over).backedUp == 1);
    CHECK(restore(e.state).restored == 1 && get(e.game + "/a.dll") == "ORIG");
  }
}

}  // namespace

int main(int argc, char** argv)
{
  g_root = argc > 1 ? QDir::fromNativeSeparators(QString::fromLocal8Bit(argv[1]))
                    : QDir::tempPath() + "/mo2r-rootcopy-test";
  QDir(g_root).removeRecursively();
  QDir().mkpath(g_root);
  setLogger([](bool, const QString& m) { g_log.append(m); });

  testBasic();
  testBackups();
  testSkippedEntries();
  testAddToManifest();
  testRestoreChangedFiles();
  testSettleOnDeploy();
  testForeign();
  testHashCache();
  testStateDirs();
  testPrograms();
  testPeAndNames();
  testFailures();
  testSettleAndRestoreFailures();
  testCraftedPe();
  testMoreFailures();
  std::printf("rootcopy_test: %d passed, %d failed\n", passed, failed);
  return failed == 0 ? 0 : 1;
}
