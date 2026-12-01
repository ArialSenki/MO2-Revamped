// MO2 Revamped: linked into the Qt tests by coverage.ps1 (not shipped), so that nothing
// they show can sound. Qt's Windows platform plays a system sound for a message box and
// for a menu (PlaySoundW) and beeps (MessageBeep); on the private desktop they would
// still be heard. The calls are replaced in that plugin's import table as the application
// starts. Qt's offscreen platform has no sounds.
#include "shell_seam.h"

#include <QCoreApplication>

namespace
{
BOOL WINAPI noBeep(UINT)
{
  return TRUE;
}

BOOL WINAPI noSound(LPCWSTR, HMODULE, DWORD)
{
  return TRUE;
}

void quiet()
{
  constexpr const wchar_t* platform = L"qwindows.dll";
  if (::GetModuleHandleW(platform) == nullptr) {
    return;
  }
  static ULONG_PTR beep  = 0;
  static ULONG_PTR sound = 0;
  shellseam::replaceImport("MessageBeep", &noBeep, beep, platform);
  shellseam::replaceImport("PlaySoundW", &noSound, sound, platform);
}
}  // namespace

Q_COREAPP_STARTUP_FUNCTION(quiet)
