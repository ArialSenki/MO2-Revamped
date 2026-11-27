// MO2 Revamped: the plugin container's host (pluginhost.h) for the running program: each call
// goes to OrganizerCore, to the proxy that is the plugin's own organizer or to the settings.
#pragma once

#include "pluginhost.h"

class OrganizerCore;

class OrganizerPluginHost : public IPluginHost
{
public:
  explicit OrganizerPluginHost(OrganizerCore& core);

  MOBase::IOrganizer* createOrganizer(PluginContainer* container,
                                      MOBase::IPlugin* plugin) override;
  void startPlugin(MOBase::IOrganizer* organizer, QMainWindow* mainWindow) override;
  void stopPlugin(MOBase::IOrganizer* organizer) override;

  void registerPluginSettings(MOBase::IPlugin* plugin) override;
  void unregisterPluginSettings(MOBase::IPlugin* plugin) override;
  void clearPluginSettings() override;
  void blacklistPlugin(const QString& fileName) override;
  bool isBlacklisted(const QString& fileName) const override;

  void giveInstallationManager(MOBase::IPluginInstaller* installer) override;
  const MOBase::IPluginGame* managedGame() const override;

  QVariant persistent(const QString& pluginName, const QString& key,
                      const QVariant& def) const override;
  void setPersistent(const QString& pluginName, const QString& key,
                     const QVariant& value) override;

  MOBase::IPluginDiagnose* diagnose() override;
  void connectPlugins(PluginContainer* container) override;
  void onManagedGameChanged(QObject* context, std::function<void()> f) override;

private:
  OrganizerCore& m_core;
};
