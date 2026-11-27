// MO2 Revamped: tests for the rest of utility.cpp (not shipped): the shell error table, what
// Open/Execute/Explore would launch (the Win32 call is replaced, nothing starts), a custom URL
// handler run for real, the file helpers' failure paths (locked files and folders, files past
// MAX_PATH, targets that exist), message boxes dismissed by a watcher thread, SHFileOperation's
// argument checks, readers over files that can't be read. Run on the private desktop.
// Build and run: powershell -File run.ps1 -Only shell   (from this folder)
#include "../shell_seam.h"
#include "test_common.h"

#include <log.h>
#include <utility.h>

#include <QBuffer>
#include <QDir>
#include <QFile>
#include <QImage>
#include <QImageReader>
#include <QUrl>

#include <shellapi.h>

namespace MOBase
{
// defined in utility.cpp, exported, not declared in a header
QDLLEXPORT void localizedByteSizeTests();
}  // namespace MOBase

using namespace MOBase;

// what the replaced ShellExecuteExW saw
static struct
{
  int calls = 0;
  QString verb, file, params;
  bool hadVerb = false, hadParams = false;
  BOOL result    = TRUE;
  DWORD error    = ERROR_SUCCESS;
  HANDLE process = nullptr;
} g_seen;

static BOOL WINAPI fakeShellExecute(SHELLEXECUTEINFOW* info)
{
  ++g_seen.calls;
  g_seen.hadVerb   = info->lpVerb != nullptr;
  g_seen.hadParams = info->lpParameters != nullptr;
  g_seen.verb      = info->lpVerb ? QString::fromWCharArray(info->lpVerb) : QString();
  g_seen.file      = info->lpFile ? QString::fromWCharArray(info->lpFile) : QString();
  g_seen.params =
      info->lpParameters ? QString::fromWCharArray(info->lpParameters) : QString();
  info->hProcess = g_seen.process;
  if (!g_seen.result) {
    ::SetLastError(g_seen.error);
  }
  return g_seen.result;
}

static void resetSeen()
{
  g_seen = {};
}

static bool writeBytes(const QString& path, const QByteArray& data)
{
  QFile f(path);
  return f.open(QIODevice::WriteOnly) && f.write(data) == data.size();
}

static QString selfExe()
{
  wchar_t path[MAX_PATH * 4] = {};
  ::GetModuleFileNameW(nullptr, path, static_cast<DWORD>(std::size(path)));
  return QString::fromWCharArray(path);
}

// a file (or folder) nobody else can delete or rename while this is alive
struct Lock
{
  HANDLE h = INVALID_HANDLE_VALUE;
  explicit Lock(const QString& path, bool directory = false)
  {
    h = ::CreateFileW(reinterpret_cast<const wchar_t*>(path.utf16()), GENERIC_READ,
                      directory ? (FILE_SHARE_READ | FILE_SHARE_WRITE) : FILE_SHARE_READ,
                      nullptr, OPEN_EXISTING,
                      directory ? FILE_FLAG_BACKUP_SEMANTICS : FILE_ATTRIBUTE_NORMAL,
                      nullptr);
  }
  ~Lock()
  {
    if (h != INVALID_HANDLE_VALUE) {
      ::CloseHandle(h);
    }
  }
  bool ok() const { return h != INVALID_HANDLE_VALUE; }
};

// the code the replaced SHFileOperationW answers with
static int g_fileOpResult = 0;

static int WINAPI fakeFileOperation(SHFILEOPSTRUCTW*)
{
  return g_fileOpResult;
}

static void shellErrors()
{
  std::printf("== shellErrors\n");
  // SHFileOperation's own codes reach GetLastError() as Win32 errors
  const auto previous = shellseam::setFileOperation(fakeFileOperation);
  CHECK(previous == nullptr);
  auto fails = [](int code, DWORD expected) {
    g_fileOpResult = code;
    ::SetLastError(0);
    const bool ok     = shellDelete(QStringList{"C:\\nowhere\\x"});
    const DWORD error = ::GetLastError();
    return !ok && error == expected;
  };
  struct
  {
    int in;
    DWORD out;
  } table[] = {{0x71, ERROR_INVALID_PARAMETER}, {0x72, ERROR_INVALID_PARAMETER},
               {0x73, ERROR_NOT_SAME_DEVICE},   {0x74, ERROR_INVALID_PARAMETER},
               {0x75, ERROR_CANCELLED},         {0x76, ERROR_BAD_PATHNAME},
               {0x78, ERROR_ACCESS_DENIED},     {0x79, ERROR_BUFFER_OVERFLOW},
               {0x7A, ERROR_INVALID_PARAMETER}, {0x7C, ERROR_BAD_PATHNAME},
               {0x7D, ERROR_INVALID_PARAMETER}, {0x7E, ERROR_ALREADY_EXISTS},
               {0x80, ERROR_ALREADY_EXISTS},    {0x81, ERROR_BUFFER_OVERFLOW},
               {0x82, ERROR_WRITE_PROTECT},     {0x83, ERROR_WRITE_PROTECT},
               {0x84, ERROR_WRITE_PROTECT},     {0x85, ERROR_DISK_FULL},
               {0x86, ERROR_WRITE_PROTECT},     {0x87, ERROR_WRITE_PROTECT},
               {0x88, ERROR_WRITE_PROTECT},     {0xB7, ERROR_BUFFER_OVERFLOW},
               {0x402, ERROR_PATH_NOT_FOUND},   {0x10000, ERROR_GEN_FAILURE}};
  for (const auto& row : table) {
    CHECK(fails(row.in, row.out));
  }
  // anything else is already a Win32 error, and 0 is success
  CHECK(fails(ERROR_FILE_NOT_FOUND, ERROR_FILE_NOT_FOUND));
  CHECK(fails(ERROR_ACCESS_DENIED, ERROR_ACCESS_DENIED));
  CHECK(fails(0x77, 0x77));
  CHECK(fails(-1, static_cast<DWORD>(-1)));
  g_fileOpResult = 0;
  CHECK(shellDelete(QStringList{"C:\\nowhere\\x"}));
  CHECK(shellseam::setFileOperation(nullptr) == fakeFileOperation);

  // the text for ShellExecute's own codes
  CHECK(shell::formatError(ERROR_PATH_NOT_FOUND).contains("path was not found"));
  CHECK(shell::formatError(ERROR_BAD_FORMAT).contains(".exe file is invalid"));
  CHECK(shell::formatError(SE_ERR_ACCESSDENIED).contains("denied access"));
  CHECK(shell::formatError(SE_ERR_ASSOCINCOMPLETE).contains("association is incomplete"));
  CHECK(shell::formatError(SE_ERR_DDEBUSY).contains("other DDE transactions"));
  CHECK(shell::formatError(SE_ERR_DDEFAIL).contains("DDE transaction failed"));
  CHECK(shell::formatError(SE_ERR_DDETIMEOUT).contains("timed out"));
  CHECK(shell::formatError(SE_ERR_DLLNOTFOUND).contains("DLL was not found"));
  CHECK(shell::formatError(SE_ERR_NOASSOC).contains("no application associated"));
  CHECK(shell::formatError(SE_ERR_OOM).contains("not enough memory"));
  CHECK(shell::formatError(SE_ERR_SHARE).contains("sharing violation"));
}

static void results()
{
  std::printf("== results\n");
  using shell::Result;

  // a moved-from result has no message left; it still says which error it was
  {
    Result r     = Result::makeFailure(ERROR_ACCESS_DENIED);
    Result moved = std::move(r);
    CHECK(moved.error() == ERROR_ACCESS_DENIED);
    CHECK_STR(r.toString(), "Error 5");
  }
  // move assignment keeps the process handle once
  {
    HANDLE ev = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    Result a  = Result::makeSuccess(ev);
    Result b  = Result::makeFailure(ERROR_FILE_NOT_FOUND);
    b         = std::move(a);
    CHECK(b.success());
    CHECK(b.processHandle() == ev);
    DWORD flags = 0;
    CHECK(GetHandleInformation(ev, &flags) != 0);
  }
}

static void launching()
{
  std::printf("== launching\n");
  const QString dir  = uitest::scratchDir("shell2");
  const QString file = dir + "/some file.txt";
  CHECK(writeBytes(file, "x"));
  const QString nativeFile = QDir::toNativeSeparators(QFileInfo(file).absoluteFilePath());
  const QString nativeDir  = QDir::toNativeSeparators(QFileInfo(dir).absoluteFilePath());

  // the replaced call: nothing starts
  const auto previous = shellseam::setShellExecute(fakeShellExecute);
  CHECK(previous == nullptr);

  // Open(path): the "open" verb, no parameters
  resetSeen();
  {
    auto r = shell::Open(file);
    CHECK(r.success());
    CHECK(r.processHandle() == INVALID_HANDLE_VALUE);  // the fake started nothing
    CHECK(g_seen.calls == 1);
    CHECK_STR(g_seen.verb, "open");
    CHECK(!g_seen.hadParams);
  }
  // a process handle the call returns is the Result's
  resetSeen();
  g_seen.process = CreateEventW(nullptr, TRUE, FALSE, nullptr);
  {
    HANDLE h = g_seen.process;
    auto r   = shell::Open(file);
    CHECK(r.success() && r.processHandle() == h);
  }
  // a failure carries the error and its text
  resetSeen();
  g_seen.result = FALSE;
  g_seen.error  = ERROR_NO_ASSOCIATION;
  {
    auto r = shell::Open(file);
    CHECK(!r.success());
    CHECK(r.error() == ERROR_NO_ASSOCIATION);
    CHECK(r.message().contains("0x483"));
    CHECK(r.processHandle() == INVALID_HANDLE_VALUE);
  }

  // Execute: program and parameters
  resetSeen();
  {
    auto r = shell::Execute("C:\\tools\\run.exe", "--a \"b c\"");
    CHECK(r.success());
    CHECK_STR(g_seen.verb, "open");
    CHECK_STR(g_seen.file, "C:\\tools\\run.exe");
    CHECK_STR(g_seen.params, "--a \"b c\"");
  }
  resetSeen();
  g_seen.result = FALSE;
  g_seen.error  = ERROR_FILE_NOT_FOUND;
  CHECK(!shell::Execute("C:\\nowhere\\x.exe").success());
  CHECK(g_seen.hadParams);  // empty, but there

  // Explore: a file is selected in its folder, a folder is explored
  resetSeen();
  CHECK(shell::Explore(QFileInfo(file)).success());
  CHECK(!g_seen.hadVerb);
  CHECK_STR(g_seen.file, "explorer");
  CHECK_STR(g_seen.params, "/select,\"" + nativeFile + "\"");
  resetSeen();
  CHECK(shell::Explore(QFileInfo(dir)).success());
  CHECK_STR(g_seen.verb, "explore");
  CHECK_STR(g_seen.file, nativeDir);
  resetSeen();
  CHECK(shell::Explore(file).success());  // the QString overload
  CHECK_STR(g_seen.params, "/select,\"" + nativeFile + "\"");
  resetSeen();
  CHECK(shell::Explore(QDir(dir)).success());  // the QDir overload
  CHECK_STR(g_seen.verb, "explore");
  CHECK_STR(g_seen.file, nativeDir);
  // something that isn't there: its folder, when that is
  resetSeen();
  CHECK(shell::Explore(QFileInfo(dir + "/missing.txt")).success());
  CHECK_STR(g_seen.verb, "explore");
  CHECK_STR(g_seen.file, nativeDir);
  // ... and nothing at all when it isn't either
  resetSeen();
  {
    auto r = shell::Explore(QFileInfo(dir + "/no/such/folder/x.txt"));
    CHECK(!r.success());
    CHECK(r.error() == ERROR_FILE_NOT_FOUND);
    CHECK(g_seen.calls == 0);
  }
  // an explorer that can't start
  resetSeen();
  g_seen.result = FALSE;
  g_seen.error  = ERROR_ACCESS_DENIED;
  CHECK(!shell::Explore(QFileInfo(dir)).success());
  CHECK(!shell::Explore(QFileInfo(file)).success());

  // Open(QUrl) with no custom handler: the url as text
  resetSeen();
  CHECK(shell::Open(QUrl("https://example.com/a b?x=1")).success());
  CHECK_STR(g_seen.verb, "open");
  CHECK_STR(g_seen.file, "https://example.com/a b?x=1");
  CHECK(!g_seen.hadParams);

  // with a custom handler the fake isn't used: the command runs for real, with %1 the
  // encoded url
  const QString marker = dir + "/url.txt";
  const QString exe    = QDir::toNativeSeparators(selfExe());
  resetSeen();
  shell::SetUrlHandler("\"" + exe + "\" --marker \"" + QDir::toNativeSeparators(marker) +
                       "\" %1");
  {
    auto r = shell::Open(QUrl("https://example.com/a b?x=1"));
    CHECK(r.success());
    CHECK(g_seen.calls == 0);
    for (int i = 0; i < 200 && !QFile::exists(marker); ++i) {
      ::Sleep(25);
    }
    ::Sleep(150);
    QFile f(marker);
    CHECK(f.open(QIODevice::ReadOnly));
    CHECK_STR(QString::fromUtf8(f.readAll()), "https://example.com/a%20b?x=1");
  }
  // a handler that can't run
  shell::SetUrlHandler("\"C:\\no\\such\\browser.exe\" %1");
  {
    auto r = shell::Open(QUrl("https://example.com"));
    CHECK(!r.success());
    CHECK(r.error() == ERROR_FILE_NOT_FOUND || r.error() == ERROR_PATH_NOT_FOUND);
  }
  // a handler FormatMessage refuses
  shell::SetUrlHandler("%1!*!");
  {
    auto r = shell::Open(QUrl("https://example.com"));
    CHECK(!r.success());
  }
  shell::SetUrlHandler("");
  // back to the plain call
  resetSeen();
  CHECK(shell::Open(QUrl("https://example.com/")).success());
  CHECK(g_seen.calls == 1);

  CHECK(shellseam::setShellExecute(nullptr) == fakeShellExecute);

  // the real call, with things that fail without showing anything
  {
    auto r = shell::Open(dir + "/nothing-here.zzz");
    CHECK(!r.success());
    CHECK(r.error() != ERROR_SUCCESS);
    CHECK(r.processHandle() == INVALID_HANDLE_VALUE);
  }
  // ... and one that works: this program, asked to do nothing
  {
    auto r = shell::Execute(selfExe(), "--noop");
    CHECK(r.success());
    HANDLE h = r.processHandle();
    if (h != INVALID_HANDLE_VALUE) {
      CHECK(::WaitForSingleObject(h, 20000) == WAIT_OBJECT_0);
      DWORD code = 99;
      ::GetExitCodeProcess(h, &code);
      CHECK(code == 0);
    }
  }
}

static void paths()
{
  std::printf("== paths\n");
  const QString dir = uitest::scratchDir("shell3");
  // a path that already has the \\?\ (or \\.\) prefix is kept as it is
  CHECK(writeBytes(dir + "/p1.txt", "1"));
  const QString native = QDir::toNativeSeparators(QFileInfo(dir).absoluteFilePath());
  CHECK(shell::Delete(QFileInfo("\\\\?\\" + native + "\\p1.txt")).success());
  CHECK(!QFile::exists(dir + "/p1.txt"));
  CHECK(writeBytes(dir + "/p2.txt", "2"));
  CHECK(shell::Rename(QFileInfo("\\\\?\\" + native + "\\p2.txt"),
                      QFileInfo("\\\\.\\" + native + "\\p3.txt"))
            .success());
  CHECK(QFile::exists(dir + "/p3.txt"));
}

static void shellOps()
{
  std::printf("== shellOps\n");
  const QString dir = uitest::scratchDir("shell4");
  CHECK(writeBytes(dir + "/a.txt", "a"));
  CHECK(writeBytes(dir + "/b.txt", "b"));
  CHECK(writeBytes(dir + "/c.txt", "c"));

  // several sources, one destination folder
  CHECK(shellCopy(QStringList{dir + "/a.txt", dir + "/b.txt"}, QStringList{dir + "/into"}));
  CHECK(QFile::exists(dir + "/into/a.txt"));
  CHECK(QFile::exists(dir + "/into/b.txt"));
  // as many destinations as sources: each to its own
  CHECK(shellMove(QStringList{dir + "/into/a.txt", dir + "/into/b.txt"},
                  QStringList{dir + "/m1.txt", dir + "/m2.txt"}));
  CHECK(QFile::exists(dir + "/m1.txt") && QFile::exists(dir + "/m2.txt"));
  CHECK(!QFile::exists(dir + "/into/a.txt"));
  // one of each, with the "yes to all" overloads
  CHECK(shellCopy(dir + "/c.txt", dir + "/c2.txt", true));
  CHECK(QFile::exists(dir + "/c2.txt"));
  CHECK(shellMove(dir + "/c2.txt", dir + "/c3.txt", true));
  CHECK(QFile::exists(dir + "/c3.txt") && !QFile::exists(dir + "/c2.txt"));
  CHECK(shellRename(dir + "/c3.txt", dir + "/c4.txt", true));
  CHECK(QFile::exists(dir + "/c4.txt"));
  CHECK(shellRename(dir + "/c4.txt", dir + "/c5.txt"));
  CHECK(QFile::exists(dir + "/c5.txt"));

  // a number of destinations that isn't 1 or the number of sources
  {
    ::SetLastError(0);
    CHECK(!shellCopy(QStringList{dir + "/a.txt", dir + "/b.txt"},
                     QStringList{dir + "/x", dir + "/y", dir + "/z"}));
    CHECK(::GetLastError() == ERROR_INVALID_PARAMETER);
    ::SetLastError(0);
    CHECK(!shellMove(QStringList{dir + "/c.txt"}, QStringList{}));
    CHECK(::GetLastError() == ERROR_INVALID_PARAMETER);
  }

  // delete: a file made read-only (QFile::remove refuses it; the shell takes it)
  CHECK(writeBytes(dir + "/ro.txt", "r"));
  CHECK(QFile::setPermissions(dir + "/ro.txt", QFileDevice::ReadOwner));
  CHECK(!QFile::remove(dir + "/ro.txt"));
  CHECK(shellDeleteQuiet(dir + "/ro.txt"));
  CHECK(!QFile::exists(dir + "/ro.txt"));
  CHECK(writeBytes(dir + "/plain.txt", "p"));
  CHECK(shellDeleteQuiet(dir + "/plain.txt"));
  CHECK(!QFile::exists(dir + "/plain.txt"));
  CHECK(shellDelete(QStringList{dir + "/m1.txt", dir + "/m2.txt"}));
  CHECK(!QFile::exists(dir + "/m1.txt"));

  // names the shell can't find although they are listed: a trailing space is dropped by the
  // shell's path handling, so it looks for a file that isn't there (no window, just an error)
  CHECK(QDir().mkpath(dir + "/odd"));
  const QString oddNative = QDir::toNativeSeparators(QFileInfo(dir + "/odd").absoluteFilePath());
  auto makeOdd = [&](const QString& name) {
    const QString full = QString("\\\\?\\") + oddNative + "\\" + name;
    HANDLE h = ::CreateFileW(reinterpret_cast<const wchar_t*>(full.utf16()), GENERIC_WRITE, 0,
                             nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    CHECK(h != INVALID_HANDLE_VALUE);
    if (h != INVALID_HANDLE_VALUE) {
      ::CloseHandle(h);
    }
    return full;
  };
  const QString odd1 = makeOdd("one.log ");
  const QString odd2 = makeOdd("two.log ");
  CHECK(QDir(dir + "/odd").entryList(QStringList("*.log*"), QDir::Files).size() == 2);
  ::SetLastError(0);
  CHECK(!shellDelete(QStringList{dir + "/odd/one.log "}));
  CHECK(::GetLastError() != 0);
  CHECK(!shellDelete(QStringList{dir + "/odd/one.log "}, true));  // the recycle flag
  removeOldFiles(dir + "/odd", "*.log*", 0);
  CHECK(QDir(dir + "/odd").entryList(QStringList("*.log*"), QDir::Files).size() == 2);
  CHECK(::DeleteFileW(reinterpret_cast<const wchar_t*>(odd1.utf16())));
  CHECK(::DeleteFileW(reinterpret_cast<const wchar_t*>(odd2.utf16())));

  // a folder that isn't there can't be deleted
  {
    auto r = shell::DeleteDirectoryRecursive(QDir(dir + "/not-a-folder"));
    CHECK(!r.success());
    CHECK(r.error() != ERROR_SUCCESS);
  }

  CHECK(!getDesktopDirectory().isEmpty());
  CHECK(!getStartMenuDirectory().isEmpty());
  CHECK(QDir(getDesktopDirectory()).exists());
}

static void failures()
{
  std::printf("== failures\n");
  const QString dir = uitest::scratchDir("shell5");
  uitest::BoxWatcher watcher;

  // removeDir
  std::printf("  watcher up\n");
  CHECK(!removeDir(dir + "/nothing-here"));
  std::printf("  first box done\n");
  CHECK(watcher.saw("doesn't exist (remove)"));

  CHECK(QDir().mkpath(dir + "/r1/sub"));
  CHECK(writeBytes(dir + "/r1/sub/locked.txt", "l"));
  CHECK(writeBytes(dir + "/r1/other.txt", "o"));
  {
    Lock lock(dir + "/r1/sub/locked.txt");
    CHECK(lock.ok());
    CHECK(!removeDir(dir + "/r1"));  // the nested folder fails, so does the outer
    CHECK(watcher.saw("removal of"));
    CHECK(watcher.saw("locked.txt"));
  }
  CHECK(removeDir(dir + "/r1"));
  CHECK(!QDir(dir + "/r1").exists());

  // a folder somebody has open can't be removed once it's empty
  CHECK(QDir().mkpath(dir + "/r2"));
  {
    const int before = watcher.count();
    Lock lock(dir + "/r2", true);
    CHECK(lock.ok());
    CHECK(!removeDir(dir + "/r2"));
    CHECK(watcher.count() == before + 1);
    CHECK(watcher.boxes().back().contains("removal of"));
    CHECK(!watcher.boxes().back().contains(": "));
  }
  CHECK(removeDir(dir + "/r2"));

  // moveFileRecursive / copyFileRecursive: a file where a folder should be made
  CHECK(writeBytes(dir + "/src.txt", "s"));
  CHECK(writeBytes(dir + "/blocker", "b"));
  CHECK(!moveFileRecursive(dir + "/src.txt", dir, "blocker/in/dest.txt"));
  CHECK(watcher.saw("failed to create directory"));
  CHECK(!copyFileRecursive(dir + "/src.txt", dir, "blocker/in/dest.txt"));
  CHECK(QFile::exists(dir + "/src.txt"));

  // the target exists: neither the rename nor the copy can take it
  CHECK(writeBytes(dir + "/taken.txt", "t"));
  CHECK(!moveFileRecursive(dir + "/src.txt", dir, "taken.txt"));
  CHECK(!copyFileRecursive(dir + "/src.txt", dir, "taken.txt"));
  CHECK(watcher.saw("failed to copy"));
  CHECK(QFile::exists(dir + "/src.txt"));

  // a source that can't be moved (it's open) is copied, and what can't be removed stays
  CHECK(writeBytes(dir + "/held.txt", "held"));
  {
    Lock lock(dir + "/held.txt");
    CHECK(lock.ok());
    CHECK(moveFileRecursive(dir + "/held.txt", dir, "copied/held.txt"));
    CHECK(QFile::exists(dir + "/copied/held.txt"));
    CHECK(QFile::exists(dir + "/held.txt"));
  }
  watcher.stop();
}

static void readers()
{
  std::printf("== readers\n");
  const QString dir = uitest::scratchDir("shell6");
  int lines         = 0;
  auto count        = [&](const QString&) {
    ++lines;
    return true;
  };

  // an opened handle whose size can't be had: the console's output
  CHECK(!forEachLineInFile("CONOUT$", count));
  CHECK(lines == 0);

  // a file with its bytes locked by another handle: the read fails
  const QString locked = dir + "/locked.txt";
  CHECK(writeBytes(locked, "line1\nline2\n"));
  HANDLE other =
      ::CreateFileW(reinterpret_cast<const wchar_t*>(locked.utf16()),
                    GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                    FILE_ATTRIBUTE_NORMAL, nullptr);
  CHECK(other != INVALID_HANDLE_VALUE);
  CHECK(::LockFile(other, 0, 0, 12, 0));
  CHECK(!forEachLineInFile(locked, count));
  CHECK(lines == 0);
  ::UnlockFile(other, 0, 0, 12, 0);
  ::CloseHandle(other);
  CHECK(forEachLineInFile(locked, count));
  CHECK(lines == 2);

  // a picture read from a device: the format by its content
  QImage image(4, 3, QImage::Format_RGB32);
  image.fill(Qt::red);
  QByteArray png;
  {
    QBuffer out(&png);
    out.open(QIODevice::WriteOnly);
    image.save(&out, "PNG");
  }
  QBuffer in(&png);
  in.open(QIODevice::ReadOnly);
  QImageReader reader(&in);
  CHECK(restrictImageReader(reader, true));
  CHECK(reader.read().size() == QSize(4, 3));
  // a device that holds no picture
  QByteArray junk("not a picture at all");
  QBuffer jin(&junk);
  jin.open(QIODevice::ReadOnly);
  QImageReader jreader(&jin);
  CHECK(!restrictImageReader(jreader, true));
  // neither a file name nor a device
  QImageReader empty;
  CHECK(!restrictImageReader(empty, true));

  // UTF-16 without a mark, big endian (the zero bytes come first)
  {
    QString encoding;
    const QByteArray be(std::string("\0H\0e\0l\0l\0o\0 \0w\0o\0r\0l\0d", 22).data(), 22);
    CHECK_STR(decodeTextData(be, &encoding), "Hello world");
    CHECK_STR(encoding, "UTF-16BE");
    const QByteArray le(std::string("H\0e\0l\0l\0o\0 \0w\0o\0r\0l\0d\0", 22).data(), 22);
    CHECK_STR(decodeTextData(le, &encoding), "Hello world");
    CHECK_STR(encoding, "UTF-16LE");
  }

  // a UTF-8 text with one stray zero byte (padding left by a crash) is still UTF-8: too few
  // zeros to be UTF-16
  {
    QByteArray padded("The quick brown fox jumps over the lazy dog");
    padded.append(char(0));
    CHECK(padded.size() % 2 == 0);
    QString encoding;
    const QString text = decodeTextData(padded, &encoding);
    CHECK_STR(encoding, "UTF-8");
    CHECK(text.startsWith("The quick brown fox") && text.size() == padded.size());
  }

  // timings with and without a name
  {
    TimeThis plain;
    plain.stop();
    plain.stop();
    TimeThis named("a thing");
    named.start();
    named.start("another");
  }
  CHECK(true);

  // the self test inside utility.cpp (it breaks into a debugger when a case is wrong)
  localizedByteSizeTests();
  CHECK(true);
}

int main(int argc, char** argv)
{
  // the programs the tests start
  if (argc > 1 && std::strcmp(argv[1], "--noop") == 0) {
    return 0;
  }
  if (argc > 3 && std::strcmp(argv[1], "--marker") == 0) {
    FILE* f = nullptr;
    if (fopen_s(&f, argv[2], "wb") == 0) {
      std::fputs(argv[3], f);
      std::fclose(f);
    }
    return 0;
  }

  uitest::redirect(argc, argv);
  shellErrors();
  results();
  launching();
  paths();
  shellOps();
  failures();
  readers();
  return uitest::finish("test_shell");
}
