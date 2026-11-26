// MO2 Revamped: tests for uibase's file helpers (not shipped): SafeWriteFile (commit, replace,
// commit only when different, no temporary file), DelayedFileWriter (a timer, so a
// QCoreApplication event loop), findSteam/findSteamGame (the process's HKEY_CURRENT_USER is
// redirected to a private key, so the user's own Steam entry is never read or touched) and
// WriteRegistryValue's paths that need no dialog. Run on the private desktop.
// Build and run: powershell -File run.ps1 -Only files   (from this folder)
#include "test_common.h"

#include <delayedfilewriter.h>
#include <exceptions.h>
#include <log.h>
#include <registry.h>
#include <safewritefile.h>
#include <steamutility.h>
#include <utility.h>

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QStorageInfo>
#include <QTemporaryFile>
#include <QTimer>

#pragma comment(lib, "advapi32.lib")

using namespace MOBase;

static bool write(const QString& path, const QByteArray& data);

static QByteArray readAll(const QString& path)
{
  QFile f(path);
  return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray("<missing>");
}

static void wait(int ms)
{
  QEventLoop loop;
  QTimer::singleShot(ms, &loop, &QEventLoop::quit);
  loop.exec();
}

static void safeWrite()
{
  std::printf("== safeWrite\n");
  const QString dir = uitest::scratchDir("files");
  const QString target = dir + "/saved.txt";

  // written, then in place
  {
    SafeWriteFile f(target);
    f->write("first");
    CHECK(!QFile::exists(target));  // nothing at the target until the commit
    f.commit();
  }
  CHECK(readAll(target) == "first");

  // replaces what is there
  {
    SafeWriteFile f(target);
    f->write("second, longer");
    f.commit();
  }
  CHECK(readAll(target) == "second, longer");

  // a read-only target is replaced too (the shell takes it when a plain remove can't)
  CHECK(QFile::setPermissions(target, QFileDevice::ReadOwner));
  {
    SafeWriteFile f(target);
    f->write("over read-only");
    f.commit();
  }
  CHECK(readAll(target) == "over read-only");

  // not committed: the target is as it was and the temporary file is gone
  {
    SafeWriteFile f(target);
    f->write("never committed");
  }
  CHECK(readAll(target) == "over read-only");

  // committed only when the content differs
  const QString other = dir + "/other.txt";
  QByteArray hash;
  {
    SafeWriteFile f(other);
    f->write("content");
    CHECK(f.commitIfDifferent(hash));  // no hash yet, no file yet
    CHECK(hash == QCryptographicHash::hash("content", QCryptographicHash::Md5));
  }
  CHECK(readAll(other) == "content");
  {
    SafeWriteFile f(other);
    f->write("content");
    QByteArray same = hash;
    CHECK(!f.commitIfDifferent(same));
    CHECK(same == hash);
  }
  {
    SafeWriteFile f(other);
    f->write("changed");
    QByteArray h = hash;
    CHECK(f.commitIfDifferent(h));
    CHECK(h == QCryptographicHash::hash("changed", QCryptographicHash::Md5));
  }
  CHECK(readAll(other) == "changed");
  // same hash but the file is gone: it is written
  QFile::remove(other);
  {
    SafeWriteFile f(other);
    f->write("changed");
    QByteArray h = QCryptographicHash::hash("changed", QCryptographicHash::Md5);
    CHECK(f.commitIfDifferent(h));
  }
  CHECK(readAll(other) == "changed");

  // the write position survives the hash that reads the content back
  {
    SafeWriteFile f(dir + "/pos.txt");
    f->write("abc");
    QByteArray h;
    f.commitIfDifferent(h);
  }
  CHECK(readAll(dir + "/pos.txt") == "abc");
  CHECK(write(dir + "/pos2.txt", "abc"));
  {
    SafeWriteFile f(dir + "/pos2.txt");
    f->write("abc");
    QByteArray h = QCryptographicHash::hash("abc", QCryptographicHash::Md5);
    f.commitIfDifferent(h);  // not different, nothing committed
    f->write("def");         // still writing at the end
    f.commit();
  }
  CHECK_STR(QString::fromLatin1(readAll(dir + "/pos2.txt")), "abcdef");

  // no temporary file can be made: an exception that says why
  wchar_t oldTmp[1024] = {}, oldTemp[1024] = {};
  const DWORD hadTmp  = ::GetEnvironmentVariableW(L"TMP", oldTmp, 1024);
  const DWORD hadTemp = ::GetEnvironmentVariableW(L"TEMP", oldTemp, 1024);
  ::SetEnvironmentVariableW(L"TMP", L"Z:\\no\\such\\temp");
  ::SetEnvironmentVariableW(L"TEMP", L"Z:\\no\\such\\temp");
  bool threw = false;
  QString message;
  try {
    SafeWriteFile f(dir + "/never.txt");
  } catch (const Exception& e) {
    threw   = true;
    message = e.what();
  }
  ::SetEnvironmentVariableW(L"TMP", hadTmp ? oldTmp : nullptr);
  ::SetEnvironmentVariableW(L"TEMP", hadTemp ? oldTemp : nullptr);
  CHECK(threw);
  CHECK(message.startsWith("Failed to save '"));
  CHECK(message.contains("could not create a temporary file"));
  CHECK(!QFile::exists(dir + "/never.txt"));
}

static void delayed()
{
  std::printf("== delayed\n");
  int calls = 0;
  DelayedFileWriter w([&] { ++calls; }, 60);

  // write() waits for the delay, several calls make one write
  w.write();
  w.write();
  w.write();
  CHECK(calls == 0);
  wait(300);
  CHECK(calls == 1);

  // cancelled: never
  w.write();
  w.cancel();
  wait(250);
  CHECK(calls == 1);
  w.cancel();  // nothing to cancel

  // immediately, when it was waiting; then the timer doesn't write again
  w.write();
  w.writeImmediately(true);
  CHECK(calls == 2);
  wait(250);
  CHECK(calls == 2);

  // "only if waiting": nothing waiting, nothing written
  w.writeImmediately(true);
  CHECK(calls == 2);
  // always
  w.writeImmediately(false);
  CHECK(calls == 3);

  // a writer that can write something while it is already writing
  DelayedFileWriter* again = nullptr;
  int nested               = 0;
  DelayedFileWriter chain([&] {
    ++nested;
    if (nested == 1) {
      again->write();
    }
  }, 30);
  again = &chain;
  chain.write();
  wait(400);
  CHECK(nested == 2);

  // a timer still running when the writer goes away is reported
  static std::vector<log::Entry> logged;
  logged.clear();
  log::createDefault(log::LoggerConfiguration{.name = "files", .maxLevel = log::Debug, .pattern = "%v"});
  log::getDefault().setCallback([](log::Entry e) { logged.push_back(std::move(e)); });
  {
    DelayedFileWriter pending([] {}, 10000);
    pending.write();
  }
  bool reported = false;
  for (const auto& e : logged) {
    reported = reported || (e.level == log::Error &&
                            e.message == "delayed file save timer active at shutdown");
  }
  CHECK(reported);
  logged.clear();
  {
    DelayedFileWriter idle([] {}, 10000);  // never started: nothing to report
  }
  CHECK(logged.empty());
  log::getDefault().setCallback(nullptr);

  // the default delay
  int def = 0;
  DelayedFileWriter withDefault([&] { ++def; });
  withDefault.writeImmediately(false);
  CHECK(def == 1);
}

// the process's HKEY_CURRENT_USER becomes a private key while this lives
struct PrivateHive
{
  HKEY root = nullptr;
  QString path;

  PrivateHive()
  {
    path = QString("Software\\MO2R-uitest-%1").arg(::GetCurrentProcessId());
    ::RegDeleteTreeW(HKEY_CURRENT_USER, reinterpret_cast<const wchar_t*>(path.utf16()));
    if (::RegCreateKeyExW(HKEY_CURRENT_USER, reinterpret_cast<const wchar_t*>(path.utf16()), 0,
                          nullptr, 0, KEY_ALL_ACCESS, nullptr, &root, nullptr) == ERROR_SUCCESS) {
      ::RegOverridePredefKey(HKEY_CURRENT_USER, root);
    }
  }

  // "Software\Valve\Steam" SteamPath = value, inside the private key
  bool setSteamPath(const QString& value)
  {
    HKEY key = nullptr;
    if (::RegCreateKeyExW(root, L"Software\\Valve\\Steam", 0, nullptr, 0, KEY_ALL_ACCESS, nullptr,
                          &key, nullptr) != ERROR_SUCCESS) {
      return false;
    }
    const auto wide = value.toStdWString();
    const bool ok   = ::RegSetValueExW(key, L"SteamPath", 0, REG_SZ,
                                       reinterpret_cast<const BYTE*>(wide.c_str()),
                                       static_cast<DWORD>((wide.size() + 1) * sizeof(wchar_t))) ==
                    ERROR_SUCCESS;
    ::RegCloseKey(key);
    return ok;
  }

  ~PrivateHive()
  {
    ::RegOverridePredefKey(HKEY_CURRENT_USER, nullptr);
    if (root != nullptr) {
      ::RegCloseKey(root);
    }
    ::RegDeleteTreeW(HKEY_CURRENT_USER, reinterpret_cast<const wchar_t*>(path.utf16()));
  }
};

static bool write(const QString& path, const QByteArray& data)
{
  QDir().mkpath(QFileInfo(path).absolutePath());
  QFile f(path);
  return f.open(QIODevice::WriteOnly) && f.write(data) == data.size();
}

static void steam()
{
  std::printf("== steam\n");
  const QString dir = uitest::scratchDir("steam");
  const QString nativeDir = QDir::toNativeSeparators(QFileInfo(dir).absoluteFilePath());
  {
    PrivateHive hive;
    CHECK(hive.root != nullptr);

    // nothing there: no Steam
    CHECK_STR(findSteam(), "");
    CHECK_STR(findSteamGame("Skyrim", ""), "");

    // a Steam folder that isn't there
    CHECK(hive.setSteamPath(dir + "/missing-steam"));
    CHECK_STR(findSteam(), dir + "/missing-steam");
    CHECK_STR(findSteamGame("Skyrim", ""), "");

    // the install folder, with a game in its own library
    CHECK(hive.setSteamPath(dir + "/steam"));
    CHECK_STR(findSteam(), dir + "/steam");
    CHECK(QDir().mkpath(dir + "/steam/steamapps/common/Skyrim"));
    CHECK(write(dir + "/steam/steamapps/common/Skyrim/TESV.exe", "x"));
    CHECK_STR(findSteamGame("Skyrim", ""), QDir(dir + "/steam/steamapps/common/Skyrim").absolutePath());
    CHECK_STR(findSteamGame("Skyrim", "TESV.exe"),
              QDir(dir + "/steam/steamapps/common/Skyrim").absolutePath());
    // the file that says it's the right game isn't there
    CHECK_STR(findSteamGame("Skyrim", "SkyrimSE.exe"), "");
    // a game that isn't installed
    CHECK_STR(findSteamGame("Fallout 4", ""), "");

    // more libraries, from libraryfolders.vdf: quoted numbers and paths, with slashes and
    // doubled backslashes; lines that aren't library lines are ignored
    const QString lib1 = nativeDir + "\\lib one";
    const QString lib2 = QFileInfo(dir + "/lib2").absoluteFilePath();
    QString vdf = "\"libraryfolders\"\r\n{\r\n";
    vdf += "\t\"contentstatsid\"\t\t\"123456\"\r\n";
    vdf += "\t\"1\"\t\t\"" + QString(lib1).replace("\\", "\\\\") + "\"\r\n";
    vdf += "\t\"2\"\t\t\"" + lib2 + "\"\r\n";
    vdf += "\t\"x\"\t\t\"not a number\"\r\n";
    vdf += "}\r\n";
    CHECK(write(dir + "/steam/steamapps/libraryfolders.vdf", vdf.toUtf8()));
    CHECK(QDir().mkpath(dir + "/lib one/steamapps/common/Fallout 4"));
    CHECK(write(dir + "/lib one/steamapps/common/Fallout 4/Fallout4.exe", "x"));
    CHECK(QDir().mkpath(dir + "/lib2/steamapps/common/Starfield"));
    CHECK_STR(findSteamGame("Fallout 4", "Fallout4.exe"),
              QDir(dir + "/lib one/steamapps/common/Fallout 4").absolutePath());
    CHECK_STR(findSteamGame("Starfield", ""), QDir(dir + "/lib2/steamapps/common/Starfield").absolutePath());
    CHECK_STR(findSteamGame("Starfield", "Starfield.exe"), "");
    CHECK_STR(findSteamGame("Skyrim", "TESV.exe"),
              QDir(dir + "/steam/steamapps/common/Skyrim").absolutePath());

    // a library list that can't be read: only the install folder is searched
    CHECK(QFile::remove(dir + "/steam/steamapps/libraryfolders.vdf"));
    CHECK_STR(findSteamGame("Fallout 4", ""), "");
    CHECK_STR(findSteamGame("Skyrim", ""), QDir(dir + "/steam/steamapps/common/Skyrim").absolutePath());
  }
  // back to the real registry (not read here)
  (void)findSteam();
}

static void registry()
{
  std::printf("== registry\n");
  const QString dir = uitest::scratchDir("registry");
  const QString ini = QDir::toNativeSeparators(dir + "/settings.ini");
  const auto wide   = ini.toStdWString();

  // a new file, a new key, then the same key again
  CHECK(WriteRegistryValue(L"Section", L"Key", L"one", wide.c_str()));
  CHECK(readAll(dir + "/settings.ini").contains("Key=one"));
  CHECK(WriteRegistryValue(L"Section", L"Key", L"two", wide.c_str()));
  CHECK(readAll(dir + "/settings.ini").contains("Key=two"));
  CHECK(!readAll(dir + "/settings.ini").contains("Key=one"));

  // can't write: a folder with that name (denied, but not read-only: no question)
  CHECK(QDir().mkpath(dir + "/folder.ini"));
  const auto folder = QDir::toNativeSeparators(dir + "/folder.ini").toStdWString();
  CHECK(!WriteRegistryValue(L"S", L"K", L"v", folder.c_str()));
  // a folder that doesn't exist: another error, nothing asked either
  CHECK(!WriteRegistryValue(L"S", L"K", L"v", L"Z:\\no\\such\\folder\\x.ini"));
}

int main(int argc, char** argv)
{
  uitest::redirect(argc, argv);
  QCoreApplication app(argc, argv);
  safeWrite();
  delayed();
  steam();
  registry();
  return uitest::finish("test_files");
}
