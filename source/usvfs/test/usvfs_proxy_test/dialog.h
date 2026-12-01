#pragma once

#include <string>
#include <vector>

namespace proxytest
{

// the proxy's main(), compiled into the test
int runProxyMain(std::vector<std::string> arguments);

// what the proxy's message boxes would have said
std::vector<std::wstring>& dialogs();

}  // namespace proxytest
