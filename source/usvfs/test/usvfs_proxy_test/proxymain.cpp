// The proxy's source, for what only its main() called from here can show.
#include "pch.h"

#include "proxymain.h"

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
