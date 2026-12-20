// MO2 Revamped: tests for the import table patch (not shipped): a stand-in game
// exe is created suspended, its import of d3d11.dll patched to a copy of the DLL
// somewhere else (by redirect and by preload, by name and by ordinal), and run:
// its exit code says which DLL it got (importpatch.cpp). Also the refusals.
// Build and run: run.ps1 in this folder, which builds the fixtures.
#include "importpatch.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QString>

#include <cstdio>

using namespace ImportPatch;

namespace
{
int passed = 0;
int failed = 0;

void check(bool ok, const char* what, int line, const QString& detail = {})
{
  if (ok) {
    ++passed;
  } else {
    ++failed;
    std::printf("FAIL line %d: %s %s\n", line, what, qUtf8Printable(detail));
  }
}

#define CHECK(...) check((__VA_ARGS__), #__VA_ARGS__, __LINE__)

QString g_fixtures;
QString g_work;

// the stand-in game created suspended; the patch is tried; then it runs to its end
struct Run
{
  bool patched   = false;
  DWORD exitCode = 0xDEAD;
  QString error;
};

bool startSuspended(PROCESS_INFORMATION& pi, DWORD flags = CREATE_SUSPENDED)
{
  const QString exe = g_fixtures + "/game.exe";
  std::wstring line =
      (QStringLiteral("\"") + QDir::toNativeSeparators(exe) + QStringLiteral("\"")).toStdWString();
  const std::wstring dir = QDir::toNativeSeparators(g_fixtures).toStdWString();
  STARTUPINFOW si{};
  si.cb = sizeof(si);
  pi    = {};
  return ::CreateProcessW(nullptr, line.data(), nullptr, nullptr, FALSE, flags | CREATE_NO_WINDOW,
                          nullptr, dir.c_str(), &si, &pi);
}

Run runPatched(const std::vector<Redirect>& redirects, const std::vector<Preload>& preloads,
               bool patch = true)
{
  Run out;
  PROCESS_INFORMATION pi{};
  if (!startSuspended(pi)) {
    out.error = "CreateProcess failed";
    return out;
  }
  if (patch) {
    out.patched = patchSuspendedProcess(pi.hProcess, redirects, preloads, &out.error);
  }
  ::ResumeThread(pi.hThread);
  if (::WaitForSingleObject(pi.hProcess, 20000) != WAIT_OBJECT_0) {
    ::TerminateProcess(pi.hProcess, 99);
    ::WaitForSingleObject(pi.hProcess, 5000);
  }
  ::GetExitCodeProcess(pi.hProcess, &out.exitCode);
  ::CloseHandle(pi.hProcess);
  ::CloseHandle(pi.hThread);
  return out;
}

void testImportablePath()
{
  CHECK(importablePath("C:/Games/a.dll") == "C:\\Games\\a.dll");
  CHECK(importablePath("C:\\Games\\a.dll") == "C:\\Games\\a.dll");
  // not ASCII and not there: no short name
  CHECK(importablePath(QString::fromUtf8("C:/no such folder/\xC3\xBC.dll")).isEmpty());
  // not ASCII and there: the short name when the volume has one, else nothing; never non-ASCII
  const QString dir = g_work + QString::fromUtf8("/\xC3\xBC-folder");
  QDir().mkpath(dir);
  QFile f(dir + "/a.dll");
  if (f.open(QIODevice::WriteOnly)) {
    f.write("x");
    f.close();
  }
  const QString p = importablePath(dir + "/a.dll");
  bool ascii      = true;
  for (QChar c : p) {
    ascii = ascii && c.unicode() < 128;
  }
  CHECK(ascii && (p.isEmpty() || p.endsWith("a.dll", Qt::CaseInsensitive) || p.contains('~')));
}

void testPatches()
{
  const QString alt = g_fixtures + "/alt/d3d11.dll";

  // control: the exe finds the DLL next to it
  Run plain = runPatched({}, {}, false);
  CHECK(plain.exitCode == 1);

  // redirected by name to the mod's copy
  Run r = runPatched({{"D3D11.DLL", alt}}, {});
  CHECK(r.patched && r.exitCode == 42);
  if (!r.patched) {
    std::printf("   %s\n", qUtf8Printable(r.error));
  }

  // an empty patch: still runs as it did
  Run none = runPatched({}, {});
  CHECK(none.patched && none.exitCode == 1);

  // preloaded by the export's name: a module named d3d11.dll is there before the import
  Preload byName;
  byName.path       = alt;
  byName.exportName = "ProxyExport";
  Run p1            = runPatched({}, {byName});
  CHECK(p1.patched && p1.exitCode == 42);

  // and by its ordinal
  Preload byOrdinal;
  byOrdinal.path          = alt;
  byOrdinal.exportOrdinal = 1;
  Run p2                  = runPatched({}, {byOrdinal});
  CHECK(p2.patched && p2.exitCode == 42);

  // both at once
  Run both = runPatched({{"d3d11.dll", alt}}, {byName});
  CHECK(both.patched && both.exitCode == 42);

  // the error pointer is optional, and a process can be patched again
  PROCESS_INFORMATION pi{};
  if (startSuspended(pi)) {
    CHECK(patchSuspendedProcess(pi.hProcess, {{"d3d11.dll", alt}}, {}, nullptr));
    CHECK(!patchSuspendedProcess(pi.hProcess, {{"nothing.dll", alt}}, {}, nullptr));
    QString err;
    CHECK(patchSuspendedProcess(pi.hProcess, {}, {byName}, &err));
    ::TerminateProcess(pi.hProcess, 1);
    ::CloseHandle(pi.hProcess);
    ::CloseHandle(pi.hThread);
  } else {
    CHECK(false);
  }
}

void testRefusals()
{
  const QString alt = g_fixtures + "/alt/d3d11.dll";

  // a DLL the image doesn't import
  Run a = runPatched({{"nothing.dll", alt}}, {});
  CHECK(!a.patched && a.error.contains("doesn't import nothing.dll") && a.exitCode == 1);

  // a path that has no ASCII form
  Run b = runPatched({{"d3d11.dll", QString::fromUtf8("C:/no such/\xC3\xBC.dll")}}, {});
  CHECK(!b.patched && b.error.contains("no ASCII path") && b.exitCode == 1);

  Preload bad;
  bad.path       = QString::fromUtf8("C:/no such/\xC3\xBC.dll");
  bad.exportName = "x";
  Run c          = runPatched({}, {bad});
  CHECK(!c.patched && c.error.contains("no ASCII path"));

  // a preload with nothing to import from it
  Preload empty;
  empty.path = alt;
  Run d      = runPatched({}, {empty});
  CHECK(!d.patched && d.error.contains("exports nothing"));
  CHECK(d.exitCode == 1);

  // not a process
  HANDLE event = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
  QString err;
  CHECK(!patchSuspendedProcess(event, {}, {}, &err) && !err.isEmpty());
  ::CloseHandle(event);

  // a process that is gone
  PROCESS_INFORMATION pi{};
  if (startSuspended(pi, 0)) {
    ::WaitForSingleObject(pi.hProcess, 20000);
    CHECK(!patchSuspendedProcess(pi.hProcess, {}, {}, &err) && !err.isEmpty());
    ::CloseHandle(pi.hProcess);
    ::CloseHandle(pi.hThread);
  } else {
    CHECK(false);
  }
}
// ---- a 32-bit process, and a process whose image headers are damaged ------------------

bool startSuspendedExe(PROCESS_INFORMATION& pi, const QString& exe, DWORD flags = CREATE_SUSPENDED)
{
  std::wstring line = (QStringLiteral("\"") + QDir::toNativeSeparators(exe) + QStringLiteral("\"")).toStdWString();
  const std::wstring dir = QDir::toNativeSeparators(QFileInfo(exe).absolutePath()).toStdWString();
  STARTUPINFOW si{};
  si.cb = sizeof(si);
  pi    = {};
  return ::CreateProcessW(nullptr, line.data(), nullptr, nullptr, FALSE, flags | CREATE_NO_WINDOW,
                          nullptr, dir.c_str(), &si, &pi);
}

Run runPatchedExe(const QString& exe, const std::vector<Redirect>& redirects,
                  const std::vector<Preload>& preloads)
{
  Run out;
  PROCESS_INFORMATION pi{};
  if (!startSuspendedExe(pi, exe)) {
    out.error = "CreateProcess failed";
    return out;
  }
  out.patched = patchSuspendedProcess(pi.hProcess, redirects, preloads, &out.error);
  ::ResumeThread(pi.hThread);
  if (::WaitForSingleObject(pi.hProcess, 20000) != WAIT_OBJECT_0) {
    ::TerminateProcess(pi.hProcess, 99);
    ::WaitForSingleObject(pi.hProcess, 5000);
  }
  ::GetExitCodeProcess(pi.hProcess, &out.exitCode);
  ::CloseHandle(pi.hProcess);
  ::CloseHandle(pi.hThread);
  return out;
}

void testThirtyTwoBit()
{
  const QString game = g_fixtures + "/x86/game.exe";
  const QString alt  = g_fixtures + "/x86/alt/d3d11.dll";
  if (!QFileInfo::exists(game) || !QFileInfo::exists(alt)) {
    std::printf("no 32-bit fixtures, the 32-bit process is not tested\n");
    return;
  }
  PROCESS_INFORMATION pi{};
  CHECK(startSuspendedExe(pi, game, 0));
  ::WaitForSingleObject(pi.hProcess, 20000);
  DWORD plain = 0;
  ::GetExitCodeProcess(pi.hProcess, &plain);
  ::CloseHandle(pi.hProcess);
  ::CloseHandle(pi.hThread);
  CHECK(plain == 1);  // control: the exe finds the DLL next to it

  Run r = runPatchedExe(game, {{"d3d11.dll", alt}}, {});
  CHECK(r.patched && r.exitCode == 42);
  if (!r.patched) {
    std::printf("   %s\n", qUtf8Printable(r.error));
  }
  Preload byName;
  byName.path       = alt;
  byName.exportName = "ProxyExport";
  Run p1            = runPatchedExe(game, {}, {byName});
  CHECK(p1.patched && p1.exitCode == 42);
  Preload byOrdinal;
  byOrdinal.path          = alt;
  byOrdinal.exportOrdinal = 1;
  Run p2                  = runPatchedExe(game, {}, {byOrdinal});
  CHECK(p2.patched && p2.exitCode == 42);
}

struct BasicInfo
{
  void* reserved1;
  void* peb;
  void* reserved2[2];
  ULONG_PTR pid;
  void* reserved3;
};
using NtQuery = LONG(NTAPI*)(HANDLE, ULONG, PVOID, ULONG, PULONG);

struct Child
{
  PROCESS_INFORMATION pi{};
  quint64 peb  = 0;
  quint64 base = 0;

  bool start()
  {
    if (!startSuspendedExe(pi, g_fixtures + "/game.exe")) {
      return false;
    }
    const auto query = reinterpret_cast<NtQuery>(
        ::GetProcAddress(::GetModuleHandleW(L"ntdll.dll"), "NtQueryInformationProcess"));
    BasicInfo info{};
    if (query == nullptr || query(pi.hProcess, 0, &info, sizeof(info), nullptr) != 0) {
      return false;
    }
    peb = reinterpret_cast<quint64>(info.peb);
    return ::ReadProcessMemory(pi.hProcess, reinterpret_cast<LPCVOID>(peb + 0x10), &base,
                               sizeof(base), nullptr) != 0;
  }
  quint32 peek32(quint64 at)
  {
    quint32 v = 0;
    ::ReadProcessMemory(pi.hProcess, reinterpret_cast<LPCVOID>(at), &v, sizeof(v), nullptr);
    return v;
  }
  template <class T>
  bool poke(quint64 at, T value)
  {
    DWORD old = 0;
    ::VirtualProtectEx(pi.hProcess, reinterpret_cast<LPVOID>(at), sizeof(T), PAGE_READWRITE, &old);
    return ::WriteProcessMemory(pi.hProcess, reinterpret_cast<LPVOID>(at), &value, sizeof(T),
                                nullptr) != 0;
  }
  bool pokeBytes(quint64 at, const QByteArray& bytes)
  {
    return ::WriteProcessMemory(pi.hProcess, reinterpret_cast<LPVOID>(at), bytes.constData(),
                                size_t(bytes.size()), nullptr) != 0;
  }
  // memory in the child within reach of its image's RVAs
  quint64 allocNear(size_t size, DWORD type)
  {
    for (quint64 hint = base + 0x10000000; hint < base + 0x70000000; hint += 0x1000000) {
      if (void* p = ::VirtualAllocEx(pi.hProcess, reinterpret_cast<LPVOID>(hint), size, type,
                                     PAGE_READWRITE)) {
        return reinterpret_cast<quint64>(p);
      }
    }
    return 0;
  }
  quint64 optional() { return base + peek32(base + 0x3C) + 24; }
  void end()
  {
    ::TerminateProcess(pi.hProcess, 1);
    ::CloseHandle(pi.hProcess);
    ::CloseHandle(pi.hThread);
  }
};

void testDamagedImages()
{
  const QString alt = g_fixtures + "/alt/d3d11.dll";
  const std::vector<Redirect> one = {{"d3d11.dll", alt}};
  struct Case
  {
    const char* what;
    const char* expected;
    std::function<void(Child&)> damage;
  };
  const Case cases[] = {
      {"no PE signature in the image", "no PE headers", [](Child& c) { c.poke<quint16>(c.base, 0); }},
      {"the optional header of the other bitness", "doesn't match the process",
       [](Child& c) { c.poke<quint16>(c.optional(), 0x10b); }},
      {"an optional header that is neither", "doesn't match the process",
       [](Child& c) { c.poke<quint16>(c.optional(), 0x1234); }},
      {"no data directories but the exports", "no import directory",
       [](Child& c) { c.poke<quint32>(c.optional() + 108, 1); }},
      {"no import table", "imports nothing", [](Child& c) { c.poke<quint32>(c.optional() + 112 + 8, 0); }},
      {"an import table outside the image", "import descriptors",
       [](Child& c) { c.poke<quint32>(c.optional() + 112 + 8, 0x7FFFFFF0u); }},
      {"an import whose name is outside the image", "import name",
       [](Child& c) {
         const quint32 rva = c.peek32(c.optional() + 112 + 8);
         c.poke<quint32>(c.base + rva + 12, 0x7FFFFF00u);
       }},
      {"an import name that never ends", "import name",
       [](Child& c) {
         const quint64 at = c.allocNear(0x1000, MEM_RESERVE | MEM_COMMIT);
         c.pokeBytes(at, QByteArray(0x1000, 'A'));
         const quint32 rva = c.peek32(c.optional() + 112 + 8);
         c.poke<quint32>(c.base + rva + 12, quint32(at - c.base));
       }},
      {"an import name that runs into memory that isn't there", "import name",
       [](Child& c) {
         const quint64 at = c.allocNear(0x2000, MEM_RESERVE);
         ::VirtualAllocEx(c.pi.hProcess, reinterpret_cast<LPVOID>(at), 0x1000, MEM_COMMIT, PAGE_READWRITE);
         c.pokeBytes(at + 0x1000 - 100, QByteArray(100, 'A'));
         const quint32 rva = c.peek32(c.optional() + 112 + 8);
         c.poke<quint32>(c.base + rva + 12, quint32(at + 0x1000 - 100 - c.base));
       }},
      {"an image size that leaves no room after it", "no memory within reach",
       [](Child& c) { c.poke<quint32>(c.optional() + 56, 0x7FFFFFFFu); }},
      {"an image base that isn't mapped", "can't read the image headers",
       [](Child& c) { c.poke<quint64>(c.peb + 0x10, 0x1000); }},
      {"no image base at all", "no image base", [](Child& c) { c.poke<quint64>(c.peb + 0x10, 0); }},
  };
  for (const Case& test : cases) {
    Child c;
    if (!c.start()) {
      std::printf("can't start the child for: %s\n", test.what);
      CHECK(false);
      continue;
    }
    test.damage(c);
    QString err;
    const bool ok = patchSuspendedProcess(c.pi.hProcess, one, {}, &err);
    check(!ok && err.contains(test.expected), test.what, __LINE__, err);
    c.end();
  }
}

void testShortPath()
{
  // a folder with a name that isn't ASCII, where the volume makes 8.3 names: its short name
  const QString dir = QDir::tempPath() + QString::fromUtf8("/\xC3\xBC-importable-folder-name");
  QDir().mkpath(dir);
  QFile f(dir + "/a.dll");
  if (f.open(QIODevice::WriteOnly)) {
    f.write("x");
    f.close();
  }
  const QString p = importablePath(dir + "/a.dll");
  bool ascii      = true;
  for (QChar c : p) {
    ascii = ascii && c.unicode() < 128;
  }
  CHECK(ascii);
  QDir(dir).removeRecursively();
}

void testOddPaths()
{
  // paths of every length parity in the new import table (its strings are kept aligned)
  const QString alt = g_fixtures + "/alt/d3d11.dll";
  std::vector<Preload> preloads;
  for (const QString& name : {QStringLiteral("a.dll"), QStringLiteral("ab.dll"), QStringLiteral("abc.dll"),
                              QStringLiteral("abcd.dll")}) {
    const QString copy = g_work + "/" + name;
    QFile::remove(copy);
    CHECK(QFile::copy(alt, copy));
    Preload pre;
    pre.path       = copy;
    pre.exportName = "ProxyExport";
    preloads.push_back(pre);
  }
  Run r = runPatched({{"d3d11.dll", alt}}, preloads);
  CHECK(r.patched && r.exitCode == 42);
  if (!r.patched) {
    std::printf("   %s\n", qUtf8Printable(r.error));
  }
}

}  // namespace

int main(int argc, char** argv)
{
  if (argc < 3) {
    std::printf("usage: importpatch_test <folder with game.exe and alt/d3d11.dll> <work folder>\n");
    return 2;
  }
  g_fixtures = QDir::fromNativeSeparators(QString::fromLocal8Bit(argv[1]));
  g_work     = QDir::fromNativeSeparators(QString::fromLocal8Bit(argv[2]));
  QDir(g_work).removeRecursively();
  QDir().mkpath(g_work);

  testImportablePath();
  testPatches();
  testRefusals();
  testShortPath();
  testThirtyTwoBit();
  testDamagedImages();
  testOddPaths();
  std::printf("importpatch_test: %d passed, %d failed\n", passed, failed);
  return failed == 0 ? 0 : 1;
}
