// MO2 Revamped: opening archives by signature and by name (archive.cpp, not
// shipped). Arguments are pairs: "open <path>" (an archive holding payload.txt,
// which must open and extract) or "junk <path>" (not an archive: nothing thrown,
// whether the library refuses it or one of 7-Zip's formats takes it, as for a
// junk file of any other name). run.ps1 makes the files.
#include <vector>

#include "archive.h"

#include <cstdio>
#include <exception>
#include <filesystem>
#include <memory>
#include <string>

int wmain(int argc, wchar_t** argv)
{
  int failed = 0;
  int checked = 0;
  for (int i = 1; i + 1 < argc; i += 2) {
    const std::wstring wanted = argv[i];
    const std::filesystem::path path(argv[i + 1]);
    ++checked;
    bool ok = false;
    try {
      auto archive = CreateArchive();
      if (!archive->isValid()) {
        std::printf("the 7z library didn't load\n");
        return 2;
      }
      const bool opened = archive->open(path.native(), [] {
        return std::wstring();
      });
      if (wanted == L"open") {
        if (opened && archive->getFileList().size() == 1) {
          const auto out = path.parent_path() / (L"out" + std::to_wstring(i));
          auto* item = archive->getFileList()[0];
          item->addOutputFilePath(L"payload.txt");
          item->addOutputFilePath(L"copy.txt");
          uint64_t written = 0;
          int updates = 0;
          bool consistent = true;
          const auto progress = [&](Archive::ProgressType type, uint64_t current,
                                    uint64_t total) {
            if (type != Archive::ProgressType::EXTRACTION)
              return;
            consistent &= current >= written && current <= total &&
                          total == 2 * item->getSize();
            written = current;
            ++updates;
          };
          ok = archive->extract(out.native(), progress, {}, {}) && consistent &&
               item->getSize() > 0 && updates >= 2 && written == 2 * item->getSize() &&
               std::filesystem::file_size(out / L"payload.txt") == item->getSize() &&
               std::filesystem::file_size(out / L"copy.txt") == item->getSize();
        }
      } else {
        // Some readers recognize the plain-text fixture but provide no
        // named entries. Reject that archive without exposing a partial list.
        const auto error = archive->getLastError();
        if (!opened) {
          std::printf("refusal %ls: %d, entries: %zu\n", path.filename().c_str(),
                      static_cast<int>(error), archive->getFileList().size());
        }
        ok = opened || (archive->getFileList().empty() &&
                        (error == Archive::Error::ERROR_INVALID_ARCHIVE_FORMAT ||
                         error == Archive::Error::ERROR_ARCHIVE_INVALID));
      }
    } catch (const std::exception& e) {
      std::printf("threw: %s\n", e.what());
    }
    std::printf("%s %ls %ls\n", ok ? "ok  " : "FAIL", wanted.c_str(),
                path.filename().c_str());
    failed += ok ? 0 : 1;
  }
  std::printf("archive_test: %d checked, %d failed\n", checked, failed);
  return failed == 0 && checked > 0 ? 0 : 1;
}
