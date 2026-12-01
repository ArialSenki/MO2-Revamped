// MO2 Revamped: lets a test stand in for the shell calls uibase.dll makes (not shipped).
// It rewrites uibase.dll's import table in the running test, so uibase needs no hook and
// exports nothing for it. Used by the uibase and organizer tests, and by quiet.cpp for
// another module's imports.
#pragma once

#include <windows.h>

#include <shellapi.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace shellseam
{
using ShellExecuteFn = BOOL(WINAPI*)(SHELLEXECUTEINFOW*);
using FileOpFn       = int(WINAPI*)(SHFILEOPSTRUCTW*);

// the import table entry of `module` (nullptr: the program itself) for `function`,
// nullptr when it isn't loaded or doesn't import it
inline ULONG_PTR* findImport(const char* function, const wchar_t* module)
{
  const auto base = reinterpret_cast<BYTE*>(::GetModuleHandleW(module));
  if (base != nullptr) {
    const auto dos = reinterpret_cast<IMAGE_DOS_HEADER*>(base);
    const auto nt  = reinterpret_cast<IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
    const auto& directory =
        nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    auto import = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR*>(
        base + directory.VirtualAddress);
    for (; directory.VirtualAddress != 0 && import->Name != 0; ++import) {
      if (import->OriginalFirstThunk == 0) {
        continue;
      }
      auto name =
          reinterpret_cast<IMAGE_THUNK_DATA*>(base + import->OriginalFirstThunk);
      auto slot = reinterpret_cast<IMAGE_THUNK_DATA*>(base + import->FirstThunk);
      for (; name->u1.AddressOfData != 0; ++name, ++slot) {
        if (IMAGE_SNAP_BY_ORDINAL(name->u1.Ordinal)) {
          continue;
        }
        const auto byName = reinterpret_cast<IMAGE_IMPORT_BY_NAME*>(
            base + name->u1.AddressOfData);
        if (std::strcmp(reinterpret_cast<const char*>(byName->Name), function) == 0) {
          return reinterpret_cast<ULONG_PTR*>(&slot->u1.Function);
        }
      }
    }
  }
  return nullptr;
}

// the import table entry of `module` (uibase.dll) for `function`; a test that can't get
// it ends here, before anything real could be launched
inline ULONG_PTR* importSlot(const char* function,
                             const wchar_t* module = L"uibase.dll")
{
  if (ULONG_PTR* slot = findImport(function, module)) {
    return slot;
  }
  std::printf("shell_seam: %ls doesn't import %s\n",
              module != nullptr ? module : L"the program", function);
  std::fflush(stdout);
  std::abort();
}

// puts `fn` where `module` calls `function`; nullptr puts the real one back. Returns
// what was set before, nullptr when that was the real one.
template <class Fn>
Fn replaceImport(const char* function, Fn fn, ULONG_PTR& real,
                 const wchar_t* module = L"uibase.dll")
{
  ULONG_PTR* slot = importSlot(function, module);
  if (real == 0) {
    real = *slot;
  }
  const ULONG_PTR previous = *slot;
  DWORD protection         = 0;
  if (!::VirtualProtect(slot, sizeof(*slot), PAGE_READWRITE, &protection)) {
    std::printf("shell_seam: can't replace %s\n", function);
    std::fflush(stdout);
    std::abort();
  }
  *slot = fn != nullptr ? reinterpret_cast<ULONG_PTR>(fn) : real;
  ::VirtualProtect(slot, sizeof(*slot), protection, &protection);
  return previous == real ? nullptr : reinterpret_cast<Fn>(previous);
}

// the call under uibase's shell::Open(), Execute() and Explore()
inline ShellExecuteFn setShellExecute(ShellExecuteFn fn)
{
  static ULONG_PTR real = 0;
  return replaceImport("ShellExecuteExW", fn, real);
}

// the call under uibase's shellCopy(), shellMove(), shellRename() and shellDelete()
inline FileOpFn setFileOperation(FileOpFn fn)
{
  static ULONG_PTR real = 0;
  return replaceImport("SHFileOperationW", fn, real);
}
}  // namespace shellseam
