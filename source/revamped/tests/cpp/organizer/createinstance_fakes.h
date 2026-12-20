// MO2 Revamped: the plugins and the Nexus sign-in as the instance creation wizard asks them,
// for createinstance_test (not shipped). Force-included by coverage.ps1; the include guards
// keep plugincontainer.h and settingsdialognexus.h out.
#pragma once

#define PLUGINCONTAINER_H
#define SETTINGSDIALOGNEXUS_H

#include <set>
#include <vector>

class QAbstractButton;
class QListWidget;
class QWidget;
class Settings;

namespace MOBase
{
class IPluginGame;
}

// which games have archive invalidation, when the plugins are initialized at all
struct FakeFeatures
{
  bool known = false;
  std::set<const MOBase::IPluginGame*> invalidation;

  bool featuresKnown() const { return known; }
  template <class T>
  bool gameHasFeature(const MOBase::IPluginGame* game) const
  {
    return invalidation.count(game) != 0;
  }
};

class PluginContainer
{
public:
  std::vector<MOBase::IPluginGame*> games;
  FakeFeatures features;

  // only the games are asked for
  template <class T>
  const std::vector<T*>& plugins() const
  {
    return games;
  }
  const FakeFeatures& gameFeatures() const { return features; }
};

class NexusConnectionUI
{
public:
  static inline int made = 0;
  static inline int destroyed = 0;
  static inline QListWidget* log = nullptr;

  ~NexusConnectionUI() { ++destroyed; }

  NexusConnectionUI(QWidget*, Settings*, QAbstractButton*, QAbstractButton*,
                    QAbstractButton*, QListWidget* logList)
  {
    ++made;
    log = logList;
  }
};
