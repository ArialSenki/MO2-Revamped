// MO2 Revamped: a second stand-in game exe for rootlaunch_test (built as game2.exe by run.ps1): its
// import table names two DLLs, d3d11.dll and dxgi.dll (dxgi built from fake_proxy with PROXY_FN=ProxyExport2)
extern "C" __declspec(dllimport) int ProxyExport();
extern "C" __declspec(dllimport) int ProxyExport2();

int main()
{
  return ProxyExport() + ProxyExport2();
}
