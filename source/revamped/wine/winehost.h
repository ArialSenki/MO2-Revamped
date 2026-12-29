#pragma once

#include <QtGlobal>
#ifdef Q_OS_WIN
#include <windows.h>
#endif

namespace mo2r::wine
{
// New defaults require Wine's own ntdll export, never a registry hint.
inline bool nativeWine()
{
#ifdef Q_OS_WIN
  static const bool result = [] {
    const auto module = GetModuleHandleW(L"ntdll.dll");
    return module && GetProcAddress(module, "wine_get_version") != nullptr;
  }();
  return result;
#else
  return false;
#endif
}
}  // namespace mo2r::wine
