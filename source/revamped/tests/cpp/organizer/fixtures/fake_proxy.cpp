// MO2 Revamped: a stand-in proxy DLL for rootlaunch_test and importpatch_test (built as d3d11.dll
// by run.ps1; a second build with PROXY_RESULT=42 stands for the mod's copy that gets loaded instead)
#ifndef PROXY_RESULT
#define PROXY_RESULT 1
#endif

extern "C" __declspec(dllexport) int ProxyExport()
{
  return PROXY_RESULT;
}
