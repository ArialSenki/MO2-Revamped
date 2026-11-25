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
  std::printf("importpatch_test: %d passed, %d failed\n", passed, failed);
  return failed == 0 ? 0 : 1;
}
