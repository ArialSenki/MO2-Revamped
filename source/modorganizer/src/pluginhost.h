// MO2 Revamped: what the plugin container (plugincontainer.cpp) and the game features ask of
// OrganizerCore, as one interface: the organizer each plugin is given, the plugin settings and
// blacklist, the persistent values that say whether a plugin is enabled, the managed game, the
// installation manager for installers, and the program's own diagnosis. OrganizerPluginHost
// implements it by forwarding to OrganizerCore; the tests of plugincontainer.cpp implement it
// with a fake, so the container compiles and runs without OrganizerCore and OrganizerProxy.
// A container made with no host is the one of the windows that open before any instance is.
#pragma once

#include <QString>
#include <QVariant>

#include <functional>

class PluginContainer;
class QMainWindow;
class QObject;

namespace MOBase
{
class IOrganizer;
class IPlugin;
class IPluginDiagnose;
class IPluginGame;
class IPluginInstaller;
}  // namespace MOBase

class IPluginHost
{
public:
  virtual ~IPluginHost() = default;

  // the organizer the plugin is given in init() (a child of the plugin's object once the
  // container has it); may be null in a test whose plugins don't use it
  virtual MOBase::IOrganizer* createOrganizer(PluginContainer* container,
                                              MOBase::IPlugin* plugin) = 0;

  // connects the plugin's organizer to the program's signals and sends it the callbacks a
  // plugin loaded at startup gets: the profile, and the user interface when there is one
  virtual void startPlugin(MOBase::IOrganizer* organizer, QMainWindow* mainWindow) = 0;

  // disconnects the plugin's organizer again
  virtual void stopPlugin(MOBase::IOrganizer* organizer) = 0;

  // the plugin settings: a plugin's own (registered when it is, dropped when it goes), the
  // plugins the user blacklisted (by file name)
  virtual void registerPluginSettings(MOBase::IPlugin* plugin)   = 0;
  virtual void unregisterPluginSettings(MOBase::IPlugin* plugin) = 0;
  virtual void clearPluginSettings()                             = 0;
  virtual void blacklistPlugin(const QString& fileName)          = 0;
  virtual bool isBlacklisted(const QString& fileName) const      = 0;

  virtual void giveInstallationManager(MOBase::IPluginInstaller* installer) = 0;

  virtual const MOBase::IPluginGame* managedGame() const = 0;

  virtual QVariant persistent(const QString& pluginName, const QString& key,
                              const QVariant& def) const                    = 0;
  virtual void setPersistent(const QString& pluginName, const QString& key,
                             const QVariant& value)                        = 0;

  // the program's own diagnosis, and the connection of the plugins to the program once loaded
  virtual MOBase::IPluginDiagnose* diagnose()                   = 0;
  virtual void connectPlugins(PluginContainer* container)       = 0;

  // calls f whenever the managed game changes, for as long as context lives
  virtual void onManagedGameChanged(QObject* context, std::function<void()> f) = 0;
};
