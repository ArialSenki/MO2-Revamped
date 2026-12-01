// MO2 Revamped: tests for uibase's file helpers (not shipped): SafeWriteFile (commit, replace,
// commit only when different, no temporary file), DelayedFileWriter (a timer, so a
// QCoreApplication event loop), findSteam/findSteamGame (the process's HKEY_CURRENT_USER is
// redirected to a private key, so the user's own Steam entry is never read or touched) and
// WriteRegistryValue's paths that need no dialog. Run on the private desktop.
// Build and run: powershell -File run.ps1 -Only files   (from this folder)
#include "test_common.h"

#include "../fault_seam.h"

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

#include <thread>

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

// the temporary folder pointed somewhere else for a while
struct TempFolder
{
  wchar_t oldTmp[1024] = {}, oldTemp[1024] = {};
  DWORD hadTmp = 0, hadTemp = 0;
  explicit TempFolder(const QString& path)
  {
    hadTmp  = ::GetEnvironmentVariableW(L"TMP", oldTmp, 1024);
    hadTemp = ::GetEnvironmentVariableW(L"TEMP", oldTemp, 1024);
    const std::wstring p = QDir::toNativeSeparators(path).toStdWString();
    ::SetEnvironmentVariableW(L"TMP", p.c_str());
    ::SetEnvironmentVariableW(L"TEMP", p.c_str());
  }
  ~TempFolder()
  {
    ::SetEnvironmentVariableW(L"TMP", hadTmp ? oldTmp : nullptr);
    ::SetEnvironmentVariableW(L"TEMP", hadTemp ? oldTemp : nullptr);
  }
};

// opened with no sharing at all, as a program that holds the file
static HANDLE holdFile(const QString& path)
{
  return ::CreateFileW(QDir::toNativeSeparators(path).toStdWString().c_str(), GENERIC_READ, 0,
                       nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
}

static bool isReadOnly(const QString& path)
{
  const DWORD a = ::GetFileAttributesW(QDir::toNativeSeparators(path).toStdWString().c_str());
  return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_READONLY) != 0;
}

// commit() fails: what it threw, empty when it didn't
static QString commitError(const QString& path, const QByteArray& data)
{
  try {
    SafeWriteFile f(path);
    f->write(data);
    f.commit();
  } catch (const Exception& e) {
    return QString::fromUtf8(e.what());
  }
  return {};
}

static QStringList leftovers(const QString& dir)
{
  return QDir(dir).entryList({"*.mo2tmp"}, QDir::Files | QDir::Hidden);
}

// a commit replaces the file in one step: when that fails the old file stays,
// the failure is thrown and nothing is left behind; a file held for a moment is
// waited for. The new content is written beside the file and moved over it, so
// the temporary folder's drive doesn't matter: both are tried
static void safeWriteReplace()
{
  std::printf("== safeWriteReplace\n");
  const QString dir  = uitest::scratchDir("files-replace");
  const QString temp = dir + "/tmp";
  QDir().mkpath(temp);

  {
    TempFolder sameDrive(temp);
    const QString target = dir + "/list.txt";
    CHECK(write(target, "old"));

    // held by another program: thrown, the old file and its read-only attribute stay,
    // the temporary file goes
    CHECK(::SetFileAttributesW(QDir::toNativeSeparators(target).toStdWString().c_str(),
                               FILE_ATTRIBUTE_READONLY));
    HANDLE h = holdFile(target);
    CHECK(h != INVALID_HANDLE_VALUE);
    const QString error = commitError(target, "new");
    ::CloseHandle(h);
    CHECK(error.startsWith("Failed to save '"));
    CHECK(error.contains("The previous version of the file was kept."));
    CHECK(readAll(target) == "old");
    CHECK(isReadOnly(target));
    CHECK(QDir(temp).isEmpty());
    CHECK(leftovers(dir).isEmpty());

    // free again: replaced, and no longer read-only (as before)
    CHECK(commitError(target, "new").isEmpty());
    CHECK(readAll(target) == "new");
    CHECK(!isReadOnly(target));
    CHECK(QDir(temp).isEmpty());

    // commitIfDifferent: a failed commit keeps the old hash, so the same content
    // is written again the next time
    QByteArray hash = QCryptographicHash::hash("new", QCryptographicHash::Md5);
    const QByteArray before = hash;
    h = holdFile(target);
    bool threw = false;
    try {
      SafeWriteFile f(target);
      f->write("newer");
      f.commitIfDifferent(hash);
    } catch (const Exception&) {
      threw = true;
    }
    ::CloseHandle(h);
    CHECK(threw);
    CHECK(hash == before);
    CHECK(readAll(target) == "new");
    {
      SafeWriteFile f(target);
      f->write("newer");
      CHECK(f.commitIfDifferent(hash));
    }
    CHECK(readAll(target) == "newer");
    CHECK(hash == QCryptographicHash::hash("newer", QCryptographicHash::Md5));

    // held for a moment only (an antivirus scan): waited for
    h = holdFile(target);
    std::thread release([h] {
      ::Sleep(80);
      ::CloseHandle(h);
    });
    const QString waited = commitError(target, "after the wait");
    release.join();
    CHECK(waited.isEmpty());
    CHECK(readAll(target) == "after the wait");

    // a folder with the file's name is never removed (the old delete took it)
    QDir().mkpath(dir + "/folder.txt/inside");
    CHECK(write(dir + "/folder.txt/inside/keep.txt", "k"));
    CHECK(!commitError(dir + "/folder.txt", "x").isEmpty());
    CHECK(readAll(dir + "/folder.txt/inside/keep.txt") == "k");

    // the file's folder is missing: thrown, nothing made
    CHECK(!commitError(dir + "/no/such/folder/list.txt", "x").isEmpty());
    CHECK(!QDir(dir + "/no").exists());
    CHECK(QDir(temp).isEmpty());

    // a second name of the same file (a hard link) keeps the old content, as
    // with the old delete and rename
    CHECK(write(dir + "/linked.txt", "shared"));
    CHECK(::CreateHardLinkW(QDir::toNativeSeparators(dir + "/linked2.txt").toStdWString().c_str(),
                            QDir::toNativeSeparators(dir + "/linked.txt").toStdWString().c_str(),
                            nullptr));
    CHECK(commitError(dir + "/linked.txt", "own").isEmpty());
    CHECK(readAll(dir + "/linked.txt") == "own");
    CHECK(readAll(dir + "/linked2.txt") == "shared");

    // the file's own drive fills up while the new content is written beside it:
    // thrown, the old file stays and nothing is left beside it
    CHECK(write(dir + "/beside.txt", "old"));
    QString full;
    {
      faultseam::FailWrites disk(L"Qt6Core.dll", L".mo2tmp");
      full = commitError(dir + "/beside.txt", "new");
      CHECK(disk.failed() > 0);
    }
    CHECK(full.contains("The previous version of the file was kept."));
    CHECK(readAll(dir + "/beside.txt") == "old");
    CHECK(leftovers(dir).isEmpty());
  }

  // the temporary folder's drive is full (TEMP on a full C:, the instance elsewhere):
  // the content never reaches the temporary file, and the file isn't replaced by an
  // empty one; a big write that fails (a caller that doesn't look) isn't saved either
  {
    const QString fullTemp = dir + "/full-temp";
    QDir().mkpath(fullTemp);
    TempFolder full(fullTemp);
    const QString target = dir + "/kept.txt";
    CHECK(write(target, "old"));
    for (const QByteArray& data : {QByteArray("new"), QByteArray(100000, 'n')}) {
      QString error;
      {
        faultseam::FailWrites disk(L"Qt6Core.dll", L"full-temp");
        error = commitError(target, data);
        CHECK(disk.failed() > 0);
      }
      CHECK(error.contains("The previous version of the file was kept."));
      CHECK(readAll(target) == "old");
      CHECK(leftovers(dir).isEmpty());
    }
    // the same through commitIfDifferent(), whose hash rewinds the file first
    QByteArray hash;
    bool threw = false;
    {
      faultseam::FailWrites disk(L"Qt6Core.dll", L"full-temp");
      try {
        SafeWriteFile f(target);
        f->write(QByteArray(100000, 'n'));
        f.commitIfDifferent(hash);
      } catch (const Exception&) {
        threw = true;
      }
    }
    CHECK(threw && hash.isEmpty());
    CHECK(readAll(target) == "old");
  }

  // the temporary folder on another drive than the file (the usual case: TEMP on
  // C:, the instance elsewhere)
  const QString tempDrive = QDir::tempPath().left(2).toUpper();
  if (dir.left(2).toUpper() == tempDrive) {
    std::printf("SKIP: the scratch folder is on the temporary folder's drive\n");
    return;
  }
  const QString target = dir + "/other.txt";
  CHECK(write(target, "old"));
  CHECK(::SetFileAttributesW(QDir::toNativeSeparators(target).toStdWString().c_str(),
                             FILE_ATTRIBUTE_READONLY));
  HANDLE h = holdFile(target);
  const QString error = commitError(target, "new");
  ::CloseHandle(h);
  CHECK(error.contains("The previous version of the file was kept."));
  CHECK(readAll(target) == "old");
  CHECK(isReadOnly(target));
  CHECK(leftovers(dir).isEmpty());
  CHECK(commitError(target, "new").isEmpty());
  CHECK(readAll(target) == "new");
  CHECK(!isReadOnly(target));
  CHECK(leftovers(dir).isEmpty());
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

    // a library list that opens and can't be read (another program holds part of it):
    // no hang, only the install folder is searched
    {
      faultseam::HangGuard guard("a library list that can't be read");
      faultseam::LockedBytes held(
          QDir::toNativeSeparators(dir + "/steam/steamapps/libraryfolders.vdf").toStdWString());
      CHECK(held.locked());
      CHECK_STR(findSteamGame("Fallout 4", ""), "");
      CHECK_STR(findSteamGame("Skyrim", ""), QDir(dir + "/steam/steamapps/common/Skyrim").absolutePath());
    }

    // a library list that can't be opened: only the install folder is searched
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
  safeWriteReplace();
  delayed();
  steam();
  registry();
  return uitest::finish("test_files");
}
