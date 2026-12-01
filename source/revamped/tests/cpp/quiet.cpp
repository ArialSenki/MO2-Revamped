// MO2 Revamped: linked into the Qt tests by coverage.ps1 (not shipped), so that nothing
// they show can sound and nothing they delete goes to the user's Recycle Bin. Qt's
// Windows platform plays a system sound for a message box and for a menu (PlaySoundW)
// and beeps (MessageBeep); on the private desktop they would still be heard. The calls
// are replaced in that plugin's import table as the application starts. Qt's offscreen
// platform has no sounds. uibase.dll's shell deletions to the bin delete for good: a
// test that puts its own shell call there (shell_seam.h) still gets the flags as asked.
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

ULONG_PTR g_fileOperation = 0;

int WINAPI noRecycleBin(SHFILEOPSTRUCTW* operation)
{
  SHFILEOPSTRUCTW asked = *operation;
  asked.fFlags &= static_cast<FILEOP_FLAGS>(~(FOF_ALLOWUNDO | FOF_WANTNUKEWARNING));
  const int result =
      reinterpret_cast<shellseam::FileOpFn>(g_fileOperation)(&asked);
  operation->fAnyOperationsAborted = asked.fAnyOperationsAborted;
  return result;
}

void quiet()
{
  // uibase's calls and the program's own (organizer sources compiled into a test)
  static ULONG_PTR own = 0;
  if (shellseam::findImport("SHFileOperationW", L"uibase.dll") != nullptr) {
    shellseam::replaceImport("SHFileOperationW", &noRecycleBin, g_fileOperation,
                             L"uibase.dll");
  }
  if (shellseam::findImport("SHFileOperationW", nullptr) != nullptr) {
    shellseam::replaceImport("SHFileOperationW", &noRecycleBin, own, nullptr);
    if (g_fileOperation == 0) {
      g_fileOperation = own;
    }
  }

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
