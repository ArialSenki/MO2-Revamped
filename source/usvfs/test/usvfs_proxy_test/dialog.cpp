// The proxy's source with its message box recorded instead of shown (nothing may appear
// on screen or make a sound while the tests run).
#include "pch.h"

#include <windows_sane.h>

#include "dialog.h"

namespace proxytest
{

std::vector<std::wstring>& dialogs()
{
  static std::vector<std::wstring> texts;
  return texts;
}

static int recordDialog(HWND, LPCWSTR text, LPCWSTR, UINT)
{
  dialogs().push_back(text);
  return IDOK;
}

}  // namespace proxytest

#undef MessageBox
#define MessageBox proxytest::recordDialog
#define main usvfsProxyMain
#include "../../src/usvfs_proxy/main.cpp"
#undef main

namespace proxytest
{

int runProxyMain(std::vector<std::string> arguments)
{
  arguments.insert(arguments.begin(), "usvfs_proxy");
  std::vector<char*> argv;
  for (std::string& argument : arguments) {
    argv.push_back(argument.data());
  }
  return usvfsProxyMain(static_cast<int>(argv.size()), argv.data());
}

}  // namespace proxytest
