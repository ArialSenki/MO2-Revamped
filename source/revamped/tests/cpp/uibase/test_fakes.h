// MO2 Revamped: stand-ins for uibase's plugin interfaces (not shipped), generated from the
// pure virtual functions of imoinfo.h, iplugin.h, iplugingame.h and iplugindiagnose.h; each
// returns an empty value except the few the tests steer.
#pragma once

#include <iplugin.h>
#include <iplugindiagnose.h>
#include <iplugingame.h>
#include <imoinfo.h>
#include <pluginrequirements.h>

#include <QSet>

namespace uitest
{
using namespace MOBase;

// a plugin that overrides only what is pure
class FakePlugin : public IPlugin
{
public:
  bool init(IOrganizer*) override { return true; }
  QString name() const override { return "plugin name"; }
  QString author() const override { return {}; }
  QString description() const override { return {}; }
  VersionInfo version() const override { return {}; }
  QList<PluginSetting> settings() const override { return {}; }
};

class FakeGame : public IPluginGame
{
public:
  QString m_name;
  explicit FakeGame(QString name = {}) : m_name(std::move(name)) {}
  QString gameName() const override { return m_name; }

  bool init(IOrganizer* organizer) override { return {}; }
  QString name() const override { return {}; }
  QString author() const override { return {}; }
  QString description() const override { return {}; }
  VersionInfo version() const override { return {}; }
  QList<PluginSetting> settings() const override { return {}; }
  void detectGame() override {}
  void initializeProfile(const QDir& directory, ProfileSettings settings) const override {}
  std::vector<std::shared_ptr<const ISaveGame>> listSaves(QDir folder) const override { return {}; }
  bool isInstalled() const override { return {}; }
  QIcon gameIcon() const override { return {}; }
  QDir gameDirectory() const override { return {}; }
  QDir dataDirectory() const override { return {}; }
  void setGamePath(const QString& path) override {}
  QDir documentsDirectory() const override { return {}; }
  QDir savesDirectory() const override { return {}; }
  QList<ExecutableForcedLoadSetting> executableForcedLoads() const override { return {}; }
  void setGameVariant(const QString& variant) override {}
  QString binaryName() const override { return {}; }
  QString gameShortName() const override { return {}; }
  int nexusGameID() const override { return {}; }
  bool looksValid(QDir const&) const override { return {}; }
  QString gameVersion() const override { return {}; }
  QString getLauncherName() const override { return {}; }
};

class FakeOrganizer : public IOrganizer
{
public:
  QSet<QString> enabled;
  const IPluginGame* game = nullptr;
  bool isPluginEnabled(QString const& pluginName) const override
  {
    return enabled.contains(pluginName);
  }
  MOBase::IPluginGame const* managedGame() const override { return game; }

  IModRepositoryBridge* createNexusBridge() const override { return {}; }
  QString profileName() const override { return {}; }
  QString profilePath() const override { return {}; }
  QString downloadsPath() const override { return {}; }
  QString overwritePath() const override { return {}; }
  QString basePath() const override { return {}; }
  QString modsPath() const override { return {}; }
  VersionInfo appVersion() const override { return {}; }
  IModInterface* createMod(GuessedValue<QString>& name) override { return {}; }
  IPluginGame* getGame(const QString& gameName) const override { return {}; }
  void modDataChanged(IModInterface* mod) override {}
  bool isPluginEnabled(IPlugin* plugin) const override { return {}; }
  QVariant pluginSetting(const QString& pluginName, const QString& key) const override { return {}; }
  void setPluginSetting(const QString& pluginName, const QString& key, const QVariant& value) override {}
  QVariant persistent(const QString& pluginName, const QString& key, const QVariant& def) const override { return {}; }
  void setPersistent(const QString& pluginName, const QString& key, const QVariant& value, bool sync) override {}
  QString pluginDataPath() const override { return {}; }
  IModInterface* installMod(const QString& fileName, const QString& nameSuggestion) override { return {}; }
  QString resolvePath(const QString& fileName) const override { return {}; }
  QStringList listDirectories(const QString& directoryName) const override { return {}; }
  QStringList findFiles(const QString& path, const std::function<bool(const QString&)>& filter) const override { return {}; }
  QStringList findFiles(const QString& path, const QStringList& filters) const override { return {}; }
  QStringList getFileOrigins(const QString& fileName) const override { return {}; }
  QList<FileInfo> findFileInfos(const QString& path, const std::function<bool(const FileInfo&)>& filter) const override { return {}; }
  std::shared_ptr<const MOBase::IFileTree> virtualFileTree() const override { return {}; }
  IDownloadManager* downloadManager() const override { return {}; }
  IPluginList* pluginList() const override { return {}; }
  IModList* modList() const override { return {}; }
  IProfile* profile() const override { return {}; }
  IGameFeatures* gameFeatures() const override { return {}; }
  HANDLE startApplication(const QString& executable, const QStringList& args, const QString& cwd, const QString& profile, const QString& forcedCustomOverwrite, bool ignoreCustomOverwrite) override { return {}; }
  bool waitForApplication(HANDLE handle, bool refresh, LPDWORD exitCode) const override { return {}; }
  void refresh(bool saveChanges) override {}
  bool onAboutToRun(const std::function<bool(const QString&)>& func) override { return {}; }
  bool onAboutToRun( const std::function<bool(const QString&, const QDir&, const QString&)>& func) override { return {}; }
  bool onFinishedRun(const std::function<void(const QString&, unsigned int)>& func) override { return {}; }
  bool onUserInterfaceInitialized(std::function<void(QMainWindow*)> const& func) override { return {}; }
  bool onNextRefresh(std::function<void()> const& func, bool immediateIfPossible) override { return {}; }
  bool onProfileCreated(std::function<void(IProfile*)> const& func) override { return {}; }
  bool onProfileRenamed( std::function<void(IProfile*, QString const&, QString const&)> const& func) override { return {}; }
  bool onProfileRemoved(std::function<void(QString const&)> const& func) override { return {}; }
  bool onProfileChanged(std::function<void(IProfile*, IProfile*)> const& func) override { return {}; }
  bool onPluginSettingChanged( std::function<void(QString const&, const QString& key, const QVariant&, const QVariant&)> const& func) override { return {}; }
  bool onPluginEnabled(std::function<void(const IPlugin*)> const& func) override { return {}; }
  bool onPluginEnabled(const QString& pluginName, std::function<void()> const& func) override { return {}; }
  bool onPluginDisabled(std::function<void(const IPlugin*)> const& func) override { return {}; }
  bool onPluginDisabled(const QString& pluginName, std::function<void()> const& func) override { return {}; }
};

class FakeDiagnose : public IPluginDiagnose
{
public:
  std::vector<unsigned int> problems;
  std::vector<unsigned int> activeProblems() const override { return problems; }
  QString shortDescription(unsigned int key) const override
  {
    return QString("short %1").arg(key);
  }
  QString fullDescription(unsigned int key) const override
  {
    return QString("full %1").arg(key);
  }
  bool hasGuidedFix(unsigned int) const override { return false; }
  void startGuidedFix(unsigned int) const override {}
};
}  // namespace uitest

