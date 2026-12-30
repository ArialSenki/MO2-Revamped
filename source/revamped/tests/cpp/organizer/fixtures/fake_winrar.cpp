// MO2 Revamped: a stand-in WinRAR.exe for winrarfallback_test (built three times by coverage.ps1, with
// the version resource of fake_winrar.rc: 7.13, 7.01 and none). It reads the command line MO2 gives
// WinRAR ("x -ibck -inul -y -o+ -p- -- <archive> <folder>\") and acts on the archive's file name:
//   "crash"    ends with an access violation
//   "slow"     waits 15 s (the test cancels it)
//   "budget"   writes two small files, then waits for MO2 to stop it
//   "fail"     ends with exit code 2
//   "nothing"  ends with 0 and extracts nothing
//   "partial"  extracts and ends with 1 (non-fatal errors)
// any other name extracts a.txt and dir\b.txt into the folder and ends with 0
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <string>

static bool has(const std::wstring& name, const wchar_t* word)
{
  return name.find(word) != std::wstring::npos;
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
