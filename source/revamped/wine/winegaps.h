// Under Wine and Proton: stands in for system functions that Wine only has as
// stubs ending the process and that Qt calls. Shared by ModOrganizer.exe and
// nxmhandler.exe, which both open Qt windows; call it before the QApplication.
// Nothing happens on Windows.
#pragma once

#include <windows.h>

#include <cstdint>
#include <cstring>

namespace mo2r::wine
{

// whether this process runs under Wine: Wine's ntdll exports wine_get_version,
// and a prefix whose Wine hides it still has Wine's own machine key
inline bool running()
{
  HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
  if (ntdll != nullptr && GetProcAddress(ntdll, "wine_get_version") != nullptr) {
    return true;
  }
  HKEY key = nullptr;
  if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"Software\\Wine", 0, KEY_READ, &key) ==
      ERROR_SUCCESS) {
    RegCloseKey(key);
    return true;
  }
  return false;
}

// fails as the real function does when there is no profile to give
inline HANDLE WINAPI noIccProfile(HANDLE, DWORD)
{
  SetLastError(ERROR_CALL_NOT_IMPLEMENTED);
  return nullptr;
}

enum class GapResult
{
  NotWine,     // on Windows: nothing to do
  NotNeeded,   // Wine without that function (or without mscms)
  Filled,
  Failed       // the code could not be made writable
};

// Qt 6.12's Windows platform plugin reads each screen's colour profile with
// mscms' WcsCreateIccProfile. Wine 10 has it only as a stub that ends the
// process ("unimplemented function"), so MO2 and nxmhandler died as their first
// window opened. Wine has no screen profiles to give: the function now fails
// instead, and Qt keeps sRGB. The start of the function is replaced with a jump
// (12 bytes, x64), as the stub never returns anyway
inline GapResult fillGaps()
{
  if (!running()) {
    return GapResult::NotWine;
  }

  HMODULE mscms = LoadLibraryW(L"mscms.dll");
  auto* target  = mscms == nullptr ? nullptr
                                   : reinterpret_cast<unsigned char*>(
                                        GetProcAddress(mscms, "WcsCreateIccProfile"));
  if (target == nullptr) {
    return GapResult::NotNeeded;
  }

  // mov rax, <noIccProfile>; jmp rax
  unsigned char jump[12] = {0x48, 0xB8, 0, 0, 0, 0, 0, 0, 0, 0, 0xFF, 0xE0};
  const auto replacement = reinterpret_cast<std::uintptr_t>(&noIccProfile);
  std::memcpy(jump + 2, &replacement, sizeof(replacement));

  DWORD protection = 0;
  if (!VirtualProtect(target, sizeof(jump), PAGE_EXECUTE_READWRITE, &protection)) {
    return GapResult::Failed;
  }
  std::memcpy(target, jump, sizeof(jump));
  VirtualProtect(target, sizeof(jump), protection, &protection);
  FlushInstructionCache(GetCurrentProcess(), target, sizeof(jump));
  return GapResult::Filled;
}

}  // namespace mo2r::wine
