// MO2 Revamped: a DLL with no export table, for rootlaunch_test (built as noexport.dll by run.ps1):
// a real DLL that nothing can import by name
#include <windows.h>

BOOL WINAPI DllMain(HINSTANCE, DWORD, LPVOID)
{
  return TRUE;
}
