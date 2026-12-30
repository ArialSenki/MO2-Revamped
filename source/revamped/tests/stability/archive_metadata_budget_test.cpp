// Windows, MSVC: cl /nologo /EHsc /std:c++20 /utf-8 /O2 archive_metadata_budget_test.cpp
#include "../../../upstream/modorganizer_super/archive/src/archiveitembudget.h"

#include <cstdio>
#include <string>

namespace {
int passed = 0;
int failed = 0;

void check(bool result, const char* message)
{
  if (result) {
    ++passed;
  } else {
    std::printf("FAIL: %s\n", message);
    ++failed;
  }
}
}  // namespace

int main()
{
  using Budget = ArchiveItemBudget;
  check(Budget::acceptsCount(0), "empty directory listing");
  check(Budget::acceptsCount(250000), "count at limit");
  check(!Budget::acceptsCount(250001), "count above limit");
  check(!Budget::acceptsCount(0xffffffffu), "maximum 32-bit count");

  Budget names;
  check(!names.admit(L"", false), "empty file name");
  check(!names.admit(L"/", true), "empty directory name");
  std::wstring name(4096, L'a');
  check(names.admit(name, false), "length at limit");
  name += L'\\';
  check(!names.admit(name, false), "file name above limit");
  check(names.admit(name, true), "directory slash excluded");
  name += L'/';
  check(!names.admit(name, true), "only one directory slash excluded");

  std::wstring nested = L"root";
  for (int i = 1; i < 64; ++i) {
    nested += i % 2 ? L"/a" : L"\\b";
  }
  check(names.admit(nested, false), "64 mixed components");
  check(names.admit(nested + L"/", true), "64 components in directory");
  check(!names.admit(nested + L"/c", false), "65 mixed components");

  // Only a single small string is reused; no archive or file data is needed.
  // 8191 * 4096 + 4086 bytes leave 10 for multi-byte names and a final byte.
  Budget total;
  const std::wstring block(4096, L'b');
  bool filled = true;
  for (int i = 0; i < 8191 && filled; ++i) {
    filled = total.admit(block, false);
  }
  check(filled && total.admit(std::wstring_view(block).substr(0, 4086), false),
        "32 MiB minus ten bytes");
  check(total.admit(L"\u00e9\u4e2d\U0001f600", false), "2 + 3 + 4 UTF-8 bytes");
  check(!total.admit(L"\u00e9", false), "reject a two-byte name with one left");
  check(total.admit(L"x/", true), "failed check consumed nothing");
  check(!total.admit(L"y", false), "no space left");
  check(Budget{}.admit(L"new", false), "fresh budget for a new open");

  std::printf("archive_metadata_budget_test: %d passed, %d failed\n", passed, failed);
  return failed ? 1 : 0;
}
