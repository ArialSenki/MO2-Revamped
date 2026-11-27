#include "organizerpluginhost.h"

#include "organizercore.h"
#include "organizerproxy.h"
#include "plugincontainer.h"
#include "settings.h"

OrganizerPluginHost::OrganizerPluginHost(OrganizerCore& core) : m_core(core) {}

MOBase::IOrganizer* OrganizerPluginHost::createOrganizer(PluginContainer* container,
                                                         MOBase::IPlugin* plugin)
{
  return new OrganizerProxy(&m_core, container, plugin);
}

void OrganizerPluginHost::startPlugin(MOBase::IOrganizer* organizer, QMainWindow* mainWindow)
{
  auto* proxy = static_cast<OrganizerProxy*>(organizer);
  proxy->connectSignals();
  proxy->m_ProfileChanged(nullptr, m_core.currentProfile());

  if (mainWindow) {
    proxy->m_UserInterfaceInitialized(mainWindow);
  }
}

void OrganizerPluginHost::stopPlugin(MOBase::IOrganizer* organizer)
{
  static_cast<OrganizerProxy*>(organizer)->disconnectSignals();
}

void OrganizerPluginHost::registerPluginSettings(MOBase::IPlugin* plugin)
{
  m_core.settings().plugins().registerPlugin(plugin);
}

void OrganizerPluginHost::unregisterPluginSettings(MOBase::IPlugin* plugin)
{
  m_core.settings().plugins().unregisterPlugin(plugin);
}

void OrganizerPluginHost::clearPluginSettings()
{
  m_core.settings().plugins().clearPlugins();
}

void OrganizerPluginHost::blacklistPlugin(const QString& fileName)
{
  m_core.settings().plugins().addBlacklist(fileName);
}

bool OrganizerPluginHost::isBlacklisted(const QString& fileName) const
{
  return m_core.settings().plugins().blacklisted(fileName);
}

void OrganizerPluginHost::giveInstallationManager(MOBase::IPluginInstaller* installer)
{
  installer->setInstallationManager(m_core.installationManager());
}

const MOBase::IPluginGame* OrganizerPluginHost::managedGame() const
{
  return m_core.managedGame();
}

QVariant OrganizerPluginHost::persistent(const QString& pluginName, const QString& key,
                                         const QVariant& def) const
{
  return m_core.persistent(pluginName, key, def);
}

void OrganizerPluginHost::setPersistent(const QString& pluginName, const QString& key,
                                        const QVariant& value)
{
  m_core.setPersistent(pluginName, key, value, true);
}

MOBase::IPluginDiagnose* OrganizerPluginHost::diagnose()
{
  return &m_core;
}

void OrganizerPluginHost::connectPlugins(PluginContainer* container)
{
  m_core.connectPlugins(container);
}

void OrganizerPluginHost::onManagedGameChanged(QObject* context, std::function<void()> f)
{
  QObject::connect(&m_core, &OrganizerCore::managedGameChanged, context, [f] {
    f();
  });
}

// the container of the running program works on the OrganizerCore through its host; with no
// OrganizerCore (the windows that open before an instance is) it has no host
PluginContainer::PluginContainer(OrganizerCore* organizer)
    : PluginContainer(organizer ? std::make_unique<OrganizerPluginHost>(*organizer)
                                : std::unique_ptr<OrganizerPluginHost>())
{}
