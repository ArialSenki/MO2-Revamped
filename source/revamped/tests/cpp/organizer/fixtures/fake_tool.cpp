// MO2 Revamped: a harmless program for the tests that start processes (spawn_test,
// processrunner_test; built as tool.exe by coverage.ps1). What it does comes from its
// arguments, run in order:
//   exit N        ends with exit code N
//   sleep MS      waits MS milliseconds
//   echo TEXT     writes TEXT and a newline to stdout
//   err TEXT      writes TEXT and a newline to stderr
//   spawn PATH ARGS...  starts PATH with all the arguments that follow and goes on (it
//                 takes the rest of the line); the child stays in the parent's job, but is
//                 not waited for
//   pidfile FILE  the next "spawn" writes the child's process id to FILE (so a test can end it)
//   args          writes its own arguments, one per line, to stdout
// With no arguments it exits with 0.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <cstdio>
#include <cstdlib>
#include <cwchar>
#include <string>

int wmain(int argc, wchar_t** argv)
{
  std::wstring pidfile;
  for (int i = 1; i < argc; ++i) {
    const std::wstring a = argv[i];
    if (a == L"pidfile" && i + 1 < argc) {
      pidfile = argv[++i];
    } else if (a == L"exit" && i + 1 < argc) {
      return _wtoi(argv[++i]);
    } else if (a == L"sleep" && i + 1 < argc) {
      Sleep(static_cast<DWORD>(_wtoi(argv[++i])));
    } else if (a == L"echo" && i + 1 < argc) {
      std::wprintf(L"%ls\n", argv[++i]);
      std::fflush(stdout);
    } else if (a == L"err" && i + 1 < argc) {
      std::fwprintf(stderr, L"%ls\n", argv[++i]);
      std::fflush(stderr);
    } else if (a == L"spawn" && i + 1 < argc) {
      // everything after the path is the child's command line
      std::wstring path = argv[++i];
      std::wstring line = L"\"" + path + L"\"";
      while (i + 1 < argc) {
        const std::wstring arg = argv[++i];
        line += arg.find(L' ') == std::wstring::npos ? L" " + arg : L" \"" + arg + L"\"";
      }
      STARTUPINFOW si   = {};
      si.cb             = sizeof(si);
      PROCESS_INFORMATION pi = {};
      if (CreateProcessW(nullptr, &line[0], nullptr, nullptr, FALSE, 0, nullptr,
                         nullptr, &si, &pi)) {
        if (!pidfile.empty()) {
          FILE* f = _wfopen(pidfile.c_str(), L"w");
          if (f) {
            std::fwprintf(f, L"%lu", pi.dwProcessId);
            std::fclose(f);
          }
        }
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
      }
    } else if (a == L"args") {
      for (int j = 0; j < argc; ++j) {
        std::wprintf(L"%ls\n", argv[j]);
      }
      std::fflush(stdout);
    }
  }
  return 0;
}
