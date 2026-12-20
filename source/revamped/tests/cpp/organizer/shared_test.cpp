// MO2 Revamped: tests for the virtual file tree and the helpers under src/shared (not
// shipped): FileEntry, FilesOrigin, OriginConnection, FileRegister, DirectoryEntry,
// DirectoryStats, windows_error, appconfig, the string and version helpers of util.cpp
// and the NT directory walker of envfs.cpp. Real folders and real BSA archives in a
// scratch folder; Win32 calls run for real. Build and run: run.ps1 in this folder.
#include "testkit.h"
#include "testlog.h"

#include "../fault_seam.h"
#include "envfs.h"
#include "shared/appconfig.h"
#include "shared/directoryentry.h"
#include "shared/fileentry.h"
#include "shared/fileregister.h"
#include "shared/filesorigin.h"
#include "shared/originconnection.h"
#include "shared/util.h"
#include "shared/windows_error.h"
#include "thread_utils.h"

#include <bsaarchive.h>
#include <utility.h>

#include <QApplication>
#include <QFile>
#include <QProcess>
#include <QWidget>

#include <atomic>
#include <chrono>

using namespace MOShared;

// the exception handler thread_utils.h starts every worker thread with lives in main.cpp
void setExceptionHandlers() {}

namespace
{
const std::string npos_s;

std::wstring W(const QString& s)
{
  return QDir::toNativeSeparators(s).toStdWString();
}

bool has(const std::string& s, const char* part)
{
  return s.find(part) != std::string::npos;
}

// ---------------------------------------------------------------------------------
// windows_error, appconfig
// ---------------------------------------------------------------------------------
void windowsError()
{
  windows_error a("boom", ERROR_FILE_NOT_FOUND);
  CHECK(has(a.what(), "boom"));
  CHECK(has(a.what(), "[2]"));

  // a code Windows has no text for
  windows_error b("odd", 0x7FFFFFF0);
  CHECK(has(b.what(), "(errorcode 2147483632)"));

  // -1 means "the last error of this thread"
  ::SetLastError(ERROR_ACCESS_DENIED);
  windows_error c("denied", -1);
  CHECK(has(c.what(), "[5]"));
  CHECK(::GetLastError() == ERROR_ACCESS_DENIED);

  // the default is the last error too
  ::SetLastError(ERROR_PATH_NOT_FOUND);
  windows_error d("path");
  CHECK(has(d.what(), "[3]"));
  CHECK(::GetLastError() == ERROR_PATH_NOT_FOUND);
}

void appConfig()
{
  CHECK(AppConfig::translationPrefix() == L"organizer");
  CHECK(AppConfig::pluginPath() == L"plugins");
  CHECK(AppConfig::profilesPath() == L"profiles");
  CHECK(AppConfig::modsPath() == L"mods");
  CHECK(AppConfig::downloadPath() == L"downloads");
  CHECK(AppConfig::overwritePath() == L"overwrite");
  CHECK(AppConfig::stylesheetsPath() == L"stylesheets");
  CHECK(AppConfig::cachePath() == L"webcache");
  CHECK(AppConfig::tutorialsPath() == L"tutorials");
  CHECK(AppConfig::logPath() == L"logs");
  CHECK(AppConfig::dumpsDir() == L"crashDumps");
  CHECK(AppConfig::defaultProfileName() == L"Default");
  CHECK(AppConfig::profileTweakIni() == L"profile_tweaks.ini");
  CHECK(AppConfig::logFileName() == L"mo_interface.log");
  CHECK(AppConfig::iniFileName() == L"ModOrganizer.ini");
  CHECK(AppConfig::nxmHandlerExe() == L"nxmhandler.exe");
  CHECK(AppConfig::nxmHandlerIni() == L"nxmhandler.ini");
  CHECK(AppConfig::portableLockFileName() == L"portable.txt");
  CHECK(std::wstring(AppConfig::localSavePlaceholder()) == L"__MOProfileSave__\\");
  CHECK(AppConfig::numLogFiles() == 5);
}

// ---------------------------------------------------------------------------------
// util.cpp
// ---------------------------------------------------------------------------------
std::wstring systemDll(const wchar_t* name)
{
  wchar_t dir[MAX_PATH] = {};
  ::GetSystemDirectoryW(dir, MAX_PATH);
  return std::wstring(dir) + L"\\" + name;
}

void utilStrings(const QString& dir)
{
  const QString file = dir + "/exists.txt";
  kit::write(file);
  const auto wfile = W(file);
  const auto nfile = wfile.empty() ? std::string() : QDir::toNativeSeparators(file).toStdString();

  CHECK(FileExists(nfile));
  CHECK(!FileExists(nfile + ".missing"));
  CHECK(FileExists(wfile));
  CHECK(!FileExists(wfile + L".missing"));
  CHECK(FileExists(W(dir), L"exists.txt"));
  CHECK(!FileExists(W(dir), L"nothere.txt"));

  // UTF-8 both ways, and the empty string
  const std::wstring wide = L"h\u00e9llo \u4e16\u754c";
  const std::string utf8  = ToString(wide, true);
  CHECK(utf8 == "h\xc3\xa9llo \xe4\xb8\x96\xe7\x95\x8c");
  CHECK(ToWString(utf8, true) == wide);
  CHECK(ToString(L"", true).empty());
  CHECK(ToWString("", true).empty());

  // the ANSI or OEM code page, whichever the file functions use
  CHECK(ToString(L"abc", false) == "abc");
  CHECK(ToWString("abc", false) == L"abc");
  ::SetFileApisToOEM();
  CHECK(ToString(L"abc", false) == "abc");
  CHECK(ToWString("abc", false) == L"abc");
  ::SetFileApisToANSI();

  std::string s = "MiXed";
  CHECK(&ToLowerInPlace(s) == &s);
  CHECK(s == "mixed");
  CHECK(ToLowerCopy(std::string("ABC")) == "abc");
  std::wstring ws = L"MiXed \u00c9";
  CHECK(&ToLowerInPlace(ws) == &ws);
  CHECK(ws == L"mixed \u00e9");
  CHECK(ToLowerCopy(std::wstring(L"ABC")) == L"abc");
  const std::wstring_view view = L"VIEW";
  CHECK(ToLowerCopy(view) == L"view");

  CHECK(CaseInsensitiveEqual(L"Hello", L"hELLO"));
  CHECK(!CaseInsensitiveEqual(L"Hello", L"Hello!"));
  CHECK(!CaseInsensitiveEqual(L"Hello", L"Hallo"));

  CHECK(isNxmLink("nxm://skyrim/mods/1"));
  CHECK(isNxmLink("NXM://x"));
  CHECK(!isNxmLink("http://nxm://"));
}

// ---------------------------------------------------------------------------------
// a version resource written into a copy of this exe (UpdateResource), for the version
// readers of util.cpp
// ---------------------------------------------------------------------------------
using Bytes = std::vector<BYTE>;

void put16(Bytes& b, WORD v)
{
  b.push_back(static_cast<BYTE>(v & 0xff));
  b.push_back(static_cast<BYTE>(v >> 8));
}

void put32(Bytes& b, DWORD v)
{
  put16(b, static_cast<WORD>(v & 0xffff));
  put16(b, static_cast<WORD>(v >> 16));
}

void align4(Bytes& b)
{
  while (b.size() % 4 != 0) {
    b.push_back(0);
  }
}

// a version block: length, value length, type, key, value, children
Bytes block(const std::wstring& key, WORD type, WORD valueLength, const Bytes& value,
            const std::vector<Bytes>& kids)
{
  Bytes b;
  put16(b, 0);
  put16(b, valueLength);
  put16(b, type);
  for (wchar_t c : key) {
    put16(b, c);
  }
  put16(b, 0);
  align4(b);
  b.insert(b.end(), value.begin(), value.end());
  // the length leaves out the padding after the block; the next block starts aligned
  for (const auto& k : kids) {
    align4(b);
    b.insert(b.end(), k.begin(), k.end());
  }
  b[0] = static_cast<BYTE>(b.size() & 0xff);
  b[1] = static_cast<BYTE>(b.size() >> 8);
  return b;
}

Bytes stringEntry(const std::wstring& key, const std::wstring& value)
{
  Bytes v;
  for (wchar_t c : value) {
    put16(v, c);
  }
  put16(v, 0);
  return block(key, 1, static_cast<WORD>(value.size() + 1), v, {});
}

// fixed: with the VS_FIXEDFILEINFO; language: the string table's key; product: its
// "ProductVersion"
Bytes versionBlob(bool fixed, DWORD fileFlags, WORD major, WORD minor, WORD patch, WORD build,
                  const std::wstring& language, const std::wstring& product)
{
  Bytes value;
  if (fixed) {
    put32(value, 0xFEEF04BD);
    put32(value, 0x00010000);
    put32(value, (DWORD(major) << 16) | minor);
    put32(value, (DWORD(patch) << 16) | build);
    put32(value, (DWORD(major) << 16) | minor);
    put32(value, (DWORD(patch) << 16) | build);
    put32(value, 0x3f);
    put32(value, fileFlags);
    put32(value, VOS_NT_WINDOWS32);
    put32(value, VFT_APP);
    put32(value, 0);
    put32(value, 0);
    put32(value, 0);
  }
  std::vector<Bytes> tables;
  if (!language.empty()) {
    tables.push_back(
        block(language, 1, 0, {}, {stringEntry(L"ProductVersion", product)}));
  }
  return block(L"VS_VERSION_INFO", 0, static_cast<WORD>(value.size()), value,
               {block(L"StringFileInfo", 1, 0, {}, tables)});
}

// a copy of this exe with the version resource, or an empty path
QString withVersion(const QString& dir, const QString& name, const Bytes& blob)
{
  wchar_t self[MAX_PATH * 2] = {};
  ::GetModuleFileNameW(nullptr, self, MAX_PATH * 2);
  const QString target = dir + "/" + name;
  QFile::remove(target);
  if (!QFile::copy(QString::fromWCharArray(self), target)) {
    return {};
  }
  const auto wtarget = W(target);
  HANDLE h           = ::BeginUpdateResourceW(wtarget.c_str(), FALSE);
  if (!h) {
    return {};
  }
  const bool ok = ::UpdateResourceW(h, RT_VERSION, MAKEINTRESOURCEW(1),
                                    MAKELANGID(LANG_ENGLISH, SUBLANG_ENGLISH_US),
                                    const_cast<BYTE*>(blob.data()),
                                    static_cast<DWORD>(blob.size()));
  const bool ended = ::EndUpdateResourceW(h, ok ? FALSE : TRUE);
  return (ok && ended) ? target : QString();
}

void fileVersions(const QString& dir)
{
  // a system DLL has both
  const auto k32 = systemDll(L"kernel32.dll");
  const auto fixed = GetFileVersion(k32);
  CHECK(fixed.dwSignature == 0xFEEF04BD);
  CHECK(fixed.dwFileVersionMS != 0);

  // nothing to read
  bool threw = false;
  try {
    GetFileVersion(L"C:\\no\\such\\file.dll");
  } catch (const windows_error&) {
    threw = true;
  }
  CHECK(threw);
  threw = false;
  try {
    GetFileVersionString(L"C:\\no\\such\\file.dll");
  } catch (const windows_error&) {
    threw = true;
  }
  CHECK(threw);

  // Windows won't even report the size of a version block with no fixed part
  const auto noFixed =
      withVersion(dir, "nofixed.exe", versionBlob(false, 0, 1, 2, 3, 4, L"040904B0", L"1.2.3.4"));
  CHECK(!noFixed.isEmpty());
  if (!noFixed.isEmpty()) {
    for (int i = 0; i < 2; ++i) {
      threw = false;
      try {
        if (i == 0) {
          GetFileVersion(W(noFixed));
        } else {
          GetFileVersionString(W(noFixed));
        }
      } catch (const windows_error&) {
        threw = true;
      }
      CHECK(threw);
    }
  }

  // both parts, with the en-US string table
  const auto good =
      withVersion(dir, "good.exe", versionBlob(true, 0, 1, 2, 3, 4, L"040904B0", L"1.2.3.4"));
  CHECK(!good.isEmpty());
  if (!good.isEmpty()) {
    CHECK(GetFileVersionString(W(good)) == L"1.2.3.4");
    CHECK(GetFileVersion(W(good)).dwFileVersionMS == ((1u << 16) | 2u));

    // the file changes between the size and the read (a game updated in that instant):
    // thrown, no version made up
    faultseam::FailImport<BOOL, LPCWSTR, DWORD, DWORD, LPVOID> reads(
        "GetFileVersionInfoW", nullptr, FALSE, ERROR_RESOURCE_TYPE_NOT_FOUND);
    for (int i = 0; i < 2; ++i) {
      threw = false;
      try {
        if (i == 0) {
          GetFileVersion(W(good));
        } else {
          GetFileVersionString(W(good));
        }
      } catch (const windows_error&) {
        threw = true;
      }
      CHECK(threw);
    }
    CHECK(reads.failed() == 2);
  }

  const auto noString = withVersion(
      dir, "nostring.exe", versionBlob(true, 0, 1, 2, 3, 4, L"040704B0", L"1.2.3.4"));
  CHECK(!noString.isEmpty());
  if (!noString.isEmpty()) {
    CHECK((GetFileVersion(W(noString)).dwFileVersionMS >> 16) == 1);
    threw = false;
    try {
      GetFileVersionString(W(noString));
    } catch (const windows_error&) {
      threw = true;
    }
    CHECK(threw);
  }

  // a file with no resources at all
  const QString plain = dir + "/plain.txt";
  kit::write(plain);
  threw = false;
  try {
    GetFileVersion(W(plain));
  } catch (const windows_error&) {
    threw = true;
  }
  CHECK(threw);
}

// what createVersionInfo() makes of this process, run in a copy with the resource
QString versionOfCopy(const QString& exe)
{
  QProcess p;
  p.start(exe, {"--print-version"});
  p.waitForFinished(30000);
  return QString::fromUtf8(p.readAllStandardOutput()).trimmed();
}

void processVersions(const QString&)
{
  // the copies run from this exe's folder, where the DLLs they need are
  const QString dir = QCoreApplication::applicationDirPath();
  // not a pre-release: just the four numbers
  const auto plain = withVersion(
      dir, "v-release.exe", versionBlob(true, 0, 3, 4, 5, 6, L"040904B0", L"3.4.5.6"));
  CHECK(!plain.isEmpty());
  if (!plain.isEmpty()) {
    CHECK(versionOfCopy(plain) ==
          MOBase::VersionInfo(3, 4, 5, 6).canonicalString());
  }

  // pre-release flag and a product string with no letters: pre-alpha
  const auto pre = withVersion(
      dir, "v-prealpha.exe",
      versionBlob(true, VS_FF_PRERELEASE, 3, 4, 5, 6, L"040904B0", L"3.4.5.6"));
  CHECK(!pre.isEmpty());
  if (!pre.isEmpty()) {
    CHECK(versionOfCopy(pre) ==
          MOBase::VersionInfo(3, 4, 5, 6, MOBase::VersionInfo::RELEASE_PREALPHA)
              .canonicalString());
  }

  // pre-release flag and a product string that says what it is
  const auto beta = withVersion(
      dir, "v-beta.exe",
      versionBlob(true, VS_FF_PRERELEASE, 3, 4, 5, 6, L"040904B0", L"3.4.5-beta.6"));
  CHECK(!beta.isEmpty());
  if (!beta.isEmpty()) {
    CHECK(versionOfCopy(beta) == MOBase::VersionInfo(QString("3.4.5-beta.6")).canonicalString());
  }
  for (const auto& f : {plain, pre, beta}) {
    QFile::remove(f);
  }
}

void threadName()
{
  SetThisThreadName("shared_test worker");
  SetThisThreadName("");
  // once the function pointer is cached, the second call goes straight to it
  std::thread t([] {
    SetThisThreadName("another");
  });
  t.join();
  CHECK(true);
}

// SHFileOperationW as the test answers it: deleting the files itself, or giving up as
// the shell does when the user cancels its own question
bool g_shellDeletes     = true;
FILEOP_FLAGS g_shellFlags = 0;
HWND g_shellWindow      = nullptr;

int WINAPI fakeFileOperation(SHFILEOPSTRUCTW* operation)
{
  g_shellFlags  = operation->fFlags;
  g_shellWindow = operation->hwnd;
  if (!g_shellDeletes) {
    operation->fAnyOperationsAborted = TRUE;
    return 1223;  // ERROR_CANCELLED
  }
  for (const wchar_t* p = operation->pFrom; *p != L'\0'; p += wcslen(p) + 1) {
    ::DeleteFileW(p);
  }
  return 0;
}

void shellRemoves(const QString& dir)
{
  CHECK(shellRemove({}, false, nullptr).removed());

  const QString a = dir + "/rm/a.txt";
  const QString b = dir + "/rm/sub/b.txt";
  kit::write(a);
  kit::write(b);
  auto r = shellRemove({a, dir + "/rm/sub"}, false, nullptr);
  CHECK(r.removed());
  CHECK(r.error == 0);
  CHECK(!QFileInfo::exists(a));
  CHECK(!QFileInfo::exists(dir + "/rm/sub"));

  // to the Recycle Bin, with a widget to own the operation
  // what isn't there is not an error and isn't left
  r = shellRemove({dir + "/rm/never-existed.txt"}, false, nullptr);
  CHECK(r.removed());

  // the Recycle Bin is the user's: the shell call is the test's own from here on
  ULONG_PTR real = 0;
  shellseam::replaceImport("SHFileOperationW", &fakeFileOperation, real, nullptr);
  QWidget parent;
  const QString c = dir + "/rm/c.txt";
  kit::write(c);
  g_shellDeletes = true;
  r              = shellRemove({c}, true, &parent);
  CHECK(r.removed());
  CHECK(!QFileInfo::exists(c));
  CHECK(g_shellFlags == (FOF_NOCONFIRMATION | FOF_ALLOWUNDO | FOF_WANTNUKEWARNING));
  CHECK(g_shellWindow == reinterpret_cast<HWND>(parent.winId()));

  // a file another program holds: the shell asks, the user gives up, and what is
  // still there is named
  const QString held = dir + "/rm/held.txt";
  kit::write(held);
  g_shellDeletes = false;
  r              = shellRemove({held, c}, false, nullptr);
  CHECK(!r.removed() && r.aborted && r.error == 1223);
  CHECK(r.remaining == QStringList{held});
  shellseam::replaceImport<decltype(&fakeFileOperation)>("SHFileOperationW", nullptr,
                                                         real, nullptr);
  CHECK(QFile::remove(held));
}

void translators(const QString& dir)
{
  // the translators it installs come from translations\<name>_<language>.qm beside the exe
  const QString tdir = QCoreApplication::applicationDirPath() + "/translations";
  QDir().mkpath(tdir);
  // a minimal valid .qm: the magic and a dependencies block naming nothing that exists
  QByteArray qm;
  const unsigned char magic[] = {0x3c, 0xb8, 0x64, 0x18, 0xca, 0xef, 0x9c, 0x95,
                                 0xcd, 0x21, 0x1c, 0xbf, 0x60, 0xa1, 0xbd, 0xdd};
  qm.append(reinterpret_cast<const char*>(magic), sizeof(magic));
  QByteArray deps;
  {
    QDataStream ds(&deps, QIODevice::WriteOnly);
    ds << QString("mo2r-orgtest-nothing");
  }
  qm.append(char(0x96));
  const quint32 len = static_cast<quint32>(deps.size());
  for (int i = 3; i >= 0; --i) {
    qm.append(char((len >> (8 * i)) & 0xff));
  }
  qm.append(deps);
  kit::write(tdir + "/revamped_fr.qm", qm);

  InstallLanguageTranslators("en");  // nothing to remove; English needs no files
  CHECK(!kit::logHas("localization file"));
  CHECK(qApp->property("mo2Language").toString() == "en");

  InstallLanguageTranslators("fr");  // removes the four of "en"; finds revamped_fr
  CHECK(kit::logHas("localization file qt_fr not found"));
  CHECK(qApp->property("mo2Language").toString() == "fr");

  InstallLanguageTranslators("");  // the system locale
  InstallLanguageTranslator("revamped");
  QFile::remove(tdir + "/revamped_fr.qm");
  QDir(tdir).rmdir(".");
  (void)dir;
}

// ---------------------------------------------------------------------------------
// envfs.cpp: the NT directory walker and its thread pool
// ---------------------------------------------------------------------------------
struct Seen
{
  std::vector<std::wstring> dirsStart;
  std::vector<std::wstring> dirsEnd;
  std::vector<std::wstring> files;
  std::vector<uint64_t> sizes;
};

void seenDirStart(void* cx, std::wstring_view p)
{
  static_cast<Seen*>(cx)->dirsStart.emplace_back(p);
}
void seenDirEnd(void* cx, std::wstring_view p)
{
  static_cast<Seen*>(cx)->dirsEnd.emplace_back(p);
}
void seenFile(void* cx, std::wstring_view p, FILETIME, uint64_t size)
{
  static_cast<Seen*>(cx)->files.emplace_back(p);
  static_cast<Seen*>(cx)->sizes.push_back(size);
}

struct Job
{
  static inline std::atomic<int> runs{0};
  static inline std::atomic<int> sleepMs{0};
  void run()
  {
    if (sleepMs > 0) {
      std::this_thread::sleep_for(std::chrono::milliseconds(sleepMs.load()));
    }
    ++runs;
  }
};

void walker(const QString& dir)
{
  const QString root = dir + "/walk";
  kit::write(root + "/a.txt", "12345");
  kit::write(root + "/sub/b.txt", "1234567890");
  kit::write(root + "/sub/deeper/c.txt", "z");
  QDir().mkpath(root + "/emptydir");

  Seen seen;
  env::forEachEntry(W(root), &seen, seenDirStart, seenDirEnd, seenFile);
  CHECK(seen.files.size() == 3);
  CHECK(seen.dirsStart.size() == 3);
  CHECK(seen.dirsEnd.size() == 3);
  auto endsWith = [&](const std::vector<std::wstring>& v, const std::wstring& tail) {
    for (const auto& s : v) {
      if (s.size() >= tail.size() && s.compare(s.size() - tail.size(), tail.size(), tail) == 0) {
        return true;
      }
    }
    return false;
  };
  CHECK(endsWith(seen.files, L"b.txt"));
  CHECK(endsWith(seen.dirsStart, L"emptydir"));
  CHECK(std::find(seen.sizes.begin(), seen.sizes.end(), 10u) != seen.sizes.end());

  // a \??\ path is used as it is; a \\server\share one gets the UNC prefix
  Seen nt;
  env::DirectoryWalker w;
  w.forEachEntry(L"\\??\\" + W(root), &nt, seenDirStart, seenDirEnd, seenFile);
  CHECK(nt.files.size() == 3);
  Seen unc;
  w.forEachEntry(L"\\\\localhost\\" + std::wstring(1, root.at(0).toLatin1()) + L"$" +
                     W(root).substr(2),
                 &unc, seenDirStart, seenDirEnd, seenFile);
  CHECK(unc.files.size() == 3 || unc.files.empty());

  // the same walker again reuses its buffers; no directory callbacks skips the folders
  Seen again;
  w.forEachEntry(W(root), &again, nullptr, nullptr, seenFile);
  CHECK(again.files.size() == 1);

  // a folder that isn't there
  env::WalkControl control;
  env::setWalkControl(&control);
  Seen missing;
  env::forEachEntry(W(root + "/nope"), &missing, seenDirStart, seenDirEnd, seenFile);
  CHECK(kit::logHas("failed to open directory"));
  CHECK(control.errors == 1);

  // a file where a folder is: it opens, but can't be listed
  env::forEachEntry(W(root + "/a.txt"), &missing, seenDirStart, seenDirEnd, seenFile);
  CHECK(kit::logHas("failed to read directory"));
  CHECK(control.errors == 2);

  // cancelled before it starts
  std::atomic_bool cancel{true};
  control.cancel = &cancel;
  Seen cancelled;
  env::forEachEntry(W(root), &cancelled, seenDirStart, seenDirEnd, seenFile);
  CHECK(cancelled.files.empty());
  control.cancel = nullptr;

  // a chain of folders deeper than the limit (a link to a parent folder looks the same)
  QString deep = dir + "/deep";
  for (int i = 0; i < 70; ++i) {
    deep += "/d";
  }
  QDir().mkpath("//?/" + deep);
  kit::write("//?/" + deep + "/leaf.txt");
  Seen deepSeen;
  control.errors = 0;
  env::forEachEntry(W(dir + "/deep"), &deepSeen, seenDirStart, seenDirEnd, seenFile);
  CHECK(kit::logHas("folders deep"));
  CHECK(control.errors == 1);
  CHECK(deepSeen.files.empty());
  env::setWalkControl(nullptr);

  // without a control the errors are just logged
  env::forEachEntry(W(root + "/nope"), &missing, seenDirStart, seenDirEnd, seenFile);
  CHECK(kit::logHas("failed to open directory"));

  // more closer threads, then back to one
  env::setHandleCloserThreadCount(3);
  Seen threaded;
  env::forEachEntry(W(root), &threaded, seenDirStart, seenDirEnd, seenFile);
  CHECK(threaded.files.size() == 3);
  env::setHandleCloserThreadCount(1);
}

void threadPool()
{
  Job::runs    = 0;
  Job::sleepMs = 30;
  {
    env::ThreadPool<Job> pool(2);
    // more jobs than threads: request() waits for a free one
    for (int i = 0; i < 5; ++i) {
      pool.request();
    }
    pool.waitForAll();
    CHECK(Job::runs == 5);
    pool.setMax(3);
    pool.stopAndJoin();
  }
  {
    // never used: the destructor stops threads that are still waiting
    env::ThreadPool<Job> idle(2);
  }
  Job::sleepMs = 0;
}

void parallelMapWorks()
{
  std::vector<int> v(200, 1);
  std::atomic<int> sum{0};
  parallelMap(
      v.begin(), v.end(),
      [&](int x) {
        sum += x;
      },
      4);
  CHECK(sum == 200);
  parallelMap(
      v.begin(), v.begin(),
      [&](int) {
        sum += 1000;
      },
      2);
  CHECK(sum == 200);
}

// ---------------------------------------------------------------------------------
// DirectoryStats
// ---------------------------------------------------------------------------------
void directoryStats()
{
  DirectoryStats a;
  CHECK(a.dirTimes.count() == 0);
  CHECK(a.originCreate == 0);
  CHECK(a.filesAssignedInRegister == 0);

  DirectoryStats b;
  b.dirTimes                = std::chrono::nanoseconds(1'000'000'000);
  b.fileTimes               = std::chrono::nanoseconds(2'000'000'000);
  b.sortTimes               = std::chrono::nanoseconds(3'000'000'000);
  b.subdirLookupTimes       = std::chrono::nanoseconds(4'000'000'000);
  b.addDirectoryTimes       = std::chrono::nanoseconds(5'000'000'000);
  b.filesLookupTimes        = std::chrono::nanoseconds(6'000'000'000);
  b.addFileTimes            = std::chrono::nanoseconds(7'000'000'000);
  b.addOriginToFileTimes    = std::chrono::nanoseconds(8'000'000'000);
  b.addFileToOriginTimes    = std::chrono::nanoseconds(9'000'000'000);
  b.addFileToRegisterTimes  = std::chrono::nanoseconds(10'000'000'000);
  b.originExists            = 1;
  b.originCreate            = 2;
  b.originsNeededEnabled    = 3;
  b.subdirExists            = 4;
  b.subdirCreate            = 5;
  b.fileExists              = 6;
  b.fileCreate              = 7;
  b.filesInsertedInRegister = 8;
  b.filesAssignedInRegister = 9;

  a += b;
  a += b;
  CHECK(a.dirTimes.count() == 2'000'000'000);
  CHECK(a.addFileToRegisterTimes.count() == 20'000'000'000);
  CHECK(a.originCreate == 4);
  CHECK(a.filesAssignedInRegister == 18);

  CHECK(b.toCsv() == "1,2,3,4,5,6,7,8,9,10,1,2,3,4,5,6,7,8,9");
  CHECK(QString::fromStdString(DirectoryStats::csvHeader()).split(',').size() == 19);
  CHECK(has(DirectoryStats::csvHeader(), "filesAssignedInRegister"));
}

// ---------------------------------------------------------------------------------
// the tree
// ---------------------------------------------------------------------------------
struct Mods
{
  QString a, b, c, bsaDir;
  explicit Mods(const QString& dir)
  {
    a = dir + "/ModA";
    b = dir + "/ModB";
    c = dir + "/ModC";
    kit::write(a + "/readme.txt", "a");
    kit::write(a + "/only_a.txt", "a");
    kit::write(a + "/textures/a.dds", "a");
    kit::write(a + "/textures/sub/b.dds", "a");
    QDir().mkpath(a + "/empty_dir");
    kit::write(b + "/readme.txt", "bb");
    kit::write(b + "/textures/a.dds", "bb");
    kit::write(b + "/meshes/m.nif", "bb");
    kit::write(c + "/textures/a.dds", "ccc");
  }
};

FileEntryPtr search(DirectoryEntry& root, const wchar_t* path)
{
  return root.searchFile(path);
}

void fileEntryOrdering(const QString& dir)
{
  // origins are told apart by priority; a file's alternatives are sorted behind its origin
  DirectoryStats stats;
  DirectoryEntry root(L"data", nullptr, 0);
  auto& o1 = root.createOrigin(L"low", W(dir + "/low"), 1, stats);
  auto& o2 = root.createOrigin(L"mid", W(dir + "/mid"), 2, stats);
  auto& o3 = root.createOrigin(L"high", W(dir + "/high"), 3, stats);
  auto& on = root.createOrigin(L"neg", W(dir + "/neg"), -1, stats);
  FILETIME ft = {1, 2};

  // added from the highest down: each lower one is an alternative, inserted by priority
  auto f = root.getFileRegister()->createFile(L"f.txt", &root, stats);
  f->addOrigin(o3.getID(), ft, L"", -1);
  f->addOrigin(o1.getID(), ft, L"", -1);
  f->addOrigin(o2.getID(), ft, L"", -1);
  CHECK(f->getOrigin() == o3.getID());
  CHECK(f->getAlternatives().size() == 2);
  CHECK(f->getAlternatives()[0].originID() == o2.getID());
  CHECK(f->getAlternatives()[1].originID() == o1.getID());
  // the same origin twice changes nothing, as an origin or an alternative
  f->addOrigin(o3.getID(), ft, L"", -1);
  f->addOrigin(o1.getID(), ft, L"", -1);
  CHECK(f->getAlternatives().size() == 2);
  bool archive = true;
  CHECK(f->getOrigin(archive) == o3.getID());
  CHECK(!archive);
  CHECK(f->getFileTime().dwLowDateTime == 1);
  f->setFileTime({7, 8});
  CHECK(f->getFileTime().dwHighDateTime == 8);
  CHECK(f->getFileSize() == FileEntry::NoFileSize);
  f->setFileSize(10, 20);
  CHECK(f->getFileSize() == 10);
  CHECK(f->getCompressedFileSize() == 20);
  CHECK(f->getParent() == &root);
  CHECK(f->getName() == L"f.txt");
  CHECK(f->getIndex() == 0);

  // a lower origin goes last when no alternative is lower
  auto g = root.getFileRegister()->createFile(L"g.txt", &root, stats);
  g->addOrigin(o3.getID(), ft, L"", -1);
  g->addOrigin(o2.getID(), ft, L"", -1);
  g->addOrigin(o1.getID(), ft, L"", -1);
  CHECK(g->getAlternatives().size() == 2);
  CHECK(g->getAlternatives()[1].originID() == o1.getID());

  // removing: an alternative, then the origin (the best alternative takes over)
  CHECK(!g->removeOrigin(o1.getID()));
  CHECK(g->getAlternatives().size() == 1);
  CHECK(!g->removeOrigin(99));  // not an origin of this file: nothing changes
  CHECK(g->getAlternatives().size() == 1);
  CHECK(!g->removeOrigin(o3.getID()));
  CHECK(g->getOrigin() == o2.getID());
  CHECK(g->removeOrigin(o2.getID()));  // the last one: the file is gone
  CHECK(g->getOrigin() == -1);

  // several loose alternatives: the highest priority wins
  auto h = root.getFileRegister()->createFile(L"h.txt", &root, stats);
  h->addOrigin(o3.getID(), ft, L"", -1);
  h->addOrigin(o1.getID(), ft, L"", -1);
  h->addOrigin(o2.getID(), ft, L"", -1);
  CHECK(!h->removeOrigin(o3.getID()));
  CHECK(h->getOrigin() == o2.getID());

  // alternatives added from the lowest priority up: the origin that goes is the first of
  // them and the highest of the rest takes over
  auto asc = root.getFileRegister()->createFile(L"asc.txt", &root, stats);
  asc->addOrigin(o1.getID(), ft, L"", -1);
  asc->addOrigin(o2.getID(), ft, L"", -1);
  asc->addOrigin(o3.getID(), ft, L"", -1);
  CHECK(!asc->removeOrigin(o3.getID()));
  CHECK(asc->getOrigin() == o2.getID());

  // an archived alternative first and a loose one after it: the loose one takes over
  auto mix = root.getFileRegister()->createFile(L"mix.txt", &root, stats);
  mix->addOrigin(o1.getID(), ft, L"one.bsa", 1);
  mix->addOrigin(o2.getID(), ft, L"", -1);
  mix->addOrigin(o3.getID(), ft, L"", -1);
  CHECK(!mix->removeOrigin(o3.getID()));
  CHECK(mix->getOrigin() == o2.getID());
  CHECK(!mix->isFromArchive());

  // archives: file in o1's archive and in o2's, plus a loose one
  const std::wstring bsa1 = L"one.bsa", bsa2 = L"two.bsa";
  auto k = root.getFileRegister()->createFile(L"k.txt", &root, stats);
  k->addOrigin(o1.getID(), ft, bsa1, 1);   // origin: archive order 1
  k->addOrigin(o2.getID(), ft, bsa2, 5);   // higher priority: becomes the origin
  k->addOrigin(on.getID(), ft, bsa2, 3);   // lower: alternative
  CHECK(k->isFromArchive());
  CHECK(k->isFromArchive(bsa1));
  CHECK(k->isFromArchive(bsa2));
  CHECK(!k->isFromArchive(L"three.bsa"));
  CHECK(k->getArchive().name() == bsa2);
  CHECK(k->getArchive().order() == 5);
  // a loose copy replaces an archived origin even with a lower priority
  auto l = root.getFileRegister()->createFile(L"l.txt", &root, stats);
  l->addOrigin(o3.getID(), ft, bsa1, 1);
  l->addOrigin(o1.getID(), ft, L"", -1);
  CHECK(l->getOrigin() == o1.getID());
  CHECK(!l->isFromArchive());
  CHECK(l->getAlternatives().size() == 1);
  // the same one again: the previous origin is already an alternative
  // the origin that had the archived copy now has the loose one too: it is the origin
  // again, and the loose copy of o1 goes behind it next to the archived copy
  l->addOrigin(o3.getID(), ft, L"", -1);
  CHECK(l->getOrigin() == o3.getID());
  CHECK(!l->isFromArchive());
  CHECK(l->getAlternatives().size() == 2);

  // removing the origin when the alternatives are archives and loose files
  auto m = root.getFileRegister()->createFile(L"m.txt", &root, stats);
  m->addOrigin(o1.getID(), ft, bsa1, 1);
  m->addOrigin(o2.getID(), ft, bsa2, 2);
  m->addOrigin(o3.getID(), ft, L"", -1);  // loose: the origin, archives behind it
  CHECK(m->getOrigin() == o3.getID());
  CHECK(m->getAlternatives().size() == 2);
  CHECK(!m->removeOrigin(o3.getID()));
  CHECK(m->getOrigin() == o2.getID());  // archive order 2 beats 1
  CHECK(m->getArchive().order() == 2);

  // archive, loose: the loose one wins over the archived
  auto n = root.getFileRegister()->createFile(L"n.txt", &root, stats);
  n->addOrigin(o2.getID(), ft, bsa2, 2);
  n->addOrigin(o3.getID(), ft, bsa1, 1);
  n->addOrigin(o1.getID(), ft, L"", -1);  // loose with the lowest priority: still the origin
  CHECK(n->getOrigin() == o1.getID());
  CHECK(!n->removeOrigin(o1.getID()));
  CHECK(n->getOrigin() == o2.getID());  // both alternatives are archives: order 2 beats order 1

  // an alternative list that mixes both kinds, the archive first and then the loose
  auto p = root.getFileRegister()->createFile(L"p.txt", &root, stats);
  p->addOrigin(o3.getID(), ft, L"", -1);
  p->addOrigin(o1.getID(), ft, bsa1, 1);
  p->addOrigin(o2.getID(), ft, L"", -1);
  CHECK(!p->removeOrigin(o3.getID()));
  CHECK(p->getOrigin() == o2.getID());

  // sortOrigins: loose by priority (a negative one last), archives by order (negative last),
  // archives behind loose files
  auto q = root.getFileRegister()->createFile(L"q.txt", &root, stats);
  q->addOrigin(on.getID(), ft, L"", -1);
  q->addOrigin(o1.getID(), ft, bsa1, 4);
  q->addOrigin(o2.getID(), ft, bsa2, -1);
  q->addOrigin(o3.getID(), ft, L"", -1);
  q->sortOrigins();
  CHECK(q->getOrigin() == on.getID());  // priority -1 counts as the highest
  // archives with the order unknown (negative) either side of the comparison
  auto qa = root.getFileRegister()->createFile(L"qa.txt", &root, stats);
  qa->addOrigin(o1.getID(), ft, L"a.bsa", 5);
  qa->addOrigin(o2.getID(), ft, L"b.bsa", -1);
  qa->addOrigin(o3.getID(), ft, L"c.bsa", 3);
  qa->addOrigin(on.getID(), ft, L"d.bsa", -2);
  qa->sortOrigins();
  CHECK(qa->getArchive().order() < 0);
  root.getFileRegister()->sortOrigins();

  auto r = root.getFileRegister()->createFile(L"r.txt", &root, stats);
  r->addOrigin(o1.getID(), ft, bsa1, 4);
  r->addOrigin(o2.getID(), ft, bsa2, 9);
  r->addOrigin(o3.getID(), ft, L"three.bsa", -1);
  r->sortOrigins();
  CHECK(r->getArchive().order() == -1);  // negative order sorts as the last one

  // full paths: an origin that doesn't have the file gives nothing
  CHECK(f->getFullPath(12345).empty());
  CHECK(f->getFullPath() == W(dir + "/high") + L"\\f.txt");
  CHECK(f->getFullPath(o1.getID()) == W(dir + "/low") + L"\\f.txt");
  CHECK(f->getRelativePath() == L"\\f.txt");

  // the register
  CHECK(root.getFileRegister()->highestCount() >= 10);
  CHECK(!root.getFileRegister()->getFile(100000));
  CHECK(!root.getFileRegister()->removeFile(100000));
  CHECK(kit::logHas("invalid file index for remove"));
  CHECK(root.getFileRegister()->removeFile(g->getIndex()));
  CHECK(!root.getFileRegister()->removeFile(g->getIndex()));  // already gone
  CHECK(kit::logHas("invalid file index for remove"));
}

void archiveOrigins()
{
  // made without arguments, they are empty: no archive, no order
  DataArchiveOrigin none;
  CHECK(!none.isValid());
  CHECK(none.order() == -1);
  CHECK(none.name().empty());
  FileAlternative alt;
  CHECK(alt.originID() == -1);
  CHECK(!alt.isFromArchive());
  FileAlternative archived(3, DataArchiveOrigin(L"x.bsa", 2));
  CHECK(archived.originID() == 3);
  CHECK(archived.isFromArchive());
  CHECK(archived.archive().order() == 2);
}

void originConnection()
{
  DirectoryStats stats;
  auto conn = boost::make_shared<OriginConnection>();
  auto reg  = boost::make_shared<FileRegister>(conn);

  auto created = conn->getOrCreate(L"One", L"C:\\mods\\One", 5, reg, conn, stats);
  CHECK(created.second);
  CHECK(created.first.getName() == L"One");
  CHECK(created.first.getPriority() == 5);
  auto again = conn->getOrCreate(L"One", L"C:\\mods\\One", 6, reg, conn, stats);
  CHECK(!again.second);
  CHECK(&again.first == &created.first);

  auto& two = conn->createOrigin(L"Two", L"C:\\mods\\Two", 7, reg, conn);
  CHECK(two.getID() != created.first.getID());
  CHECK(conn->exists(L"Two"));
  CHECK(!conn->exists(L"Three"));
  CHECK(&conn->getByID(two.getID()) == &two);
  CHECK(conn->findByID(two.getID()) == &two);
  CHECK(conn->findByID(4242) == nullptr);
  CHECK(&conn->getByName(L"Two") == &two);
  bool threw = false;
  try {
    conn->getByName(L"Three");
  } catch (const std::runtime_error& e) {
    threw = has(e.what(), "invalid origin name");
  }
  CHECK(threw);

  // renaming keeps the lookup in step; the path follows when it ends with the name
  two.setName(L"Twenty");
  CHECK(!conn->exists(L"Two"));
  CHECK(conn->exists(L"Twenty"));
  CHECK(two.getPath() == L"C:\\mods\\Twenty");
  auto& three = conn->createOrigin(L"Three", L"C:\\elsewhere", 1, reg, conn);
  three.setName(L"Tres");
  CHECK(three.getPath() == L"C:\\elsewhere");
  three.setPriority(9);
  CHECK(three.getPriority() == 9);

  // renaming a name nobody knows
  conn->changeNameLookup(L"Nobody", L"Anybody");
  CHECK(kit::logHas("failed to change name lookup"));

  // a short origin path, shorter than the name
  auto& tiny = conn->createOrigin(L"LongName", L"x", 1, reg, conn);
  tiny.setName(L"Other");
  CHECK(tiny.getPath() == L"x");
  CHECK(!tiny.isDisabled());
}

// kind 1: a file at the top, meshes (one stored, one zipped) and textures\armor; kind 2:
// a single sound
void buildBsa(const QString& path, int kind)
{
  BSA::Archive a;
  a.setType(TYPE_FALLOUT3);
  const QString src = path + ".src";
  kit::write(src + "1", "plain contents");
  kit::write(src + "2", QByteArray(5000, 'q'));
  if (kind == 1) {
    auto meshes = a.getRoot()->addFolder("meshes");
    meshes->addFile(a.createFile("a.nif", W(src + "1"), false));
    meshes->addFile(a.createFile("zipped.nif", W(src + "2"), true));
    auto armor = a.getRoot()->addFolder("textures\\armor");
    armor->addFile(a.createFile("b.dds", W(src + "1"), false));
  } else {
    a.getRoot()->addFolder("sounds")->addFile(a.createFile("x.wav", W(src + "1"), false));
  }
  CHECK(a.write(std::filesystem::path(W(path))) == BSA::ERROR_NONE);
  QFile::remove(src + "1");
  QFile::remove(src + "2");
}

struct Ba2File
{
  std::string name;
  uint32_t packed, unpacked;
};

// a general archive (BA2 "GNRL"): the only kind that tells a file's unpacked size up front
void buildBa2(const QString& path, const std::vector<Ba2File>& files)
{
  Bytes b;
  auto str = [&](const char* s) {
    for (; *s; ++s) {
      b.push_back(static_cast<BYTE>(*s));
    }
  };
  str("BTDX");
  put32(b, 1);
  str("GNRL");
  put32(b, static_cast<DWORD>(files.size()));
  const uint64_t dataStart  = 24 + 36 * files.size();
  const uint64_t nameTable  = dataStart + 16;
  put32(b, static_cast<DWORD>(nameTable));
  put32(b, 0);
  for (const auto& f : files) {
    put32(b, 0x11111111);
    str("nif");
    b.push_back(0);
    put32(b, 0x22222222);
    put32(b, 0x00100100);
    put32(b, static_cast<DWORD>(dataStart));
    put32(b, 0);
    put32(b, f.packed);
    put32(b, f.unpacked);
    put32(b, 0xBAADF00D);
  }
  for (int i = 0; i < 16; ++i) {
    b.push_back(0);
  }
  for (const auto& f : files) {
    put16(b, static_cast<WORD>(f.name.size()));
    for (char c : f.name) {
      b.push_back(static_cast<BYTE>(c));
    }
  }
  kit::write(path, QByteArray(reinterpret_cast<const char*>(b.data()), static_cast<int>(b.size())));
}

void tree(const QString& dir)
{
  Mods mods(dir);
  DirectoryStats stats;
  DirectoryEntry root(L"data", nullptr, 0);
  CHECK(root.isTopLevel());
  CHECK(root.isEmpty());
  CHECK(!root.hasFiles());
  CHECK(!root.isPopulated());
  CHECK(root.getParent() == nullptr);
  CHECK(root.getName() == L"data");
  CHECK(root.getFiles().empty());
  CHECK(!root.originExists(L"ModA"));
  CHECK(root.findOriginByID(77) == nullptr);

  root.addFromOrigin(L"ModA", W(mods.a), 1, stats);
  env::DirectoryWalker walker;
  root.addFromOrigin(walker, L"ModB", W(mods.b), 2, stats);
  root.addFromOrigin(L"ModC", W(mods.c), 3, stats);
  root.addFromOrigin(L"Empty", L"", 4, stats);  // no folder: nothing to walk
  CHECK(root.isPopulated());
  CHECK(!root.isEmpty());
  CHECK(root.hasFiles());
  CHECK(stats.originCreate == 4);
  CHECK(root.originExists(L"ModA"));
  CHECK(root.getOriginByName(L"ModB").getPriority() == 2);
  const OriginID idA = root.getOriginByName(L"ModA").getID();
  const OriginID idB = root.getOriginByName(L"ModB").getID();
  const OriginID idC = root.getOriginByName(L"ModC").getID();
  CHECK(root.findOriginByID(idA) == &root.getOriginByName(L"ModA"));
  CHECK(&root.getOriginByID(idB) == &root.getOriginByName(L"ModB"));
  bool threw = false;
  try {
    root.getOriginByName(L"Nobody");
  } catch (const std::runtime_error&) {
    threw = true;
  }
  CHECK(threw);

  // the same origin again enables and reuses it
  root.addFromOrigin(L"ModA", W(mods.a), 1, stats);
  CHECK(stats.originExists == 1);
  CHECK(stats.fileExists > 0);
  CHECK(stats.subdirExists > 0);

  // lookups
  CHECK(root.getSubDirectories().size() == 3);  // textures, meshes, empty_dir
  CHECK(root.findSubDirectory(L"Textures") != nullptr);
  CHECK(root.findSubDirectory(L"textures", true) != nullptr);
  CHECK(root.findSubDirectory(L"Textures", true) == nullptr);  // not lower case
  CHECK(root.findSubDirectory(L"nope") == nullptr);
  CHECK(root.findSubDirectoryRecursive(L"textures\\sub") != nullptr);
  CHECK(root.findSubDirectoryRecursive(L"textures/sub/") != nullptr);
  CHECK(root.findSubDirectoryRecursive(L"textures\\nope") == nullptr);
  CHECK(root.findSubDirectoryRecursive(L"nodir\\deeper") == nullptr);
  CHECK(root.findSubDirectoryRecursive(L"") == &root);
  CHECK(root.findFile(L"README.txt") != nullptr);
  CHECK(root.findFile(L"readme.txt", true) != nullptr);
  CHECK(root.findFile(L"README.txt", true) == nullptr);
  CHECK(root.findFile(L"missing.txt") == nullptr);
  CHECK(root.findFile(DirectoryEntryFileKey(L"readme.txt")) != nullptr);
  CHECK(root.getFiles().size() == 2);

  // the winner of each file
  auto readme = root.findFile(L"readme.txt");
  CHECK(readme->getOrigin() == idB);
  CHECK(readme->getAlternatives().size() == 1);
  auto dds = search(root, L"textures\\a.dds");
  CHECK(dds && dds->getOrigin() == idC);
  CHECK(dds->getAlternatives().size() == 2);
  CHECK(dds->getFullPath() == W(mods.c) + L"\\textures\\a.dds");
  CHECK(dds->getFullPath(idA) == W(mods.a) + L"\\textures\\a.dds");
  CHECK(dds->getRelativePath() == L"\\textures\\a.dds");
  CHECK(root.getFileByIndex(dds->getIndex()) == dds);

  // searchFile
  const DirectoryEntry* where = &root;
  CHECK(!root.searchFile(L"", &where) && where == &root);
  CHECK(!root.searchFile(L"*", &where) && where == &root);
  CHECK(!root.searchFile(L"", nullptr));
  CHECK(root.searchFile(L"README.TXT", &where) && where == nullptr);
  CHECK(!root.searchFile(L"textures", &where) && where == root.findSubDirectory(L"textures"));
  CHECK(!root.searchFile(L"nosuchname", &where) && where == nullptr);
  CHECK(root.searchFile(L"textures/sub/b.dds") != nullptr);
  CHECK(!root.searchFile(L"nodir\\x.txt", &where) && where == nullptr);
  CHECK(!root.searchFile(L"textures\\", &where) && where == root.findSubDirectory(L"textures"));

  // anyOrigin: a file of the folder, else one deeper, else the folder's own
  CHECK(root.anyOrigin() >= 0);
  auto* emptyDir = root.findSubDirectory(L"empty_dir");
  CHECK(emptyDir != nullptr);
  CHECK(emptyDir->anyOrigin() == idA);
  auto* texturesDir = root.findSubDirectory(L"textures");
  CHECK(texturesDir->anyOrigin() >= 0);

  // visiting files
  int visited = 0;
  root.forEachFile([&](FileEntry& f) {
    ++visited;
    CHECK(!f.getName().empty());
    return true;
  });
  CHECK(visited == 2);
  visited = 0;
  root.forEachFile([&](FileEntry&) {
    ++visited;
    return false;
  });
  CHECK(visited == 1);
  visited = 0;
  root.forEachFileIndex([&](FileIndex) {
    ++visited;
    return true;
  });
  CHECK(visited == 2);
  visited = 0;
  root.forEachFileIndex([&](FileIndex) {
    ++visited;
    return false;
  });
  CHECK(visited == 1);

  // origins: files, priority, names
  auto& originA = root.getOriginByName(L"ModA");
  CHECK(originA.getFiles().size() == 4);
  CHECK(originA.findFile(dds->getIndex()) == dds);
  CHECK(!originA.containsArchive(L"x.bsa"));
  CHECK(root.getOriginByName(L"ModC").getFiles().size() == 1);

  // the dump skips archived files and lists the rest with their origin
  const QString dumped = dir + "/dump.txt";
  root.dump(W(dumped));
  const QByteArray dump = kit::read(dumped);
  CHECK(dump.contains("Data\\readme.txt\t(ModB)"));
  CHECK(dump.contains("Data\\textures\\sub\\b.dds\t(ModA)"));
  root.dump(W(dir + "/no-such-folder/dump.txt"));
  CHECK(kit::logHas("failed to write list"));
  // the reason is Windows' own message, in the user's language, not the C runtime's
  // English one
  {
    std::string why;
    CHECK(!root.dump(W(dir + "/no-such-folder/dump.txt"), &why));
    CHECK(why == ToString(MOBase::formatSystemMessage(ERROR_PATH_NOT_FOUND), true));
    const std::wstring taken = W(dir + "/taken.txt");
    HANDLE other = CreateFileW(taken.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                               FILE_ATTRIBUTE_NORMAL, nullptr);
    CHECK(other != INVALID_HANDLE_VALUE);
    CHECK(!root.dump(taken, &why));
    CHECK(why == ToString(MOBase::formatSystemMessage(ERROR_SHARING_VIOLATION), true));
    CloseHandle(other);
  }
  // the disk fills up: when the last lines are written, and (a longer list, which
  // the C runtime writes as it goes) halfway
  {
    const std::string full =
        ToString(MOBase::formatSystemMessage(ERROR_DISK_FULL), true);
    faultseam::FailWrites disk(L"ucrtbase.dll", L"dump-full.txt");
    std::string why;
    CHECK(!root.dump(W(dir + "/dump-full.txt"), &why));
    CHECK(why == full && disk.failed() == 1);

    const QString many = dir + "/many";
    for (int i = 0; i < 100; ++i) {
      kit::write(many + "/" + QString(120, 'n') + QString::number(i), "x");
    }
    DirectoryStats manyStats;
    DirectoryEntry longList(L"data", nullptr, 0);
    longList.addFromOrigin(L"Many", W(many), 1, manyStats);
    why.clear();
    CHECK(!longList.dump(W(dir + "/dump-full.txt"), &why));
    CHECK(why == full && disk.failed() >= 2);
    CHECK(kit::logHas("failed to write list"));
  }

  // archives
  const QString bsaDir = dir + "/bsa";
  QDir().mkpath(bsaDir);
  const QString bsa1 = bsaDir + "/Plugin - Meshes.bsa";
  const QString bsa2 = bsaDir + "/Other.bsa";
  buildBsa(bsa1, 1);
  buildBsa(bsa2, 2);
  const QString ba2 = bsaDir + "/Fallout.ba2";
  buildBa2(ba2, {{"props\\box.nif", 0, 100}, {"props\\crate.nif", 0, 0}, {"props\\zip.nif", 50, 400}, {"top.bin", 0, 10}});

  root.addFromBSA(L"ModBsa", W(bsaDir), W(bsa1), 5, 2, stats);
  auto nif = search(root, L"meshes\\a.nif");
  CHECK(nif && nif->isFromArchive());
  CHECK(nif->isFromArchive(L"Plugin - Meshes.bsa"));
  CHECK(nif->getArchive().order() == 2);
  CHECK(nif->getFileSize() != FileEntry::NoFileSize);
  CHECK(search(root, L"meshes\\zipped.nif") != nullptr);
  CHECK(search(root, L"textures\\armor\\b.dds") != nullptr);
  CHECK(root.getOriginByName(L"ModBsa").containsArchive(L"Plugin - Meshes.bsa"));
  CHECK(!root.getOriginByName(L"ModBsa").containsArchive(L"nothing.bsa"));
  // a folder of an archive that holds only archived files knows the origin it was made for
  {
    DirectoryEntry only(L"data", nullptr, 0);
    only.addFromBSA(L"OnlyBsa", W(bsaDir), W(bsa1), 5, 2, stats);
    auto* armorDir = only.findSubDirectoryRecursive(L"textures\\armor");
    CHECK(armorDir != nullptr);
    CHECK(armorDir && armorDir->anyOrigin() == only.getOriginByName(L"OnlyBsa").getID());
    auto* texDir = only.findSubDirectory(L"textures");
    CHECK(texDir && texDir->anyOrigin() == only.getOriginByName(L"OnlyBsa").getID());
  }
  // the archive goes away between its read and its time (a mod updated in that
  // instant): its files are still listed, with no time, and the archive is untouched
  {
    const QByteArray before = kit::read(bsa1);
    // std::filesystem's own calls are linked into the program; the read looks at the
    // archive too, so the calls are counted once and only the last one (its time) fails
    using Look = faultseam::FailImport<BOOL, LPCWSTR, GET_FILEEX_INFO_LEVELS, LPVOID>;
    int calls = 0, fail = -1;
    const auto count = [&](LPCWSTR name, GET_FILEEX_INFO_LEVELS, LPVOID) {
      return faultseam::nameHas(name, L"Plugin - Meshes.bsa") && ++calls == fail;
    };
    {
      DirectoryEntry counted(L"data", nullptr, 0);
      Look looks("GetFileAttributesExW", nullptr, FALSE, ERROR_FILE_NOT_FOUND, count);
      counted.addFromBSA(L"Counted", W(bsaDir), W(bsa1), 5, 2, stats);
    }
    CHECK(calls > 0);
    fail  = calls;
    calls = 0;
    DirectoryEntry timeless(L"data", nullptr, 0);
    {
      Look times("GetFileAttributesExW", nullptr, FALSE, ERROR_FILE_NOT_FOUND, count);
      timeless.addFromBSA(L"Timeless", W(bsaDir), W(bsa1), 5, 2, stats);
      CHECK(times.failed() == 1);
    }
    CHECK(kit::logHas("failed to get last modified date"));
    auto timelessNif = search(timeless, L"meshes\\a.nif");
    CHECK(timelessNif && timelessNif->isFromArchive(L"Plugin - Meshes.bsa"));
    CHECK(kit::read(bsa1) == before);
  }

  // a BA2 tells a file's unpacked size; the sizes are on the entries
  root.addFromBSA(L"ModBa2", W(bsaDir), W(ba2), 6, 4, stats);
  auto box = search(root, L"props\\box.nif");
  CHECK(box && box->getFileSize() == 0 && box->getCompressedFileSize() == 100);
  auto crate = search(root, L"props\\crate.nif");
  CHECK(crate && crate->getCompressedFileSize() == FileEntry::NoFileSize);
  auto zip = search(root, L"props\\zip.nif");
  CHECK(zip && zip->getFileSize() == 50 && zip->getCompressedFileSize() == 400);

  // the file at the top of the BA2 is archived, so the dump leaves it out
  root.dump(W(dumped));
  CHECK(!kit::read(dumped).contains("top.bin"));
  CHECK(kit::read(dumped).contains("(ModC)"));

  // the same archive again: it has a file at the top, which is how the tree tells
  const auto before2 = root.getFileRegister()->highestCount();
  root.addFromBSA(L"ModBa2", W(bsaDir), W(ba2), 6, 4, stats);
  CHECK(root.getFileRegister()->highestCount() == before2);
  CHECK(root.containsArchive(L"Fallout.ba2"));
  CHECK(!root.containsArchive(L"nothing.bsa"));

  // a loose copy beats an archived one even from a lower priority; so a mod that has
  // meshes\a.nif both ways keeps the loose file as the winner
  kit::write(dir + "/ModLoose/meshes/a.nif");
  root.addFromOrigin(L"ModLoose", W(dir + "/ModLoose"), 0, stats);
  nif = search(root, L"meshes\\a.nif");
  CHECK(!nif->isFromArchive());
  CHECK(nif->getOrigin() == root.getOriginByName(L"ModLoose").getID());

  // broken archives are logged and skipped
  kit::write(bsaDir + "/Garbage.bsa", QByteArray(300, 'z'));
  root.addFromBSA(L"ModBad", W(bsaDir), W(bsaDir + "/Garbage.bsa"), 6, 0, stats);
  CHECK(kit::logHas("invalid bsa"));
  kit::write(bsaDir + "/Empty.bsa", "");
  root.addFromBSA(L"ModBad", W(bsaDir), W(bsaDir + "/Empty.bsa"), 6, 0, stats);
  CHECK(kit::logHas("invalid bsa"));
  root.addFromBSA(L"ModBad", W(bsaDir), W(bsaDir + "/Missing.bsa"), 6, 0, stats);
  CHECK(kit::logHas("invalid bsa"));

  // addFromAllBSAs: only the enabled ones, ordered by the plugin they belong to
  std::set<std::wstring> enabled = {L"Other.bsa", L"Plugin - Meshes.bsa"};
  root.addFromAllBSAs(L"ModAll", W(bsaDir), 8,
                      {W(bsa1), W(bsa2), W(bsaDir + "/Third.bsa")}, enabled,
                      {L"Plugin.esp", L"Other.esm", L"Unrelated.esp"}, stats);
  CHECK(root.getOriginByName(L"ModAll").containsArchive(L"Other.bsa"));
  CHECK(search(root, L"sounds\\x.wav")->getArchive().order() == 1);   // Other.bsa goes with Other.esm
  CHECK(search(root, L"meshes\\a.nif")->getOrigin() == root.getOriginByName(L"ModAll").getID());
  CHECK(search(root, L"meshes\\a.nif")->getArchive().order() == 0);   // Plugin - Meshes.bsa goes with Plugin.esp

  // origins: rename, disable, enable
  originA.setName(L"ModA2");
  CHECK(root.originExists(L"ModA2"));
  CHECK(originA.getPath() == W(dir) + L"\\ModA2");
  originA.setPriority(1);
  originA.enable(false);
  CHECK(originA.isDisabled());
  CHECK(originA.getFiles().empty());
  CHECK(!search(root, L"only_a.txt"));  // only ModA had it
  CHECK(!search(root, L"textures\\sub\\b.dds"));
  CHECK(search(root, L"textures\\a.dds") != nullptr);
  DirectoryStats enableStats;
  root.getOriginByName(L"ModB").enable(false, enableStats);
  CHECK(enableStats.originsNeededEnabled == 1);
  CHECK(search(root, L"textures\\a.dds")->getOrigin() == idC);
  CHECK(!search(root, L"meshes\\m.nif"));  // only ModB had it
  // enabling it again doesn't bring the files back; adding the mod again does
  root.getOriginByName(L"ModB").enable(true, enableStats);
  CHECK(!root.getOriginByName(L"ModB").isDisabled());
  root.addFromOrigin(L"ModB", W(mods.b), 2, stats);
  CHECK(search(root, L"meshes\\m.nif") != nullptr);
  root.getOriginByName(L"ModC").enable(false);
  CHECK(search(root, L"textures\\a.dds")->getOrigin() == idB);
  root.getFileRegister()->sortOrigins();

  // removing files and folders
  OriginID gone = -5;
  CHECK(root.removeFile(L"meshes\\m.nif", &gone));
  CHECK(gone == idB);
  CHECK(!root.removeFile(L"meshes\\m.nif"));
  CHECK(!root.removeFile(L"nodir\\x.txt"));
  CHECK(!root.removeFile(L"notthere.txt"));
  CHECK(root.removeFile(L"readme.txt", nullptr));
  CHECK(!root.findFile(L"readme.txt"));
  CHECK(!root.remove(L"readme.txt", &gone));
  root.removeDir(L"textures\\armor");
  CHECK(root.findSubDirectoryRecursive(L"textures\\armor") == nullptr);
  root.removeDir(L"nodir\\sub");
  root.removeDir(L"nosuchdir");
  root.removeDir(L"MESHES");
  CHECK(root.findSubDirectory(L"meshes") == nullptr);

  // a file index the directory doesn't list, and one the register doesn't know
  auto stray = root.getFileRegister()->createFile(L"stray.txt", &root, stats);
  root.removeFile(stray->getIndex());
  CHECK(kit::logHas("can't remove file 'stray.txt'"));
  root.removeFile(static_cast<FileIndex>(999999));
  CHECK(kit::logHas("can't remove file with index 999999"));
  root.removeFiles({stray->getIndex()});

  root.clear();
  CHECK(root.isEmpty());
  CHECK(!root.hasFiles());
}

void treeParts(const QString& dir)
{
  // a sub directory entry made on its own has no register of its own: it uses the parent's
  DirectoryEntry root(L"data", nullptr, 0);
  DirectoryStats stats;
  kit::write(dir + "/m/x/y/z.txt");
  root.addFromOrigin(L"M", W(dir + "/m"), 1, stats);
  auto* x = root.findSubDirectory(L"x");
  CHECK(x && !x->isTopLevel());
  CHECK(x->getParent() == &root);
  CHECK(x->getFileRegister().get() == root.getFileRegister().get());
  auto* y = x->findSubDirectory(L"y");
  CHECK(y && y->hasFiles());
  auto z = y->findFile(L"z.txt");
  CHECK(z && z->getRelativePath() == L"\\x\\y\\z.txt");
  CHECK(z->getFullPath() == W(dir + "/m") + L"\\x\\y\\z.txt");
  // removing a folder removes what it holds and the files' registrations
  root.removeDir(L"x");
  CHECK(!root.getFileRegister()->getFile(z->getIndex()));
}
}  // namespace

int main(int argc, char** argv)
{
  // the copies with a version resource of this exe (processVersions) come back here
  if (argc > 1 && std::strcmp(argv[1], "--print-version") == 0) {
    try {
      std::printf("%s", createVersionInfo().canonicalString().toUtf8().constData());
    } catch (const std::exception& e) {
      std::printf("error: %s", e.what());
    }
    return 0;
  }
  kit::redirect(argc, argv);
  QApplication app(argc, argv);
  kit::captureLog("shared_test");

  const QString dir = kit::scratch("shared");
  windowsError();
  appConfig();
  utilStrings(dir);
  fileVersions(dir);
  threadName();
  shellRemoves(dir);
  translators(dir);
  walker(dir);
  threadPool();
  parallelMapWorks();
  directoryStats();
  fileEntryOrdering(dir);
  archiveOrigins();
  originConnection();
  tree(dir);
  treeParts(dir);
  processVersions(dir);
  return kit::finish("shared_test");
}
