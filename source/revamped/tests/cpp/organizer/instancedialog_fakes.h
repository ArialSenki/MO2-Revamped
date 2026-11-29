// MO2 Revamped: the plugins as the instance manager asks them, for instancedialog_test (not
// shipped). Force-included by coverage.ps1; the include guard keeps plugincontainer.h out.
#pragma once

#define PLUGINCONTAINER_H

#include <vector>

namespace MOBase
{
class IPluginGame;
}

class PluginContainer
{
public:
  std::vector<MOBase::IPluginGame*> games;

  // only the games are asked for
  template <class T>
  const std::vector<T*>& plugins() const
  {
    return games;
  }
};
