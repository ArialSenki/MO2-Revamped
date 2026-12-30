// MO2 Revamped: a stand-in WinRAR.exe for winrarfallback_test (built three times by coverage.ps1, with
// the version resource of fake_winrar.rc: 7.13, 7.01 and none). It reads the command line MO2 gives
// WinRAR ("x -ibck -inul -y -o+ -p- -- <archive> <folder>\") and acts on the archive's file name:
//   "crash"    ends with an access violation
//   "slow"     waits 15 s (the test cancels it)
//   "budget"   writes two small files, then waits for MO2 to stop it
//   "fail"     ends with exit code 2
//   "nothing"  ends with 0 and extracts nothing
//   "partial"  extracts and ends with 1 (non-fatal errors)
//   "isolated input.rar" checks the worker's desktop, work folder and write permissions
// any other name extracts a.txt and dir\b.txt into the folder and ends with 0
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <string>

#pragma comment(lib, "user32.lib")

static bool has(const std::wstring& name, const wchar_t* word)
{
  return name.find(word) != std::wstring::npos;
}

static bool usesFolder(const std::wstring& folder, const wchar_t* variable)
{
  wchar_t path[32768];
  const DWORD size = variable ? GetEnvironmentVariableW(variable, path, ARRAYSIZE(path))
                              : GetCurrentDirectoryW(ARRAYSIZE(path), path);
  if (!size || size >= ARRAYSIZE(path)) {
    return false;
  }
  std::wstring actual(path, size);
  for (auto& c : actual) {
    if (c == L'/') {
      c = L'\\';
    }
  }
  while (!actual.empty() && actual.back() == L'\\') {
    actual.pop_back();
  }
  return _wcsicmp(actual.c_str(), folder.c_str()) == 0;
}

static int checkIsolation(const std::wstring& archive, const std::wstring& folder)
{
  // Both directories belong to this test. The worker may read the input and
  // create a copy inside the new output, but not create a file beside the input.
  if (!CopyFileW(archive.c_str(), (folder + L"\\inside.txt").c_str(), TRUE)) {
    return 10;
  }
  const std::wstring markerPath = archive + L".marker";
  HANDLE marker = CreateFileW(markerPath.c_str(), GENERIC_WRITE, 0, nullptr,
                              CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (marker != INVALID_HANDLE_VALUE) {
    CloseHandle(marker);
    return 11;
  }
  if (GetLastError() != ERROR_ACCESS_DENIED) {
    return 12;
  }
  if (!usesFolder(folder, nullptr) || !usesFolder(folder, L"TEMP") || !usesFolder(folder, L"TMP")) {
    return 13;
  }
  JOBOBJECT_BASIC_LIMIT_INFORMATION limits{};
  if (!QueryInformationJobObject(nullptr, JobObjectBasicLimitInformation, &limits,
                                 sizeof(limits), nullptr) ||
      !(limits.LimitFlags & JOB_OBJECT_LIMIT_ACTIVE_PROCESS) || limits.ActiveProcessLimit != 1) {
    return 14;
  }
  wchar_t desktop[256]{};
  DWORD bytes = 0;
  if (!GetUserObjectInformationW(GetThreadDesktop(GetCurrentThreadId()), UOI_NAME,
                                 desktop, sizeof(desktop), &bytes)) {
    return 15;
  }
  HANDLE report = CreateFileW((folder + L"\\desktop.txt").c_str(), GENERIC_WRITE, 0,
                              nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (report == INVALID_HANDLE_VALUE) {
    return 16;
  }
  DWORD written = 0;
  const bool ok = WriteFile(report, desktop, bytes, &written, nullptr) && written == bytes;
  CloseHandle(report);
  return ok ? 0 : 17;
}

int wmain(int argc, wchar_t** argv)
{
  std::wstring archive, folder;
  for (int i = 1; i + 2 < argc; ++i) {
    if (std::wstring(argv[i]) == L"--") {
      archive = argv[i + 1];
      folder  = argv[i + 2];
      break;
    }
  }
  if (has(archive, L"select.rar") && (has(argv[0], L"UnRAR.exe") ||
                                        !has(GetCommandLineW(), L" -ibck "))) {
    return 17;
  }
  if (archive.empty()) {
    return 255;
  }
  while (!folder.empty() && (folder.back() == L'\\' || folder.back() == L'/')) {
    folder.pop_back();
  }
  std::wstring name = archive.substr(archive.find_last_of(L"\\/") + 1);
  for (auto& c : name) {
    c = static_cast<wchar_t>(towlower(c));
  }

  if (name == L"isolated input.rar") {
    return checkIsolation(archive, folder);
  }
  if (has(name, L"crash")) {
    *static_cast<volatile int*>(nullptr) = 1;
  }
  if (has(name, L"slow")) {
    Sleep(15000);
    return 0;
  }
  if (has(name, L"fail")) {
    return 2;
  }
  if (has(name, L"nothing")) {
    return 0;
  }

  CreateDirectoryW((folder + L"\\dir").c_str(), nullptr);
  for (const std::wstring& file : {folder + L"\\a.txt", folder + L"\\dir\\b.txt"}) {
    HANDLE h = CreateFileW(file.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h != INVALID_HANDLE_VALUE) {
      DWORD written = 0;
      if (has(name, L"budget")) {
        const char data[16384] = {};
        WriteFile(h, data, sizeof(data), &written, nullptr);
      } else {
        WriteFile(h, "data", 4, &written, nullptr);
      }
      CloseHandle(h);
    }
  }
  if (has(name, L"budget")) {
    Sleep(15000);
  }
  return has(name, L"partial") ? 1 : 0;
}
