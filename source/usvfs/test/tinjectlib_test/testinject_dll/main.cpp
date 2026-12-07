#include "main.h"

#include <intrin.h>

// Exits with 10003 when the injection stub called this with the stack aligned as the
// x64 calling convention wants (16 bytes before the call, so 8 past it once the return
// address is pushed), 10004 when not. The x64 emulation of Windows on ARM stops on a
// misaligned stack where real CPUs mostly let it pass.
void __cdecl InitStackAligned(LPVOID, size_t)
{
#if defined(_M_X64)
  const auto entry = reinterpret_cast<uintptr_t>(_AddressOfReturnAddress());
  ExitProcess(entry % 16 == 8 ? 10003 : 10004);
#else
  ExitProcess(10003);
#endif
}

void __cdecl InitNoQuit(LPVOID, size_t)
{
  // nop
}

void __cdecl InitNoParam(LPVOID, size_t)
{
  ExitProcess(10001);
}

void __cdecl InitComplexParam(LPVOID userData, size_t)
{
  LPCWSTR string = (LPCWSTR)userData;
  if (wcscmp(string, L"magic_parameter") == 0) {
    ExitProcess(10002);
  } else {
    ExitProcess(20003);
  }
}

BOOL APIENTRY DllMain(HMODULE, DWORD reasonForCall, LPVOID)
{
  switch (reasonForCall) {
  case DLL_PROCESS_ATTACH: {
  } break;
  case DLL_PROCESS_DETACH: {
  } break;
  case DLL_THREAD_ATTACH: {
  } break;
  case DLL_THREAD_DETACH: {
  } break;
  }
  return TRUE;
}
