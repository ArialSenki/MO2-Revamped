// MO2 Revamped: the fake plugins, organizer and host of plugincontainer_test (not shipped): one
// small class for each kind of plugin the container knows (plain, tool, installer, mod page,
// preview, proxy, diagnose + file mapper, game), each with the few things a test sets (name,
// master, requirements, whether init() works) and counts of what the container did to it.
#pragma once

#include "pluginhost.h"

#include <iplugin.h>
#include <iplugindiagnose.h>
#include <ipluginfilemapper.h>
#include <iplugingame.h>
#include <iplugininstaller.h>
#include <ipluginmodpage.h>
#include <ipluginpreview.h>
#include <ipluginproxy.h>
#include <iplugintool.h>
#include <imoinfo.h>
#include <pluginrequirements.h>

#include <QIcon>
#include <QObject>
#include <QUrl>

#include <functional>
#include <map>

namespace ptest
{
// what every fake plugin keeps
struct Common
{
  QString name;
  QString master;
  bool initOk          = true;
  bool enabledByDefault = true;
  std::vector<std::shared_ptr<const MOBase::IPluginRequirement>> requirements;
  int inits                 = 0;
  MOBase::IOrganizer* given = nullptr;
  QWidget* parentWidget     = nullptr;
};

// a requirement a test decides: met or not
class Requirement : public MOBase::IPluginRequirement
{
public:
  bool met = true;
  explicit Requirement(bool m = true) : met(m) {}
  std::optional<Problem> check(MOBase::IOrganizer*) const override
  {
    return met ? std::optional<Problem>() : Problem(QStringLiteral("not met"));
  }
};

#define PTEST_IPLUGIN                                                                      \
  Common c;                                                                                \
  bool init(MOBase::IOrganizer* o) override                                                \
  {                                                                                        \
    ++c.inits;                                                                             \
    c.given = o;                                                                           \
    return c.initOk;                                                                       \
  }                                                                                        \
  QString name() const override { return c.name; }                                         \
  QString master() const override { return c.master; }                                     \
  QString author() const override { return QStringLiteral("test"); }                       \
  QString description() const override { return QStringLiteral("a fake plugin"); }         \
  MOBase::VersionInfo version() const override { return {}; }                              \
  QList<MOBase::PluginSetting> settings() const override { return {}; }                    \
  bool enabledByDefault() const override { return c.enabledByDefault; }                    \
  std::vector<std::shared_ptr<const MOBase::IPluginRequirement>> requirements()            \
      const override                                                                       \
  {                                                                                        \
    return c.requirements;                                                                 \
  }

#define PTEST_IPLUGIN_GAME                                                                      \
  Common c;                                                                                \
  bool init(MOBase::IOrganizer* o) override                                                \
  {                                                                                        \
    ++c.inits;                                                                             \
    c.given = o;                                                                           \
    return c.initOk;                                                                       \
  }                                                                                        \
  QString name() const override { return c.name; }                                         \
  QString master() const override { return c.master; }                                     \
  QString author() const override { return QStringLiteral("test"); }                       \
  QString description() const override { return QStringLiteral("a fake plugin"); }         \
  MOBase::VersionInfo version() const override { return {}; }                              \
  QList<MOBase::PluginSetting> settings() const override { return {}; }

class Plain : public QObject, public MOBase::IPlugin
{
  Q_OBJECT
  Q_INTERFACES(MOBase::IPlugin)
public:
  PTEST_IPLUGIN
};

class Tool : public MOBase::IPluginTool
{
  Q_OBJECT
  Q_INTERFACES(MOBase::IPlugin MOBase::IPluginTool)
public:
  PTEST_IPLUGIN
  QString displayName() const override { return c.name; }
  QString tooltip() const override { return {}; }
  QIcon icon() const override { return {}; }
  void display() const override {}
  void setParentWidget(QWidget* w) override { c.parentWidget = w; }
};

class Installer : public QObject, public MOBase::IPluginInstaller
{
  Q_OBJECT
  Q_INTERFACES(MOBase::IPlugin MOBase::IPluginInstaller)
public:
  PTEST_IPLUGIN
  unsigned int priority() const override { return 1; }
  bool isManualInstaller() const override { return false; }
  bool isArchiveSupported(std::shared_ptr<const MOBase::IFileTree>) const override
  {
    return false;
  }
  void setParentWidget(QWidget* w) override { c.parentWidget = w; }
};

class ModPage : public MOBase::IPluginModPage
{
  Q_OBJECT
  Q_INTERFACES(MOBase::IPlugin MOBase::IPluginModPage)
public:
  PTEST_IPLUGIN
  QString displayName() const override { return c.name; }
  QIcon icon() const override { return {}; }
  QUrl pageURL() const override { return {}; }
  bool useIntegratedBrowser() const override { return false; }
  bool handlesDownload(const QUrl&, const QUrl&, MOBase::ModRepositoryFileInfo&) const override
  {
    return false;
  }
  void setParentWidget(QWidget* w) override { c.parentWidget = w; }
};

class Preview : public MOBase::IPluginPreview
{
  Q_OBJECT
  Q_INTERFACES(MOBase::IPlugin MOBase::IPluginPreview)
public:
  PTEST_IPLUGIN
  std::set<QString> supportedExtensions() const override { return {"txt"}; }
  QWidget* genFilePreview(const QString&, const QSize&) const override { return nullptr; }
};

// the files this proxy finds, and the plugins it makes of them
class Proxy : public QObject, public MOBase::IPluginProxy
{
  Q_OBJECT
  Q_INTERFACES(MOBase::IPlugin MOBase::IPluginProxy)
public:
  PTEST_IPLUGIN
  QStringList files;
  std::map<QString, std::function<QList<QObject*>()>> makers;
  QStringList unloaded;
  QStringList pluginList(const QDir&) const override { return files; }
  QList<QObject*> load(const QString& identifier) override
  {
    auto it = makers.find(identifier);
    if (it == makers.end()) {
      return {};
    }
    return it->second();
  }
  void unload(const QString& identifier) override { unloaded << identifier; }
};

// a diagnosis and a file mapper that are plugins by themselves
class DiagnosePlugin : public QObject,
                       public MOBase::IPlugin,
                       public MOBase::IPluginDiagnose,
                       public MOBase::IPluginFileMapper
{
  Q_OBJECT
  Q_INTERFACES(MOBase::IPlugin MOBase::IPluginDiagnose MOBase::IPluginFileMapper)
public:
  PTEST_IPLUGIN
  std::vector<unsigned int> activeProblems() const override { return {}; }
  QString shortDescription(unsigned int) const override { return {}; }
  QString fullDescription(unsigned int) const override { return {}; }
  bool hasGuidedFix(unsigned int) const override { return false; }
  void startGuidedFix(unsigned int) const override {}
  MappingType mappings() const override { return {}; }
  // tells the container the problems changed
  void changed() { invalidate(); }
};

class Game : public MOBase::IPluginGame
{
  Q_OBJECT
  Q_INTERFACES(MOBase::IPlugin MOBase::IPluginGame)
public:
  PTEST_IPLUGIN_GAME
  QStringList variants;
  int detected = 0;
  QString gameName() const override { return c.name; }
  QStringList gameVariants() const override { return variants; }
  void detectGame() override { ++detected; }
  void initializeProfile(const QDir&, ProfileSettings) const override {}
  std::vector<std::shared_ptr<const MOBase::ISaveGame>> listSaves(QDir) const override
  {
    return {};
  }
  bool isInstalled() const override { return false; }
  QIcon gameIcon() const override { return {}; }
  QDir gameDirectory() const override { return {}; }
  QDir dataDirectory() const override { return {}; }
  void setGamePath(const QString&) override {}
  QDir documentsDirectory() const override { return {}; }
  QDir savesDirectory() const override { return {}; }
  QList<MOBase::ExecutableForcedLoadSetting> executableForcedLoads() const override
  {
    return {};
  }
  void setGameVariant(const QString&) override {}
  QString binaryName() const override { return {}; }
  QString gameShortName() const override { return c.name; }
  int nexusGameID() const override { return 0; }
  bool looksValid(QDir const&) const override { return false; }
  QString gameVersion() const override { return {}; }
  QString getLauncherName() const override { return {}; }
};

// ---- the organizer a plugin is given

class Organizer : public MOBase::IOrganizer
{
public:
  std::function<bool(const QString&)> enabled = [](const QString&) { return true; };
  const MOBase::IPluginGame* game             = nullptr;

  MOBase::IModRepositoryBridge* createNexusBridge() const override { return nullptr; }
  QString profileName() const override { return {}; }
  QString profilePath() const override { return {}; }
  QString downloadsPath() const override { return {}; }
  QString overwritePath() const override { return {}; }
  QString basePath() const override { return {}; }
  QString modsPath() const override { return {}; }
  MOBase::VersionInfo appVersion() const override { return {}; }
  MOBase::IModInterface* createMod(MOBase::GuessedValue<QString>&) override { return nullptr; }
  MOBase::IPluginGame* getGame(const QString&) const override { return nullptr; }
  void modDataChanged(MOBase::IModInterface*) override {}
  bool isPluginEnabled(MOBase::IPlugin*) const override { return true; }
  bool isPluginEnabled(QString const& name) const override { return enabled(name); }
  QVariant pluginSetting(const QString&, const QString&) const override { return {}; }
  void setPluginSetting(const QString&, const QString&, const QVariant&) override {}
  QVariant persistent(const QString&, const QString&, const QVariant& def) const override
  {
    return def;
  }
  void setPersistent(const QString&, const QString&, const QVariant&, bool) override {}
  QString pluginDataPath() const override { return {}; }
  MOBase::IModInterface* installMod(const QString&, const QString&) override { return nullptr; }
  QString resolvePath(const QString&) const override { return {}; }
  QStringList listDirectories(const QString&) const override { return {}; }
  QStringList findFiles(const QString&, const std::function<bool(const QString&)>&) const override
  {
    return {};
  }
  QStringList findFiles(const QString&, const QStringList&) const override { return {}; }
  QStringList getFileOrigins(const QString&) const override { return {}; }
  QList<FileInfo> findFileInfos(const QString&,
                                const std::function<bool(const FileInfo&)>&) const override
  {
    return {};
  }
  std::shared_ptr<const MOBase::IFileTree> virtualFileTree() const override { return {}; }
  MOBase::IDownloadManager* downloadManager() const override { return nullptr; }
  MOBase::IPluginList* pluginList() const override { return nullptr; }
  MOBase::IModList* modList() const override { return nullptr; }
  MOBase::IProfile* profile() const override { return nullptr; }
  MOBase::IGameFeatures* gameFeatures() const override { return nullptr; }
  HANDLE startApplication(const QString&, const QStringList&, const QString&, const QString&,
                          const QString&, bool) override
  {
    return INVALID_HANDLE_VALUE;
  }
  bool waitForApplication(HANDLE, bool, LPDWORD) const override { return false; }
  void refresh(bool) override {}
  MOBase::IPluginGame const* managedGame() const override { return game; }
  bool onAboutToRun(const std::function<bool(const QString&)>&) override { return false; }
  bool onAboutToRun(
      const std::function<bool(const QString&, const QDir&, const QString&)>&) override
  {
    return false;
  }
  bool onFinishedRun(const std::function<void(const QString&, unsigned int)>&) override
  {
    return false;
  }
  bool onUserInterfaceInitialized(std::function<void(QMainWindow*)> const&) override
  {
    return false;
  }
  bool onNextRefresh(std::function<void()> const&, bool) override { return false; }
  bool onProfileCreated(std::function<void(MOBase::IProfile*)> const&) override { return false; }
  bool onProfileRenamed(
      std::function<void(MOBase::IProfile*, QString const&, QString const&)> const&) override
  {
    return false;
  }
  bool onProfileRemoved(std::function<void(QString const&)> const&) override { return false; }
  bool onProfileChanged(std::function<void(MOBase::IProfile*, MOBase::IProfile*)> const&) override
  {
    return false;
  }
  bool onPluginSettingChanged(std::function<void(QString const&, const QString&, const QVariant&,
                                                 const QVariant&)> const&) override
  {
    return false;
  }
  bool onPluginEnabled(std::function<void(const MOBase::IPlugin*)> const&) override { return false; }
  bool onPluginEnabled(const QString&, std::function<void()> const&) override { return false; }
  bool onPluginDisabled(std::function<void(const MOBase::IPlugin*)> const&) override { return false; }
  bool onPluginDisabled(const QString&, std::function<void()> const&) override { return false; }
};

// ---- the host

class Host : public IPluginHost
{
public:
  // what the container did
  int created = 0, started = 0, stopped = 0, cleared = 0, connected = 0;
  QMainWindow* lastWindow = nullptr;
  std::vector<MOBase::IPlugin*> registered, unregistered;
  QStringList blacklisted;
  int managers = 0;
  std::map<QString, QVariant> values;
  QStringList setKeys;
  std::function<void()> managedGameChanged;

  // what the test says
  const MOBase::IPluginGame* game = nullptr;
  std::function<bool(const QString&)> enabled = [](const QString&) { return true; };
  ptest::DiagnosePlugin* diagnosis = nullptr;
  bool organizerNull               = false;

  ~Host() override { delete diagnosis; }

  MOBase::IOrganizer* createOrganizer(PluginContainer*, MOBase::IPlugin*) override
  {
    ++created;
    if (organizerNull) {
      return nullptr;
    }
    auto* o    = new Organizer;
    o->enabled = enabled;
    o->game    = game;
    return o;
  }
  void startPlugin(MOBase::IOrganizer*, QMainWindow* w) override
  {
    ++started;
    lastWindow = w;
  }
  void stopPlugin(MOBase::IOrganizer*) override { ++stopped; }
  void registerPluginSettings(MOBase::IPlugin* p) override { registered.push_back(p); }
  void unregisterPluginSettings(MOBase::IPlugin* p) override { unregistered.push_back(p); }
  void clearPluginSettings() override { ++cleared; }
  void blacklistPlugin(const QString& f) override { blacklisted << f; }
  bool isBlacklisted(const QString& f) const override { return blacklisted.contains(f); }
  void giveInstallationManager(MOBase::IPluginInstaller*) override { ++managers; }
  const MOBase::IPluginGame* managedGame() const override { return game; }
  QVariant persistent(const QString& plugin, const QString& key, const QVariant& def) const override
  {
    const auto it = values.find(plugin + "/" + key);
    return it == values.end() ? def : it->second;
  }
  void setPersistent(const QString& plugin, const QString& key, const QVariant& v) override
  {
    values[plugin + "/" + key] = v;
    setKeys << plugin + "/" + key;
  }
  MOBase::IPluginDiagnose* diagnose() override { return diagnosis; }
  void connectPlugins(PluginContainer*) override { ++connected; }
  void onManagedGameChanged(QObject*, std::function<void()> f) override { managedGameChanged = f; }
};
}  // namespace ptest
