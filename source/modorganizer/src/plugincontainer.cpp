#include "plugincontainer.h"
#include "gamestub.h"
#include "iuserinterface.h"
#include "pluginhost.h"
#include "report.h"
#include "settings.h"
#include "shared/util.h"
#include <log.h>
#include "shared/appconfig.h"
#include <QAction>
#include <QBuffer>
#include <QCoreApplication>
#include <QDirIterator>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>
#include <QCryptographicHash>
#include <pluginrequirements.h>
#include <QMessageBox>
#include <QPointer>
#include <QToolButton>
#include <boost/fusion/algorithm/iteration/for_each.hpp>
#include <boost/fusion/include/at_key.hpp>
#include <boost/fusion/include/for_each.hpp>
#include <boost/fusion/sequence/intrinsic/at_key.hpp>
#include <idownloadmanager.h>
#include <ipluginproxy.h>

using namespace MOBase;
using namespace MOShared;

namespace bf = boost::fusion;

namespace
{
// MO2 Revamped: the last plugin the load check file names, read whole: line by line,
// a read that failed (part of the file held by another program) gave empty lines for
// ever and MO2 hung. False when the file isn't there or can't be read: nothing is
// asked about a part of it
bool lastLoadCheckPlugin(QFile& file, QString* name)
{
  if (!file.exists() || !file.open(QIODevice::ReadOnly)) {
    return false;
  }
  QByteArray content = file.readAll();
  const bool read    = file.error() == QFileDevice::NoError;
  if (!read) {
    log::warn("the loadcheck file '{}' can't be read: {}",
              QDir::toNativeSeparators(file.fileName()), file.errorString());
  }
  file.close();
  QBuffer lines(&content);
  lines.open(QIODevice::ReadOnly);
  while (read && !lines.atEnd()) {
    *name = QString::fromUtf8(lines.readLine().constData()).trimmed();
  }
  return read;
}
}  // namespace

// Welcome to the wonderful world of MO2 plugin management!
//
// We'll start by the C++ side.
//
// There are 9 types of MO2 plugins, two of which cannot be standalone: IPluginDiagnose
// and IPluginFileMapper. This means that you can have a class implementing IPluginGame,
// IPluginDiagnose and IPluginFileMapper. It is not possible for a class to implement
// two full plugin types (e.g. IPluginPreview and IPluginTool).
//
// Plugins are fetch as QObject initially and must be "qobject-casted" to the right
// type.
//
// Plugins are stored in the PluginContainer class in various C++ containers: there is a
// vector that stores all the plugin as QObject, multiple vectors that stores the plugin
// of each types, a map to find IPlugin object from their names or from IPluginDiagnose
// or IFileMapper (since these do not inherit IPlugin, they cannot be downcasted).
//
// Requirements for plugins are stored in m_Requirements:
// - IPluginGame cannot be enabled by user. A game plugin is considered enable only if
// it is
//   the one corresponding to the currently managed games.
// - If a plugin has a master plugin (IPlugin::master()), it cannot be enabled/disabled
// by users,
//   and will follow the enabled/disabled state of its parent.
// - Each plugin has an "enabled" setting stored in persistence.  If the setting does
// not exist,
//   the plugin's enabledByDefault is used instead.
// - A plugin is considered disabled if the setting is false.
// - If the setting is true, a plugin is considered disabled if one of its
//   requirements is not met.
// - Users cannot enable a plugin if one of its requirements is not met.
//
// Now let's move to the Proxy side... Or the as of now, the Python side.
//
// Proxied plugins are much more annoying because they can implement all interfaces, and
// are given to MO2 as separate plugins... A Python class implementing IPluginGame and
// IPluginDiagnose will be seen by MO2 as two separate QObject, and they will all have
// the same name.
//
// When a proxied plugin is registered, a few things must be taken care of:
// - There can only be one plugin mapped to a name in the PluginContainer class, so we
// keep the
//   plugin corresponding to the most relevant class (see PluginTypeOrder), e.g. if the
//   class inherits both IPluginGame and IPluginFileMapper, we map the name to the C++
//   QObject corresponding to the IPluginGame.
// - When a proxied plugin implements multiple interfaces, the IPlugin corresponding to
// the most
//   important interface is set as the parent (hidden) of the other IPlugin through
//   PluginRequirements. This way, the plugin are managed together (enabled/disabled
//   state). The "fake" children plugins will not be returned by
//   PluginRequirements::children().
// - Since each interface corresponds to a different QObject, we need to take care not
// to call
//   IPlugin::init() on each QObject, but only on the first one.
//
// All the proxied plugins are linked to the proxy plugin by PluginRequirements. If the
// proxy plugin is disabled, the proxied plugins are not even loaded so not visible in
// the plugin management tab.

template <class T>
struct PluginTypeName;

template <>
struct PluginTypeName<MOBase::IPlugin>
{
  static QString value() { return QT_TR_NOOP("Plugin"); }
};
template <>
struct PluginTypeName<MOBase::IPluginDiagnose>
{
  static QString value() { return QT_TR_NOOP("Diagnose"); }
};
template <>
struct PluginTypeName<MOBase::IPluginGame>
{
  static QString value() { return QT_TR_NOOP("Game"); }
};
template <>
struct PluginTypeName<MOBase::IPluginInstaller>
{
  static QString value() { return QT_TR_NOOP("Installer"); }
};
template <>
struct PluginTypeName<MOBase::IPluginModPage>
{
  static QString value() { return QT_TR_NOOP("Mod Page"); }
};
template <>
struct PluginTypeName<MOBase::IPluginPreview>
{
  static QString value() { return QT_TR_NOOP("Preview"); }
};
template <>
struct PluginTypeName<MOBase::IPluginTool>
{
  static QString value() { return QT_TR_NOOP("Tool"); }
};
template <>
struct PluginTypeName<MOBase::IPluginProxy>
{
  static QString value() { return QT_TR_NOOP("Proxy"); }
};
template <>
struct PluginTypeName<MOBase::IPluginFileMapper>
{
  static QString value() { return QT_TR_NOOP("File Mapper"); }
};

QStringList PluginContainer::pluginInterfaces()
{
  // Find all the names:
  QStringList names;
  boost::mp11::mp_for_each<PluginTypeOrder>([&names](const auto* p) {
    using plugin_type = std::decay_t<decltype(*p)>;
    auto name         = PluginTypeName<plugin_type>::value();
    if (!name.isEmpty()) {
      names.append(name);
    }
  });

  return names;
}

// PluginRequirementProxy

const std::set<QString> PluginRequirements::s_CorePlugins{"INI Bakery"};

PluginRequirements::PluginRequirements(PluginContainer* pluginContainer,
                                       MOBase::IPlugin* plugin, MOBase::IOrganizer* organizer,
                                       MOBase::IPluginProxy* pluginProxy)
    : m_PluginContainer(pluginContainer), m_Plugin(plugin), m_PluginProxy(pluginProxy),
      m_Master(nullptr), m_Organizer(organizer)
{
  // There are a lots of things we cannot set here (e.g. m_Master) because we do not
  // know the order plugins are loaded.
}

void PluginRequirements::fetchRequirements()
{
  m_Requirements = m_Plugin->requirements();
}

IPluginProxy* PluginRequirements::proxy() const
{
  return m_PluginProxy;
}

std::vector<IPlugin*> PluginRequirements::proxied() const
{
  std::vector<IPlugin*> children;
  if (dynamic_cast<IPluginProxy*>(m_Plugin)) {
    for (auto* obj : m_PluginContainer->plugins<QObject>()) {
      auto* plugin = qobject_cast<IPlugin*>(obj);
      if (plugin && m_PluginContainer->requirements(plugin).proxy() == m_Plugin) {
        children.push_back(plugin);
      }
    }
  }
  return children;
}

IPlugin* PluginRequirements::master() const
{
  // If we have a m_Master, it was forced and thus override the default master().
  if (m_Master) {
    return m_Master;
  }

  if (m_Plugin->master().isEmpty()) {
    return nullptr;
  }

  return m_PluginContainer->plugin(m_Plugin->master());
}

void PluginRequirements::setMaster(IPlugin* master)
{
  m_Master = master;
}

std::vector<IPlugin*> PluginRequirements::children() const
{
  std::vector<IPlugin*> children;
  for (auto* obj : m_PluginContainer->plugins<QObject>()) {
    auto* plugin = qobject_cast<IPlugin*>(obj);

    // Not checking master() but requirements().master() due to "hidden"
    // masters.
    // If the master has the same name as the plugin, this is a "hidden"
    // master, we do not add it here.
    if (plugin && m_PluginContainer->requirements(plugin).master() == m_Plugin &&
        plugin->name() != m_Plugin->name()) {
      children.push_back(plugin);
    }
  }
  return children;
}

std::vector<IPluginRequirement::Problem> PluginRequirements::problems() const
{
  std::vector<IPluginRequirement::Problem> result;
  for (auto& requirement : m_Requirements) {
    if (auto p = requirement->check(m_Organizer)) {
      result.push_back(*p);
    }
  }
  return result;
}

bool PluginRequirements::canEnable() const
{
  return problems().empty();
}

bool PluginRequirements::isCorePlugin() const
{
  // Let's consider game plugins as "core":
  if (m_PluginContainer->implementInterface<IPluginGame>(m_Plugin)) {
    return true;
  }

  return s_CorePlugins.contains(m_Plugin->name());
}

std::vector<MOBase::IPlugin*> PluginRequirements::requiredFor() const
{
  std::vector<MOBase::IPlugin*> required;
  std::set<MOBase::IPlugin*> visited;
  requiredFor(required, visited);
  return required;
}

void PluginRequirements::requiredFor(std::vector<MOBase::IPlugin*>& required,
                                     std::set<MOBase::IPlugin*>& visited) const
{
  // Handle cyclic dependencies.
  if (visited.contains(m_Plugin)) {
    return;
  }
  visited.insert(m_Plugin);

  for (auto& [plugin, requirements] : m_PluginContainer->m_Requirements) {

    // If the plugin is not enabled, discard:
    if (!m_PluginContainer->isEnabled(plugin)) {
      continue;
    }

    // Check the requirements:
    for (auto& requirement : requirements.m_Requirements) {

      // We check for plugin dependency. Game dependency are not checked this way.
      if (auto* pdep =
              dynamic_cast<const PluginDependencyRequirement*>(requirement.get())) {

        // Check if at least one of the plugin in the requirements is enabled (except
        // this one):
        bool oneEnabled = false;
        for (auto& pluginName : pdep->pluginNames()) {
          if (pluginName != m_Plugin->name() &&
              m_PluginContainer->isEnabled(pluginName)) {
            oneEnabled = true;
            break;
          }
        }

        // No plugin enabled found, so the plugin requires this plugin:
        if (!oneEnabled) {
          required.push_back(plugin);
          requirements.requiredFor(required, visited);
          break;
        }
      }
    }
  }
}

// PluginContainer

// the folder the plugins/ folder is looked for under, unless a test says another
static QString s_applicationDirectory;

static QString applicationDirectory()
{
  return s_applicationDirectory.isEmpty() ? qApp->applicationDirPath()
                                          : s_applicationDirectory;
}

void PluginContainer::setApplicationDirectory(const QString& directory)
{
  s_applicationDirectory = directory;
}


PluginContainer::PluginContainer(std::unique_ptr<IPluginHost> host)
    : m_OwnedHost(std::move(host)), m_Host(m_OwnedHost.get()), m_UserInterface(nullptr),
      m_GameFeatures(std::make_unique<GameFeatures>(this, m_Host)), m_PreviewGenerator(*this)
{}

PluginContainer::~PluginContainer()
{
  m_Host = nullptr;
  log::debug("exit: unloading plugins");
  unloadPlugins();
  log::debug("exit: plugins unloaded");
}

void PluginContainer::startPlugins(IUserInterface* userInterface)
{
  m_UserInterface = userInterface;
  startPluginsImpl(plugins<QObject>());
}

QStringList PluginContainer::implementedInterfaces(IPlugin* plugin) const
{
  // We need a QObject to be able to qobject_cast<> to the plugin types:
  QObject* oPlugin = as_qobject(plugin);

  if (!oPlugin) {
    return {};
  }

  return implementedInterfaces(oPlugin);
}

QStringList PluginContainer::implementedInterfaces(QObject* oPlugin) const
{
  // Find all the names:
  QStringList names;
  boost::mp11::mp_for_each<PluginTypeOrder>([oPlugin, &names](const auto* p) {
    using plugin_type = std::decay_t<decltype(*p)>;
    if (qobject_cast<plugin_type*>(oPlugin)) {
      auto name = PluginTypeName<plugin_type>::value();
      if (!name.isEmpty()) {
        names.append(name);
      }
    }
  });

  // If the plugin implements at least one interface other than IPlugin, remove IPlugin:
  if (names.size() > 1) {
    names.removeAll(PluginTypeName<IPlugin>::value());
  }

  return names;
}

QString PluginContainer::topImplementedInterface(IPlugin* plugin) const
{
  auto interfaces = implementedInterfaces(plugin);
  return interfaces.isEmpty() ? "" : interfaces[0];
}

bool PluginContainer::isBetterInterface(QObject* lhs, QObject* rhs) const
{
  int count = 0, lhsIdx = -1, rhsIdx = -1;
  boost::mp11::mp_for_each<PluginTypeOrder>([&](const auto* p) {
    using plugin_type = std::decay_t<decltype(*p)>;
    if (lhsIdx < 0 && qobject_cast<plugin_type*>(lhs)) {
      lhsIdx = count;
    }
    if (rhsIdx < 0 && qobject_cast<plugin_type*>(rhs)) {
      rhsIdx = count;
    }
    ++count;
  });
  return lhsIdx < rhsIdx;
}

QStringList PluginContainer::pluginFileNames() const
{
  QStringList result;
  for (QPluginLoader* loader : m_PluginLoaders) {
    result.append(loader->fileName());
  }
  // a stand-in's real plugin may still be loaded: its translations too
  for (const auto& stub : m_GameStubs) {
    result.append(filepath(stub.get()));
  }
  std::vector<IPluginProxy*> proxyList = bf::at_key<IPluginProxy>(m_Plugins);
  for (IPluginProxy* proxy : proxyList) {
    QStringList proxiedPlugins =
        proxy->pluginList(applicationDirectory() + "/" + ToQString(AppConfig::pluginPath()));
    result.append(proxiedPlugins);
  }
  return result;
}

QObject* PluginContainer::as_qobject(MOBase::IPlugin* plugin) const
{
  // Find the correspond QObject - Can this be done safely with a cast?
  auto& objects = bf::at_key<QObject>(m_Plugins);
  auto it =
      std::find_if(std::begin(objects), std::end(objects), [plugin](QObject* obj) {
        return qobject_cast<IPlugin*>(obj) == plugin;
      });

  if (it == std::end(objects)) {
    return nullptr;
  }

  return *it;
}

bool PluginContainer::initPlugin(IPlugin* plugin, IPluginProxy* pluginProxy,
                                 bool skipInit)
{
  // when MO has no instance loaded, init() is not called on plugins, except
  // for proxy plugins, where init() is called with a null IOrganizer
  //
  // after proxies are initialized, instantiate() is called for all the plugins
  // they've discovered, but as for regular plugins, init() won't be
  // called on them if m_OrganizerCore is null

  if (plugin == nullptr) {
    return false;
  }

  MOBase::IOrganizer* proxy = nullptr;
  if (m_Host) {
    proxy = m_Host->createOrganizer(this, plugin);
    if (proxy) {
      proxy->setParent(as_qobject(plugin));
    }
  }

  // Check if it is a proxy plugin:
  bool isProxy = dynamic_cast<IPluginProxy*>(plugin);

  auto [it, bl] = m_Requirements.emplace(
      plugin, PluginRequirements(this, plugin, proxy, pluginProxy));

  if (!m_Host && !isProxy) {
    return true;
  }

  if (skipInit) {
    return true;
  }

  if (!plugin->init(proxy)) {
    log::warn("plugin failed to initialize");
    return false;
  }

  // Update requirements:
  it->second.fetchRequirements();

  return true;
}

void PluginContainer::registerGame(IPluginGame* game)
{
  m_SupportedGames.insert({game->gameName(), game});
}

void PluginContainer::unregisterGame(MOBase::IPluginGame* game)
{
  m_SupportedGames.erase(game->gameName());
}

IPlugin* PluginContainer::registerPlugin(QObject* plugin, const QString& filepath,
                                         MOBase::IPluginProxy* pluginProxy)
{

  // generic treatment for all plugins
  IPlugin* pluginObj = qobject_cast<IPlugin*>(plugin);
  if (pluginObj == nullptr) {
    log::debug("PluginContainer::registerPlugin() called with a non IPlugin QObject.");
    return nullptr;
  }

  // If we already a plugin with this name:
  bool skipInit  = false;
  auto& mapNames = bf::at_key<QString>(m_AccessPlugins);
  if (mapNames.contains(pluginObj->name())) {

    IPlugin* other = mapNames[pluginObj->name()];

    // If both plugins are from the same proxy and the same file, this is usually
    // ok (in theory some one could write two different classes from the same Python
    // file/module):
    if (pluginProxy && m_Requirements.at(other).proxy() == pluginProxy &&
        this->filepath(other) == QDir::cleanPath(filepath)) {

      // Plugin has already been initialized:
      skipInit = true;

      if (isBetterInterface(plugin, as_qobject(other))) {
        log::debug(
            "replacing plugin '{}' with interfaces [{}] by one with interfaces [{}]",
            pluginObj->name(), implementedInterfaces(other).join(", "),
            implementedInterfaces(plugin).join(", "));
        bf::at_key<QString>(m_AccessPlugins)[pluginObj->name()] = pluginObj;
      }
    } else {
      log::warn("Trying to register two plugins with the name '{}' (from {} and {}), "
                "the second one will not be registered.",
                pluginObj->name(), this->filepath(other), QDir::cleanPath(filepath));
      return nullptr;
    }
  } else {
    bf::at_key<QString>(m_AccessPlugins)[pluginObj->name()] = pluginObj;
  }

  // Storing the original QObject* is a bit of a hack as I couldn't figure out any
  // way to cast directly between IPlugin* and IPluginDiagnose*
  bf::at_key<QObject>(m_Plugins).push_back(plugin);

  plugin->setProperty("filepath", QDir::cleanPath(filepath));
  plugin->setParent(this);

  if (m_Host) {
    m_Host->registerPluginSettings(pluginObj);
  }

  {  // diagnosis plugin
    IPluginDiagnose* diagnose = qobject_cast<IPluginDiagnose*>(plugin);
    if (diagnose != nullptr) {
      bf::at_key<IPluginDiagnose>(m_Plugins).push_back(diagnose);
      bf::at_key<IPluginDiagnose>(m_AccessPlugins)[diagnose] = pluginObj;
      diagnose->onInvalidated([&]() {
        emit diagnosisUpdate();
      });
    }
  }
  {  // file mapper plugin
    IPluginFileMapper* mapper = qobject_cast<IPluginFileMapper*>(plugin);
    if (mapper != nullptr) {
      bf::at_key<IPluginFileMapper>(m_Plugins).push_back(mapper);
      bf::at_key<IPluginFileMapper>(m_AccessPlugins)[mapper] = pluginObj;
    }
  }
  {  // mod page plugin
    IPluginModPage* modPage = qobject_cast<IPluginModPage*>(plugin);
    if (initPlugin(modPage, pluginProxy, skipInit)) {
      bf::at_key<IPluginModPage>(m_Plugins).push_back(modPage);
      emit pluginRegistered(modPage);
      return modPage;
    }
  }
  {  // game plugin
    IPluginGame* game = qobject_cast<IPluginGame*>(plugin);
    if (game) {
      game->detectGame();
      if (initPlugin(game, pluginProxy, skipInit)) {
        bf::at_key<IPluginGame>(m_Plugins).push_back(game);
        registerGame(game);
        emit pluginRegistered(game);
        return game;
      }
    }
  }
  {  // tool plugins
    IPluginTool* tool = qobject_cast<IPluginTool*>(plugin);
    if (initPlugin(tool, pluginProxy, skipInit)) {
      bf::at_key<IPluginTool>(m_Plugins).push_back(tool);
      emit pluginRegistered(tool);
      return tool;
    }
  }
  {  // installer plugins
    IPluginInstaller* installer = qobject_cast<IPluginInstaller*>(plugin);
    if (initPlugin(installer, pluginProxy, skipInit)) {
      bf::at_key<IPluginInstaller>(m_Plugins).push_back(installer);
      if (m_Host) {
        m_Host->giveInstallationManager(installer);
      }
      emit pluginRegistered(installer);
      return installer;
    }
  }
  {  // preview plugins
    IPluginPreview* preview = qobject_cast<IPluginPreview*>(plugin);
    if (initPlugin(preview, pluginProxy, skipInit)) {
      bf::at_key<IPluginPreview>(m_Plugins).push_back(preview);
      return preview;
    }
  }
  {  // proxy plugins
    IPluginProxy* proxy = qobject_cast<IPluginProxy*>(plugin);
    if (initPlugin(proxy, pluginProxy, skipInit)) {
      bf::at_key<IPluginProxy>(m_Plugins).push_back(proxy);
      emit pluginRegistered(proxy);

      QStringList filepaths =
          proxy->pluginList(applicationDirectory() + "/" + ToQString(AppConfig::pluginPath()));
      for (const QString& filepath : filepaths) {
        if (skippedForInstanceGame(filepath)) {
          continue;
        }
        loadProxied(filepath, proxy);
      }
      return proxy;
    }
  }

  {  // dummy plugins
    // only initialize these, no processing otherwise
    IPlugin* dummy = qobject_cast<IPlugin*>(plugin);
    if (initPlugin(dummy, pluginProxy, skipInit)) {
      bf::at_key<IPlugin>(m_Plugins).push_back(dummy);
      emit pluginRegistered(dummy);
      return dummy;
    }
  }

  return nullptr;
}

IPluginGame* PluginContainer::managedGame() const
{
  // TODO: This const_cast is safe but ugly. Most methods require a IPlugin*, so
  // returning a const-version if painful. This should be fixed by making methods accept
  // a const IPlugin* instead, but there are a few tricks with qobject_cast and const.
  return m_Host ? const_cast<IPluginGame*>(m_Host->managedGame()) : nullptr;
}

bool PluginContainer::isEnabled(IPlugin* plugin) const
{
  // Check if it's a game plugin:
  if (implementInterface<IPluginGame>(plugin)) {
    return plugin == m_Host->managedGame();
  }

  // Check the master, if any:
  auto& requirements = m_Requirements.at(plugin);

  if (requirements.master()) {
    return isEnabled(requirements.master());
  }

  // Check if the plugin is enabled:
  if (!m_Host->persistent(plugin->name(), "enabled", plugin->enabledByDefault()).toBool()) {
    return false;
  }

  // Check the requirements:
  return m_Requirements.at(plugin).canEnable();
}

void PluginContainer::setEnabled(MOBase::IPlugin* plugin, bool enable,
                                 bool dependencies)
{
  // If required, disable dependencies:
  if (!enable && dependencies) {
    for (auto* p : requirements(plugin).requiredFor()) {
      // No need to "recurse" here since requiredFor already does it.
      setEnabled(p, false, false);
    }
  }

  // Always disable/enable child plugins:
  for (auto* p : requirements(plugin).children()) {
    // "Child" plugin should have no dependencies.
    setEnabled(p, enable, false);
  }

  m_Host->setPersistent(plugin->name(), "enabled", enable);

  if (enable) {
    emit pluginEnabled(plugin);
  } else {
    emit pluginDisabled(plugin);
  }
}

MOBase::IPlugin* PluginContainer::plugin(QString const& pluginName) const
{
  auto& map = bf::at_key<QString>(m_AccessPlugins);
  auto it   = map.find(pluginName);
  if (it == std::end(map)) {
    return nullptr;
  }
  return it->second;
}

MOBase::IPlugin* PluginContainer::plugin(MOBase::IPluginDiagnose* diagnose) const
{
  auto& map = bf::at_key<IPluginDiagnose>(m_AccessPlugins);
  auto it   = map.find(diagnose);
  if (it == std::end(map)) {
    return nullptr;
  }
  return it->second;
}

bool PluginContainer::isEnabled(QString const& pluginName) const
{
  IPlugin* p = plugin(pluginName);
  return p ? isEnabled(p) : false;
}
bool PluginContainer::isEnabled(MOBase::IPluginDiagnose* diagnose) const
{
  IPlugin* p = plugin(diagnose);
  return p ? isEnabled(p) : false;
}

const PluginRequirements& PluginContainer::requirements(IPlugin* plugin) const
{
  return m_Requirements.at(plugin);
}

MOBase::IOrganizer* PluginContainer::organizerProxy(MOBase::IPlugin* plugin) const
{
  return requirements(plugin).m_Organizer;
}

MOBase::IPluginProxy* PluginContainer::pluginProxy(MOBase::IPlugin* plugin) const
{
  return requirements(plugin).proxy();
}

QString PluginContainer::filepath(MOBase::IPlugin* plugin) const
{
  return as_qobject(plugin)->property("filepath").toString();
}

IPluginGame* PluginContainer::game(const QString& name) const
{
  auto iter = m_SupportedGames.find(name);
  if (iter != m_SupportedGames.end()) {
    return iter->second;
  } else {
    return nullptr;
  }
}

void PluginContainer::startPluginsImpl(const std::vector<QObject*>& plugins) const
{
  // setUserInterface()
  if (m_UserInterface) {
    for (auto* plugin : plugins) {
      if (auto* proxy = qobject_cast<IPluginProxy*>(plugin)) {
        proxy->setParentWidget(m_UserInterface->mainWindow());
      }
      if (auto* modPage = qobject_cast<IPluginModPage*>(plugin)) {
        modPage->setParentWidget(m_UserInterface->mainWindow());
      }
      if (auto* tool = qobject_cast<IPluginTool*>(plugin)) {
        tool->setParentWidget(m_UserInterface->mainWindow());
      }
      if (auto* installer = qobject_cast<IPluginInstaller*>(plugin)) {
        installer->setParentWidget(m_UserInterface->mainWindow());
      }
    }
  }

  // Trigger initial callbacks, e.g. onUserInterfaceInitialized and onProfileChanged.
  if (m_Host) {
    for (auto* object : plugins) {
      auto* plugin = qobject_cast<IPlugin*>(object);
      m_Host->startPlugin(organizerProxy(plugin),
                          m_UserInterface ? m_UserInterface->mainWindow() : nullptr);
    }
  }
}

std::vector<QObject*> PluginContainer::loadProxied(const QString& filepath,
                                                   IPluginProxy* proxy)
{
  std::vector<QObject*> proxiedPlugins;

  try {
    // We get a list of matching plugins as proxies can return multiple plugins
    // per file and do not  have a good way of supporting multiple inheritance.
    QList<QObject*> matchingPlugins = proxy->load(filepath);

    // We are going to group plugin by names and "fix" them later:
    std::map<QString, std::vector<IPlugin*>> proxiedByNames;

    for (QObject* proxiedPlugin : matchingPlugins) {
      if (proxiedPlugin != nullptr) {

        if (IPlugin* proxied = registerPlugin(proxiedPlugin, filepath, proxy);
            proxied) {
          log::debug("loaded plugin '{}' from '{}' - [{}]", proxied->name(),
                     QFileInfo(filepath).fileName(),
                     implementedInterfaces(proxied).join(", "));

          // Store the plugin for later:
          proxiedPlugins.push_back(proxiedPlugin);
          proxiedByNames[proxied->name()].push_back(proxied);
        } else {
          log::warn("plugin \"{}\" failed to load. If this plugin is for an older "
                    "version of MO "
                    "you have to update it or delete it if no update exists.",
                    filepath);
        }
      }
    }

    // Fake masters:
    for (auto& [name, proxiedPlugins] : proxiedByNames) {
      if (proxiedPlugins.size() > 1) {
        auto it = std::min_element(std::begin(proxiedPlugins), std::end(proxiedPlugins),
                                   [&](auto const& lhs, auto const& rhs) {
                                     return isBetterInterface(as_qobject(lhs),
                                                              as_qobject(rhs));
                                   });

        for (auto& proxiedPlugin : proxiedPlugins) {
          if (proxiedPlugin != *it) {
            m_Requirements.at(proxiedPlugin).setMaster(*it);
          }
        }
      }
    }
  } catch (const std::exception& e) {
    reportError(
        QObject::tr("failed to initialize plugin %1: %2")
                        .arg(filepath, QString::fromUtf8(e.what())));
  }

  return proxiedPlugins;
}

namespace
{
QString fomodDigest(const QString& path)
{
  QFile file(path);
  QCryptographicHash sha(QCryptographicHash::Sha256);
  if (!file.open(QIODevice::ReadOnly) || !sha.addData(&file))
    return {};
  return QString::fromLatin1(sha.result().toHex());
}

// Keep the plugin's logical name and blacklist entry. Never rewrite a user's
// DLL or expose extracted files in a shared temp directory.
QString selectFomod(const QString& bundled)
{
  const auto dir = applicationDirectory() + "/revamped-fomod/";
  QFile receipt(dir + "sha256.txt");
  if (!receipt.open(QIODevice::ReadOnly)) {
    log::warn("FOMOD checksum unavailable, using installed plugin '{}'", bundled);
    return bundled;
  }
  const auto expected = QString::fromLatin1(receipt.read(128)).trimmed().toLower();
  const auto actual = fomodDigest(bundled);
  if (expected.size() == 64 && expected == actual)
    return bundled;

  const auto fallback = dir + "installer_fomod.dll";
  if (expected.size() == 64 && fomodDigest(fallback) == expected &&
      QPluginLoader(fallback).metaData().value("IID").toString() ==
          QStringLiteral("org.tannin.InstallerFomod")) {
    log::warn("FOMOD checksum mismatch at '{}' (SHA256 {}), using verified copy '{}'",
              bundled, actual, fallback);
    return fallback;
  }
  log::error("FOMOD checksum mismatch at '{}' (SHA256 {}), no verified copy. "
             "Repair the MO2 Revamped installation.", bundled, actual);
  return {};
}
}

QObject* PluginContainer::loadQtPlugin(const QString& filepath)
{
  const auto bundled = applicationDirectory() + "/" +
                       ToQString(AppConfig::pluginPath()) + "/installer_fomod.dll";
  const bool primary = QFileInfo(filepath).fileName().compare(
                           "installer_fomod.dll", Qt::CaseInsensitive) == 0 &&
                       QFileInfo(filepath) == QFileInfo(bundled);
  const auto selected = primary ? selectFomod(bundled) : filepath;
  if (selected.isEmpty()) {
    m_FailedPlugins.push_back(filepath);
    return nullptr;
  }
  std::unique_ptr<QPluginLoader> pluginLoader(new QPluginLoader(selected, this));
  const auto metadata = pluginLoader->metaData();
  const bool fomod = metadata.value("IID").toString() ==
                     QStringLiteral("org.tannin.InstallerFomod");
  if (fomod && !primary && QFileInfo::exists(bundled)) {
    const auto preferred = selectFomod(bundled);
    if (preferred.isEmpty())
      return nullptr;
    const auto other = QPluginLoader(preferred).metaData();
    if (other.value("IID") == metadata.value("IID") &&
        other.value("className") == metadata.value("className")) {
      log::warn("skipping duplicate FOMOD installer '{}' in favor of '{}'", filepath,
                preferred);
      return nullptr;
    }
  }
  if (pluginLoader->instance() == nullptr) {
    m_FailedPlugins.push_back(filepath);
    log::error("failed to load plugin {}: {}", filepath, pluginLoader->errorString());
  } else {
    QObject* object = pluginLoader->instance();
    if (IPlugin* plugin = registerPlugin(object, filepath, nullptr); plugin) {
      if (fomod)
        log::info("loading FOMOD installer from '{}' version {} SHA256 {}", selected,
                  plugin->version().displayString(), fomodDigest(selected));
      log::debug("loaded plugin '{}' from '{}' - [{}]", plugin->name(),
                 QFileInfo(filepath).fileName(),
                 implementedInterfaces(plugin).join(", "));
      m_PluginLoaders.push_back(pluginLoader.release());
      return object;
    } else {
      m_FailedPlugins.push_back(filepath);
      log::warn("plugin '{}' failed to load (may be outdated)", filepath);
    }
  }
  return nullptr;
}

std::optional<QString> PluginContainer::isQtPluginFolder(const QString& filepath) const
{

  if (!QFileInfo(filepath).isDir()) {
    return {};
  }

  QDirIterator iter(filepath, QDir::Files | QDir::NoDotAndDotDot);
  while (iter.hasNext()) {
    iter.next();
    const auto filePath = iter.filePath();

    // not a library, skip
    if (!QLibrary::isLibrary(filePath)) {
      continue;
    }

    // check if we have proper metadata - this does not load the plugin (metaData()
    // should be very lightweight)
    const QPluginLoader loader(filePath);
    if (!loader.metaData().isEmpty()) {
      return filePath;
    }
  }

  return {};
}

void PluginContainer::loadPlugin(QString const& filepath)
{
  std::vector<QObject*> plugins;
  if (QFileInfo(filepath).isFile() && QLibrary::isLibrary(filepath)) {
    QObject* plugin = loadQtPlugin(filepath);
    if (plugin) {
      plugins.push_back(plugin);
    }
  } else if (auto p = isQtPluginFolder(filepath)) {
    QObject* plugin = loadQtPlugin(*p);
    if (plugin) {
      plugins.push_back(plugin);
    }
  } else {
    // We need to check if this can be handled by a proxy.
    for (auto* proxy : this->plugins<IPluginProxy>()) {
      auto filepaths =
          proxy->pluginList(applicationDirectory() + "/" + ToQString(AppConfig::pluginPath()));
      if (filepaths.contains(filepath)) {
        plugins = loadProxied(filepath, proxy);
        break;
      }
    }
  }

  for (auto* plugin : plugins) {
    emit pluginRegistered(qobject_cast<IPlugin*>(plugin));
  }

  startPluginsImpl(plugins);
}

void PluginContainer::unloadPlugin(MOBase::IPlugin* plugin, QObject* object)
{
  if (auto* game = qobject_cast<IPluginGame*>(object)) {

    if (game == managedGame()) {
      throw Exception("cannot unload the plugin for the currently managed game");
    }

    unregisterGame(game);
  }

  // We need to remove from the m_Plugins maps BEFORE unloading from the proxy
  // otherwise the qobject_cast to check the plugin type will not work.
  bf::for_each(m_Plugins, [object](auto& t) {
    using type = typename std::decay_t<decltype(t.second)>::value_type;

    // We do not want to remove from QObject since we are iterating over them.
    if constexpr (!std::is_same<type, QObject*>{}) {
      auto itp =
          std::find(t.second.begin(), t.second.end(), qobject_cast<type>(object));
      if (itp != t.second.end()) {
        t.second.erase(itp);
      }
    }
  });

  emit pluginUnregistered(plugin);

  // Remove from the members.
  if (auto* diagnose = qobject_cast<IPluginDiagnose*>(object)) {
    bf::at_key<IPluginDiagnose>(m_AccessPlugins).erase(diagnose);
  }
  if (auto* mapper = qobject_cast<IPluginFileMapper*>(object)) {
    bf::at_key<IPluginFileMapper>(m_AccessPlugins).erase(mapper);
  }

  auto& mapNames = bf::at_key<QString>(m_AccessPlugins);
  if (mapNames.contains(plugin->name())) {
    mapNames.erase(plugin->name());
  }

  m_Host->unregisterPluginSettings(plugin);

  // Force disconnection of the signals from the proxies. This is a safety
  // operations since those signals should be disconnected when the proxies
  // are destroyed anyway.
  m_Host->stopPlugin(organizerProxy(plugin));

  // Is this a proxied plugin?
  auto* proxy = pluginProxy(plugin);

  // a game stand-in has no loader of its own: it goes with its entry
  if (auto* stub = qobject_cast<GameStub*>(object)) {
    m_Requirements.erase(plugin);
    auto it = std::find_if(m_GameStubs.begin(), m_GameStubs.end(), [stub](auto& s) {
      return s.get() == stub;
    });
    if (it != m_GameStubs.end()) {
      m_GameStubs.erase(it);
    }
    return;
  }

  // MO2 Revamped: unloading can destroy the object (QPluginLoader::unload() deletes a DLL's
  // plugin, and its code goes with the library); only one still alive is deleted after
  const QPointer<QObject> alive(object);

  if (proxy) {
    proxy->unload(filepath(plugin));
  } else {
    // We need to find the loader.
    auto it = std::find_if(m_PluginLoaders.begin(), m_PluginLoaders.end(),
                           [object](auto* loader) {
                             return loader->instance() == object;
                           });

    if (it != m_PluginLoaders.end()) {
      if (!(*it)->unload()) {
        log::error("failed to unload {}: {}", (*it)->fileName(), (*it)->errorString());  // cov-exclude: Qt reports it only when Windows can't free the library, which a test can't make happen
      }
      delete *it;
      m_PluginLoaders.erase(it);
    } else {
      log::error("loader for plugin {} does not exist, cannot unload", plugin->name());
    }
  }

  if (alive) {
    alive->deleteLater();
  }

  // Do this at the end.
  m_Requirements.erase(plugin);
}

void PluginContainer::unloadPlugin(QString const& filepath)
{
  // We need to find all the plugins from the given path and
  // unload them:
  QString cleanPath = QDir::cleanPath(filepath);
  auto& objects     = bf::at_key<QObject>(m_Plugins);
  for (auto it = objects.begin(); it != objects.end();) {
    auto* plugin = qobject_cast<IPlugin*>(*it);
    if (this->filepath(plugin) == filepath) {
      unloadPlugin(plugin, *it);
      it = objects.erase(it);
    } else {
      ++it;
    }
  }
}

void PluginContainer::reloadPlugin(QString const& filepath)
{
  unloadPlugin(filepath);
  loadPlugin(filepath);
}

void PluginContainer::unloadPlugins()
{
  if (m_Host) {
    // this will clear several structures that can hold on to pointers to
    // plugins, as well as read the plugin blacklist from the ini file, which
    // is used in loadPlugins() below to skip plugins
    //
    // note that the first thing loadPlugins() does is call unloadPlugins(),
    // so this makes sure the blacklist is always available
    m_Host->clearPluginSettings();
  }

  bf::for_each(m_Plugins, [](auto& t) {
    t.second.clear();
  });
  bf::for_each(m_AccessPlugins, [](auto& t) {
    t.second.clear();
  });
  m_Requirements.clear();
  m_GameStubs.clear();

  while (!m_PluginLoaders.empty()) {
    QPluginLoader* loader = m_PluginLoaders.back();
    m_PluginLoaders.pop_back();
    if ((loader != nullptr) && !loader->unload()) {
      log::debug("failed to unload {}: {}", loader->fileName(), loader->errorString());
    }
    delete loader;
  }
}

void PluginContainer::loadPlugins()
{
  TimeThis tt("PluginContainer::loadPlugins()");

  unloadPlugins();

  // MO2 Revamped: the instance's game (set by MOApplication before this);
  // without one, in developer mode, or in the instance window's own container
  // (no organizer, before any instance is open), every plugin loads
  m_InstanceGame = (GlobalSettings::developerMode() || m_Host == nullptr)
                       ? QString()
                       : qApp->property("revampedInstanceGame").toString();
  readPluginGames();

  for (QObject* plugin : QPluginLoader::staticInstances()) {
    registerPlugin(plugin, "", nullptr);
  }

  QFile loadCheck;
  QString skipPlugin;

  if (m_Host) {
    loadCheck.setFileName(qApp->property("dataPath").toString() +
                          "/plugin_loadcheck.tmp");

    QString fileName;
    if (lastLoadCheckPlugin(loadCheck, &fileName)) {
      // oh, there was a failed plugin load last time. fileName is the plugin that
      // was loaded last

      log::warn("loadcheck file found for plugin '{}'", fileName);

      MOBase::TaskDialog dlg;

      const auto Skip      = QMessageBox::Ignore;
      const auto Blacklist = QMessageBox::Abort;
      const auto Load      = QMessageBox::Ok;

      const auto r =
          dlg.title(tr("Plugin error"))
              .main(tr("Mod Organizer failed to load the plugin '%1' last time it was "
                       "started.")
                        .arg(fileName))
              .content(tr(
                  "The plugin can be skipped for this session, blacklisted, "
                  "or loaded normally, in which case it might fail again. Blacklisted "
                  "plugins can be re-enabled later in the settings."))
              .icon(QMessageBox::Warning)
              .button({tr("Skip this plugin"), Skip})
              .button({tr("Blacklist this plugin"), Blacklist})
              .button({tr("Load this plugin"), Load})
              .exec();

      switch (r) {
      case Skip:
      case QMessageBox::Cancel:  // Esc or the X decide nothing lasting
        log::warn("user wants to skip plugin '{}'", fileName);
        skipPlugin = fileName;
        break;

      case Blacklist:
        log::warn("user wants to blacklist plugin '{}'", fileName);
        m_Host->blacklistPlugin(fileName);
        break;

      case Load:
        log::warn("user wants to load plugin '{}' anyway", fileName);
        break;
      }
    }

    loadCheck.open(QIODevice::WriteOnly);
  }

  QString pluginPath = applicationDirectory() + "/" + ToQString(AppConfig::pluginPath());
  log::debug("looking for plugins in {}", QDir::toNativeSeparators(pluginPath));
  QDirIterator iter(pluginPath, QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot);

  while (iter.hasNext()) {
    iter.next();

    if (skipPlugin.compare(iter.fileName(), Qt::CaseInsensitive) == 0) {
      log::debug("plugin \"{}\" skipped for this session", iter.fileName());
      continue;
    }

    if (m_Host) {
      if (m_Host->isBlacklisted(iter.fileName())) {
        log::debug("plugin \"{}\" blacklisted", iter.fileName());
        continue;
      }
    }

    if (loadCheck.isOpen()) {
      loadCheck.write(iter.fileName().toUtf8());
      loadCheck.write("\n");
      loadCheck.flush();
    }

    QString filepath = iter.filePath();
    if (QLibrary::isLibrary(filepath)) {
      if (!skippedForInstanceGame(filepath) && !registeredAsGameStub(filepath)) {
        loadQtPlugin(filepath);
      }
    } else if (auto p = isQtPluginFolder(filepath)) {
      // by its DLL, the name it is registered with (installer_omod.dll)
      if (!skippedForInstanceGame(*p) && !registeredAsGameStub(*p)) {
        loadQtPlugin(*p);
      }
    }
  }

  if (skipPlugin.isEmpty()) {
    // remove the load check file on success
    if (loadCheck.isOpen()) {
      loadCheck.remove();
    }
  } else {
    // remember the plugin for next time
    if (loadCheck.isOpen()) {
      loadCheck.close();
    }

    log::warn("user skipped plugin '{}', remembering in loadcheck", skipPlugin);
    loadCheck.open(QIODevice::WriteOnly);
    loadCheck.write(skipPlugin.toUtf8());
    loadCheck.write("\n");
    loadCheck.flush();
  }

  writePluginGames();

  bf::at_key<IPluginDiagnose>(m_Plugins).push_back(this);

  if (m_Host) {
    bf::at_key<IPluginDiagnose>(m_Plugins).push_back(m_Host->diagnose());
    m_Host->connectPlugins(this);
  }
}

// MO2 Revamped: plugin-games.json, beside the plugins, or in the global
// settings' folder (keyed by this installation) when that folder can't be
// written. MO2 writes it itself after loading the plugins, from each file's
// requirements(), so it can't go out of step with them: an entry holds the
// game names of the file's GameDependencyRequirement (an empty list when the
// file serves every game: a game plugin, a proxy, any other requirement or
// none) and the file's size and time, which must still match for the entry
// to count.
QString PluginContainer::pluginGamesPath(bool fallback) const
{
  const QString plugins =
      QDir::cleanPath(applicationDirectory() + "/" + ToQString(AppConfig::pluginPath()));
  if (!fallback) {
    return plugins + "/plugin-games.json";
  }
  const QByteArray key =
      QCryptographicHash::hash(plugins.toLower().toUtf8(), QCryptographicHash::Sha1).toHex();
  return GlobalSettings::directory() + "/plugin-games-" + QString::fromLatin1(key.left(12)) +
         ".json";
}

namespace
{
QJsonObject fileStamp(const QString& filepath)
{
  QFileInfo info(filepath);
  if (info.isDir()) {
    // a Python package: its __init__.py says what it is
    info = QFileInfo(QDir(filepath).filePath("__init__.py"));
  }
  QJsonObject stamp;
  stamp["size"]     = static_cast<qint64>(info.size());
  stamp["modified"] = info.lastModified().toMSecsSinceEpoch();
  return stamp;
}
}  // namespace

void PluginContainer::readPluginGames()
{
  m_PluginGames = {};
  for (bool fallback : {false, true}) {
    QFile file(pluginGamesPath(fallback));
    if (file.open(QIODevice::ReadOnly)) {
      const QJsonDocument doc = QJsonDocument::fromJson(file.readAll());
      if (doc.isObject() && doc.object().value("format").toInt() == 1) {
        m_PluginGames = doc.object().value("files").toObject();
        return;
      }
    }
  }
}

bool PluginContainer::skippedForInstanceGame(const QString& filepath) const
{
  if (m_InstanceGame.isEmpty()) {
    return false;
  }
  const QString name  = QFileInfo(filepath).fileName();
  const QJsonObject e = m_PluginGames.value(name).toObject();
  const QJsonArray games = e.value("games").toArray();
  if (games.isEmpty()) {
    return false;  // unknown, or for every game
  }
  const QJsonObject stamp = fileStamp(filepath);
  if (e.value("size") != stamp.value("size") || e.value("modified") != stamp.value("modified")) {
    return false;  // changed since: load it and look again
  }
  QStringList names;
  for (const auto& g : games) {
    if (g.toString().compare(m_InstanceGame, Qt::CaseInsensitive) == 0) {
      return false;
    }
    names.append(g.toString());
  }
  log::debug("plugin \"{}\" not loaded: only for {}", name, names.join(", "));
  return true;
}

bool PluginContainer::registeredAsGameStub(const QString& filepath)
{
  if (m_InstanceGame.isEmpty()) {
    return false;
  }
  const QString name     = QFileInfo(filepath).fileName();
  const QJsonObject e    = m_PluginGames.value(name).toObject();
  const QJsonObject game = e.value("game").toObject();
  const QString gameName = game.value("gameName").toString();
  if (gameName.isEmpty() || gameName.compare(m_InstanceGame, Qt::CaseInsensitive) == 0) {
    return false;  // not known as a game plugin, or the instance's own
  }
  const QJsonObject stamp = fileStamp(filepath);
  if (e.value("size") != stamp.value("size") || e.value("modified") != stamp.value("modified")) {
    return false;  // changed since: load it and describe it again
  }
  auto stub = std::make_unique<GameStub>(game, filepath);
  if (registerPlugin(stub.get(), filepath, nullptr) == nullptr) {
    return false;
  }
  log::debug("game plugin \"{}\" for {} not loaded: its DLL loads on first use", name,
             gameName);
  m_GameStubs.push_back(std::move(stub));
  return true;
}

void PluginContainer::writePluginGames()
{
  // what each loaded file serves; a file that wasn't loaded keeps its entry
  // while it is still there
  std::map<QString, QSet<QString>> games;
  std::set<QString> everyGame;
  std::map<QString, QString> paths;
  std::map<QString, QString> masterFile;
  std::map<QString, QJsonObject> gameInfo;
  // game DLLs this container can't describe (no organizer: their init() didn't run)
  std::set<QString> undescribed;

  for (const auto& [plugin, requirements] : m_Requirements) {
    const QString path = filepath(plugin);
    if (path.isEmpty()) {
      continue;
    }
    const QString name = QFileInfo(path).fileName();
    QObject* object    = as_qobject(plugin);
    if (qobject_cast<GameStub*>(object) != nullptr) {
      continue;  // not loaded: its entry stays as it is
    }
    paths[name] = path;
    if (auto* game = qobject_cast<IPluginGame*>(object)) {
      everyGame.insert(name);
      // one game per DLL (a proxy's games are its own business); only once
      // its init() ran, which a container without an organizer doesn't do
      if (!pluginProxy(plugin) && m_Host != nullptr) {
        const QJsonObject description = GameStub::describe(game);
        if (!description.isEmpty() && !gameInfo.count(name)) {
          gameInfo[name] = description;
        } else {
          gameInfo[name] = QJsonObject();  // two games, or not one MO2 can stand in for
        }
      } else if (!pluginProxy(plugin)) {
        undescribed.insert(name);
      }
      continue;
    }
    if (qobject_cast<IPluginProxy*>(object)) {
      everyGame.insert(name);
      continue;
    }
    if (IPlugin* master = requirements.master(); master && master != plugin) {
      // a master's children go where it goes
      masterFile[name] = QFileInfo(filepath(master)).fileName();
      continue;
    }
    const auto reqs = plugin->requirements();
    bool forAll     = reqs.empty();
    for (const auto& r : reqs) {
      if (auto* game = dynamic_cast<const GameDependencyRequirement*>(r.get())) {
        for (const QString& g : game->gameNames()) {
          games[name].insert(g);
        }
      } else {
        forAll = true;
      }
    }
    if (forAll) {
      everyGame.insert(name);
    }
  }
  for (const auto& [child, master] : masterFile) {
    if (everyGame.count(master) || !games.count(master)) {
      everyGame.insert(child);
    } else {
      games[child].unite(games[master]);
    }
  }

  const QDir pluginsDir(
      QDir::cleanPath(applicationDirectory() + "/" + ToQString(AppConfig::pluginPath())));
  QJsonObject files;
  for (auto it = m_PluginGames.begin(); it != m_PluginGames.end(); ++it) {
    const QString relative = it.value().toObject().value("path").toString();
    if (!paths.count(it.key()) && !relative.isEmpty() &&
        QFileInfo::exists(pluginsDir.filePath(relative))) {
      files[it.key()] = it.value();
    }
  }
  for (const auto& [name, path] : paths) {
    QJsonObject entry = fileStamp(path);
    // where it is (installer_omod.dll is in its own folder)
    entry["path"] = pluginsDir.relativeFilePath(path);
    QJsonArray list;
    if (!everyGame.count(name) && games.count(name)) {
      QStringList sorted = games[name].values();
      sorted.sort(Qt::CaseInsensitive);
      for (const QString& g : sorted) {
        list.append(g);
      }
    }
    entry["games"] = list;
    if (gameInfo.count(name) && !gameInfo[name].isEmpty()) {
      entry["game"] = gameInfo[name];
    } else if (undescribed.count(name) && !gameInfo.count(name)) {
      // MO2 Revamped: the instance selector has no organizer, so its game plugins
      // say nothing about themselves; what an earlier start found stays while the
      // file is the same (dropped, every start through the selector loaded each
      // game's DLL)
      const QJsonObject old = m_PluginGames.value(name).toObject();
      if (old.contains("game") && old.value("size") == entry.value("size") &&
          old.value("modified") == entry.value("modified")) {
        entry["game"] = old.value("game");
      }
    }
    files[name] = entry;
  }
  if (files == m_PluginGames) {
    return;
  }
  m_PluginGames = files;

  QJsonObject root;
  root["format"] = 1;
  root["files"]  = files;
  const QByteArray data = QJsonDocument(root).toJson(QJsonDocument::Indented);
  for (bool fallback : {false, true}) {
    QSaveFile file(pluginGamesPath(fallback));
    if (file.open(QIODevice::WriteOnly) && file.write(data) == data.size() && file.commit()) {
      if (!fallback) {
        QFile::remove(pluginGamesPath(true));
      }
      return;
    }
  }
  log::debug("plugin-games.json could not be written");
}

std::vector<unsigned int> PluginContainer::activeProblems() const
{
  std::vector<unsigned int> problems;
  if (m_FailedPlugins.size()) {
    problems.push_back(PROBLEM_PLUGINSNOTLOADED);
  }
  return problems;
}

QString PluginContainer::shortDescription(unsigned int key) const
{
  switch (key) {
  case PROBLEM_PLUGINSNOTLOADED: {
    return tr("Some plugins could not be loaded");
  } break;
  default: {
    return tr("Description missing");
  } break;
  }
}

QString PluginContainer::fullDescription(unsigned int key) const
{
  switch (key) {
  case PROBLEM_PLUGINSNOTLOADED: {
    QString result =
        tr("The following plugins could not be loaded. The reason may be missing "
           "dependencies (i.e. python) or an outdated version:") +
        "<ul>";
    for (const QString& plugin : m_FailedPlugins) {
      result += "<li>" + plugin + "</li>";
    }
    result += "</ul>";
    return result;
  } break;
  default: {
    return tr("Description missing");
  } break;
  }
}

bool PluginContainer::hasGuidedFix(unsigned int) const
{
  return false;
}

void PluginContainer::startGuidedFix(unsigned int) const {}
