// MO2 Revamped: what the tests that make real ModInfo objects (modinfo_fakes.h) share (not
// shipped): the game plugin and a game feature of it, and what settings.cpp asks of the
// rest of the program. Include it from a single .cpp of the test.
#pragma once

#include "instancemanager.h"
#include "selfupdater.h"

#include <iplugingame.h>

#include <gameplugins.h>

#include <functional>

InstanceManager::InstanceManager() {}

InstanceManager& InstanceManager::singleton()
{
  static InstanceManager manager;
  return manager;
}

QString InstanceManager::globalInstancesRootPath() const
{
  return {};
}

#include "no_current_instance.inc"

UpdateChannel SelfUpdater::buildChannel()
{
  return UpdateChannel::Stable;
}

namespace
{

class Game : public MOBase::IPluginGame
{
public:
  QString m_short = "SkyrimSE";
  QString m_name  = "Skyrim Special Edition";
  QString m_nexus = "skyrimspecialedition";
  QStringList m_sources{"Skyrim"};
  QString m_data;
  QMap<QString, QDir> m_secondary;
  QStringList m_dlc, m_cc;

  QString gameName() const override { return m_name; }
  QString gameShortName() const override { return m_short; }
  QString gameNexusName() const override { return m_nexus; }
  QStringList primarySources() const override { return m_sources; }
  QDir dataDirectory() const override { return QDir(m_data); }
  QMap<QString, QDir> secondaryDataDirectories() const override { return m_secondary; }
  QStringList DLCPlugins() const override { return m_dlc; }
  QStringList CCPlugins() const override { return m_cc; }

  QString displayGameName() const override { return m_name; }
  QStringList validShortNames() const override { return {}; }
  bool init(MOBase::IOrganizer*) override { return true; }
  QString name() const override { return m_name; }
  QString author() const override { return {}; }
  QString description() const override { return {}; }
  MOBase::VersionInfo version() const override { return {}; }
  QList<MOBase::PluginSetting> settings() const override { return {}; }
  void detectGame() override {}
  void initializeProfile(const QDir&, ProfileSettings) const override {}
  std::vector<std::shared_ptr<const MOBase::ISaveGame>> listSaves(QDir) const override
  {
    return {};
  }
  bool isInstalled() const override { return true; }
  QIcon gameIcon() const override { return {}; }
  QDir gameDirectory() const override { return {}; }
  void setGamePath(const QString&) override {}
  QDir documentsDirectory() const override { return {}; }
  QDir savesDirectory() const override { return {}; }
  QList<MOBase::ExecutableForcedLoadSetting> executableForcedLoads() const override
  {
    return {};
  }
  void setGameVariant(const QString&) override {}
  QString binaryName() const override { return {}; }
  int nexusGameID() const override { return 0; }
  bool looksValid(QDir const&) const override { return true; }
  QString gameVersion() const override { return {}; }
  QString getLauncherName() const override { return {}; }
};

// the load order of the plugins
class Plugins : public MOBase::GamePlugins
{
public:
  QStringList m_order;
  std::function<void()> m_asked;

  void writePluginLists(const MOBase::IPluginList*) override {}
  void readPluginLists(MOBase::IPluginList*) override {}
  QStringList getLoadOrder() override
  {
    if (m_asked) {
      m_asked();
    }
    return m_order;
  }
  bool lightPluginsAreSupported() override { return false; }
  bool mediumPluginsAreSupported() override { return false; }
};

}  // namespace
