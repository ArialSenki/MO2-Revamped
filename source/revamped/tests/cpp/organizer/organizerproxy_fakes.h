// MO2 Revamped: stand-ins for what organizerproxy.cpp and its child proxies forward to (not
// shipped): OrganizerCore, the download manager, the mod and plugin lists, the plugin
// container, the process runner and the Nexus bridge. coverage.ps1 force-includes this into
// every translation unit of organizerproxy_test (moc runs on it: the plugin container has the
// signals the game features listen to), and the include guards below keep the real headers
// out. Every call is written to proxy_test::calls with its arguments.
#pragma once

#define ORGANIZERCORE_H
#define DOWNLOADMANAGER_H
#define MODLIST_H
#define PLUGINLIST_H
#define PLUGINCONTAINER_H
#define SETTINGS_H
#define NEXUSINTERFACE_H

#include <guessedvalue.h>
#include <idownloadmanager.h>
#include <iinstallationmanager.h>
#include <imodinterface.h>
#include <imodlist.h>
#include <imodrepositorybridge.h>
#include <imoinfo.h>
#include <iplugin.h>
#include <iplugindiagnose.h>
#include <iplugingame.h>
#include <iplugininstaller.h>
#include <ipluginlist.h>
#include <ipluginpreview.h>
#include <iprofile.h>
#include <versioninfo.h>

#include <QDir>
#include <QFileInfo>
#include <QMainWindow>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariant>

#include <boost/signals2.hpp>

#include <functional>
#include <map>
#include <memory>
#include <set>
#include <vector>

class OrganizerCore;
class GameFeatures;

namespace proxy_test
{
inline QStringList calls;
inline void note(const QString& what)
{
  calls << what;
}
inline QStringList take()
{
  QStringList result = calls;
  calls.clear();
  return result;
}

// an address that stands for an object the proxy only passes on
template <class T>
T* token(quintptr n)
{
  return reinterpret_cast<T*>(n * 16);
}
}  // namespace proxy_test

// ---- the process runner

class UILocker
{
public:
  enum Reasons
  {
    NoReason = 0,
    LockUI,
    OutputRequired
  };
};

// what a runner's stolen handle is taken out of
struct FakeStolenHandle
{
  HANDLE handle;
  HANDLE release() const { return handle; }
};

class ProcessRunner
{
public:
  enum Results
  {
    Running = 1,
    Completed,
    Error,
    Cancelled,
    ForceUnlocked
  };

  enum WaitFlag
  {
    NoFlags        = 0x00,
    TriggerRefresh = 0x01,
    ForceWait      = 0x02,
    WaitForRefresh = 0x04
  };
  using WaitFlags = QFlags<WaitFlag>;

  // what the test decides
  static inline Results result  = Completed;
  static inline DWORD code      = 0;
  static inline HANDLE launched = nullptr;

  ProcessRunner& setFromFileOrExecutable(const QString& executable,
                                         const QStringList& args, const QString& cwd,
                                         const QString& profile, const QString& overwrite,
                                         bool ignoreOverwrite)
  {
    proxy_test::note(QString("runner.set %1 [%2] %3 %4 %5 %6")
                         .arg(executable, args.join("|"), cwd, profile, overwrite)
                         .arg(ignoreOverwrite));
    return *this;
  }

  Results run()
  {
    proxy_test::note("runner.run");
    return result;
  }

  FakeStolenHandle stealProcessHandle() { return {launched}; }

  ProcessRunner& setWaitForCompletion(WaitFlags flags, UILocker::Reasons reason)
  {
    proxy_test::note(
        QString("runner.wait %1 %2").arg(flags.toInt()).arg(static_cast<int>(reason)));
    return *this;
  }

  Results attachToProcess(HANDLE h)
  {
    proxy_test::note(
        QString("runner.attach %1").arg(reinterpret_cast<quintptr>(h)));
    return result;
  }

  DWORD exitCode() const { return code; }
};
Q_DECLARE_OPERATORS_FOR_FLAGS(ProcessRunner::WaitFlags)

// ---- the Nexus bridge

class PluginContainer;

class NexusBridge : public MOBase::IModRepositoryBridge
{
public:
  NexusBridge(PluginContainer* container, const QString& subModule)
      : container(container), subModule(subModule)
  {}

  void requestDescription(QString, int, QVariant) override {}
  void requestFiles(QString, int, QVariant) override {}
  void requestFileInfo(QString, int, int, QVariant) override {}
  void requestDownloadURL(QString, int, int, QVariant) override {}
  void requestToggleEndorsement(QString, int, QString, bool, QVariant) override {}

  PluginContainer* container;
  QString subModule;
};

// ---- the download manager

class DownloadManager
{
public:
  using SignalDownloadCallback = boost::signals2::signal<void(int)>;

  SignalDownloadCallback complete, paused, failed, removed;

  boost::signals2::connection onDownloadComplete(const std::function<void(int)>& f)
  {
    return complete.connect(f);
  }
  boost::signals2::connection onDownloadPaused(const std::function<void(int)>& f)
  {
    return paused.connect(f);
  }
  boost::signals2::connection onDownloadFailed(const std::function<void(int)>& f)
  {
    return failed.connect(f);
  }
  boost::signals2::connection onDownloadRemoved(const std::function<void(int)>& f)
  {
    return removed.connect(f);
  }

  int startDownloadURLs(const QStringList& urls)
  {
    proxy_test::note("dm.urls " + urls.join(" "));
    return 41;
  }
  int startDownloadNexusFile(int modID, int fileID)
  {
    proxy_test::note(QString("dm.nexus %1 %2").arg(modID).arg(fileID));
    return 42;
  }
  QString downloadPath(int id) { return QString("path of %1").arg(id); }
};

// ---- the mod list

class ModList
{
public:
  using ModStates             = MOBase::IModList::ModStates;
  using SignalModInstalled    = boost::signals2::signal<void(MOBase::IModInterface*)>;
  using SignalModRemoved      = boost::signals2::signal<void(QString const&)>;
  using SignalModStateChanged =
      boost::signals2::signal<void(const std::map<QString, ModStates>&)>;
  using SignalModMoved = boost::signals2::signal<void(const QString&, int, int)>;

  SignalModInstalled installed;
  SignalModRemoved removed;
  SignalModStateChanged stateChanged;
  SignalModMoved moved;

  boost::signals2::connection onModInstalled(const SignalModInstalled::slot_type& f)
  {
    return installed.connect(f);
  }
  boost::signals2::connection onModRemoved(const SignalModRemoved::slot_type& f)
  {
    return removed.connect(f);
  }
  boost::signals2::connection
  onModStateChanged(const SignalModStateChanged::slot_type& f)
  {
    return stateChanged.connect(f);
  }
  boost::signals2::connection onModMoved(const SignalModMoved::slot_type& f)
  {
    return moved.connect(f);
  }

  QString displayName(const QString& n) const { return "display " + n; }
  QStringList allMods() const { return {"a", "b"}; }
  QStringList allModsByProfilePriority(MOBase::IProfile* profile) const
  {
    return {QString::number(reinterpret_cast<quintptr>(profile))};
  }
  MOBase::IModInterface* getMod(const QString& name) const
  {
    proxy_test::note("ml.get " + name);
    return proxy_test::token<MOBase::IModInterface>(1);
  }
  bool removeMod(MOBase::IModInterface* mod)
  {
    proxy_test::note(QString("ml.remove %1").arg(reinterpret_cast<quintptr>(mod)));
    return true;
  }
  MOBase::IModInterface* renameMod(MOBase::IModInterface* mod, const QString& name)
  {
    proxy_test::note(
        QString("ml.rename %1 %2").arg(reinterpret_cast<quintptr>(mod)).arg(name));
    return proxy_test::token<MOBase::IModInterface>(2);
  }
  ModStates state(const QString& name) const
  {
    proxy_test::note("ml.state " + name);
    return MOBase::IModList::STATE_ACTIVE;
  }
  bool setActive(const QString& name, bool active)
  {
    proxy_test::note(QString("ml.active %1 %2").arg(name).arg(active));
    return true;
  }
  int setActive(const QStringList& names, bool active)
  {
    proxy_test::note(QString("ml.actives %1 %2").arg(names.join(",")).arg(active));
    return static_cast<int>(names.size());
  }
  int priority(const QString& name) const
  {
    proxy_test::note("ml.priority " + name);
    return 7;
  }
  bool setPriority(const QString& name, int p)
  {
    proxy_test::note(QString("ml.setPriority %1 %2").arg(name).arg(p));
    return true;
  }
};

// ---- the plugin list

class PluginList
{
public:
  using PluginStates    = MOBase::IPluginList::PluginStates;
  using SignalRefreshed = boost::signals2::signal<void()>;
  using SignalPluginMoved =
      boost::signals2::signal<void(const QString&, int, int)>;
  using SignalPluginStateChanged =
      boost::signals2::signal<void(const std::map<QString, PluginStates>&)>;

  SignalRefreshed refreshed;
  SignalPluginMoved moved;
  SignalPluginStateChanged stateChanged;

  boost::signals2::connection onRefreshed(const std::function<void()>& f)
  {
    return refreshed.connect(f);
  }
  boost::signals2::connection onPluginMoved(const SignalPluginMoved::slot_type& f)
  {
    return moved.connect(f);
  }
  boost::signals2::connection
  onPluginStateChanged(const SignalPluginStateChanged::slot_type& f)
  {
    return stateChanged.connect(f);
  }

  QStringList pluginNames() const { return {"x.esp", "y.esm"}; }
  PluginStates state(const QString& n) const
  {
    proxy_test::note("pl.state " + n);
    return MOBase::IPluginList::STATE_INACTIVE;
  }
  void setState(const QString& n, PluginStates s)
  {
    proxy_test::note(QString("pl.setState %1 %2").arg(n).arg(static_cast<int>(s)));
  }
  int priority(const QString& n) const
  {
    proxy_test::note("pl.priority " + n);
    return 3;
  }
  bool setPriority(const QString& n, int p)
  {
    proxy_test::note(QString("pl.setPriority %1 %2").arg(n).arg(p));
    return true;
  }
  int loadOrder(const QString& n) const
  {
    proxy_test::note("pl.loadOrder " + n);
    return 5;
  }
  void setLoadOrder(const QStringList& list)
  {
    proxy_test::note("pl.setLoadOrder " + list.join(","));
  }
  QStringList masters(const QString& n) const { return {"master of " + n}; }
  QString origin(const QString& n) const { return "origin of " + n; }
  bool hasMasterExtension(const QString& n) const { return flag("mext", n); }
  bool hasLightExtension(const QString& n) const { return flag("lext", n); }
  bool isMasterFlagged(const QString& n) const { return flag("master", n); }
  bool isMediumFlagged(const QString& n) const { return flag("medium", n); }
  bool isLightFlagged(const QString& n) const { return flag("light", n); }
  bool hasNoRecords(const QString& n) const { return flag("empty", n); }

private:
  // true for the plugin named after the question
  static bool flag(const char* question, const QString& n)
  {
    proxy_test::note(QString("pl.%1 %2").arg(question, n));
    return n == QLatin1String(question);
  }
};

// ---- the plugin settings OrganizerPluginHost passes on to

class Settings
{
public:
  struct Plugins
  {
    QString blacklistedName;
    void registerPlugin(MOBase::IPlugin* p)
    {
      proxy_test::note("settings.register " + p->name());
    }
    void unregisterPlugin(MOBase::IPlugin* p)
    {
      proxy_test::note("settings.unregister " + p->name());
    }
    void clearPlugins() { proxy_test::note("settings.clear"); }
    void addBlacklist(const QString& file)
    {
      proxy_test::note("settings.blacklist " + file);
      blacklistedName = file;
    }
    bool blacklisted(const QString& file) const { return file == blacklistedName; }
  };

  Plugins m_plugins;
  Plugins& plugins() { return m_plugins; }
};

// ---- the plugin container

class OrganizerPluginHost;
class IPluginHost;

class PluginContainer : public QObject
{
  Q_OBJECT

public:
  PluginContainer() = default;
  // organizerpluginhost.cpp's: the container of a program with a core
  explicit PluginContainer(OrganizerCore* organizer);
  // the one it makes (the host is kept; the test deletes it)
  explicit PluginContainer(std::unique_ptr<OrganizerPluginHost> host);
  IPluginHost* host = nullptr;

  // the plugins (by pointer or name) that are turned off
  std::set<const MOBase::IPlugin*> disabled;
  QStringList disabledNames;
  const MOBase::IPluginGame* game = nullptr;
  std::vector<MOBase::IPluginPreview*> previews;
  GameFeatures* features = nullptr;

  // what PluginContainer (through OrganizerPluginHost) does to start and stop a plugin's
  // organizer (defined in the test)
  static void start(class OrganizerProxy* proxy);
  static void stop(class OrganizerProxy* proxy);

  bool isEnabled(MOBase::IPlugin* plugin) const { return !disabled.count(plugin); }
  bool isEnabled(const QString& name) const { return !disabledNames.contains(name); }
  const MOBase::IPluginGame* managedGame() const { return game; }
  GameFeatures& gameFeatures() const { return *features; }

  template <class T>
  const std::vector<T*>& plugins() const
  {
    return previews;
  }

signals:
  void pluginEnabled(MOBase::IPlugin*);
  void pluginDisabled(MOBase::IPlugin*);
  void pluginRegistered(MOBase::IPlugin*);
  void pluginUnregistered(MOBase::IPlugin*);
};

// ---- the core

// the file tree the proxy reads out of the core
struct FakeMemoizedTree
{
  std::shared_ptr<const MOBase::IFileTree> tree;
  std::shared_ptr<const MOBase::IFileTree> value() const { return tree; }
};

class OrganizerCore : public QObject, public MOBase::IPluginDiagnose
{
  Q_OBJECT

signals:
  void managedGameChanged(const MOBase::IPluginGame* game);

public:
  Settings m_settings;
  PluginContainer* connected = nullptr;

  Settings& settings() { return m_settings; }
  MOBase::IInstallationManager* installationManager() const
  {
    return proxy_test::token<MOBase::IInstallationManager>(8);
  }
  void connectPlugins(PluginContainer* container) { connected = container; }

  // IPluginDiagnose
  std::vector<unsigned int> activeProblems() const override { return {}; }
  QString shortDescription(unsigned int) const override { return {}; }
  QString fullDescription(unsigned int) const override { return {}; }
  bool hasGuidedFix(unsigned int) const override { return false; }
  void startGuidedFix(unsigned int) const override {}

  // as OrganizerCore's: the callbacks stop at the first one that says no
  struct SignalCombinerAnd
  {
    using result_type = bool;

    template <typename InputIterator>
    bool operator()(InputIterator first, InputIterator last) const
    {
      while (first != last) {
        if (!(*first)) {
          return false;
        }
        ++first;
      }
      return true;
    }
  };

  using SignalAboutToRunApplication =
      boost::signals2::signal<bool(const QString&, const QDir&, const QString&),
                              SignalCombinerAnd>;
  using SignalFinishedRunApplication =
      boost::signals2::signal<void(const QString&, unsigned int)>;
  using SignalUserInterfaceInitialized = boost::signals2::signal<void(QMainWindow*)>;
  using SignalProfileCreated = boost::signals2::signal<void(MOBase::IProfile*)>;
  using SignalProfileRenamed =
      boost::signals2::signal<void(MOBase::IProfile*, QString const&, QString const&)>;
  using SignalProfileRemoved = boost::signals2::signal<void(QString const&)>;
  using SignalProfileChanged =
      boost::signals2::signal<void(MOBase::IProfile*, MOBase::IProfile*)>;
  using SignalPluginSettingChanged = boost::signals2::signal<void(
      QString const&, const QString& key, const QVariant&, const QVariant&)>;
  using SignalPluginEnabled = boost::signals2::signal<void(const MOBase::IPlugin*)>;

  enum class RefreshCallbackMode : int
  {
    RUN_NOW_IF_POSSIBLE    = 0,
    FORCE_WAIT_FOR_REFRESH = 1
  };

  enum class RefreshCallbackGroup : int
  {
    CORE     = 0,
    INTERNAL = 1,
    EXTERNAL = 2
  };

  SignalAboutToRunApplication aboutToRun;
  SignalFinishedRunApplication finishedRun;
  SignalUserInterfaceInitialized uiInitialized;
  SignalProfileCreated profileCreatedSignal;
  SignalProfileRenamed profileRenamed;
  SignalProfileRemoved profileRemoved;
  SignalProfileChanged profileChanged;
  SignalPluginSettingChanged settingChanged;
  SignalPluginEnabled enabled, disabled;
  boost::signals2::signal<void()> refreshed;

  DownloadManager downloads;
  ModList mods;
  PluginList pluginsList;
  FakeMemoizedTree m_VirtualFileTree;
  QStringList files;

  DownloadManager* downloadManager() { return &downloads; }
  ModList* modList() { return &mods; }
  PluginList* pluginList() { return &pluginsList; }

  boost::signals2::connection
  onAboutToRun(const SignalAboutToRunApplication::slot_type& f)
  {
    return aboutToRun.connect(f);
  }
  boost::signals2::connection
  onFinishedRun(const SignalFinishedRunApplication::slot_type& f)
  {
    return finishedRun.connect(f);
  }
  boost::signals2::connection
  onUserInterfaceInitialized(const SignalUserInterfaceInitialized::slot_type& f)
  {
    return uiInitialized.connect(f);
  }
  boost::signals2::connection
  onProfileCreated(const SignalProfileCreated::slot_type& f)
  {
    return profileCreatedSignal.connect(f);
  }
  boost::signals2::connection
  onProfileRenamed(const SignalProfileRenamed::slot_type& f)
  {
    return profileRenamed.connect(f);
  }
  boost::signals2::connection
  onProfileRemoved(const SignalProfileRemoved::slot_type& f)
  {
    return profileRemoved.connect(f);
  }
  boost::signals2::connection
  onProfileChanged(const SignalProfileChanged::slot_type& f)
  {
    return profileChanged.connect(f);
  }
  boost::signals2::connection
  onPluginSettingChanged(const SignalPluginSettingChanged::slot_type& f)
  {
    return settingChanged.connect(f);
  }
  boost::signals2::connection onPluginEnabled(const SignalPluginEnabled::slot_type& f)
  {
    return enabled.connect(f);
  }
  boost::signals2::connection onPluginDisabled(const SignalPluginEnabled::slot_type& f)
  {
    return disabled.connect(f);
  }
  boost::signals2::connection onNextRefresh(const std::function<void()>& f,
                                            RefreshCallbackGroup group,
                                            RefreshCallbackMode mode)
  {
    proxy_test::note(QString("core.onNextRefresh %1 %2")
                         .arg(static_cast<int>(group))
                         .arg(static_cast<int>(mode)));
    return refreshed.connect(f);
  }

  QString profileName() const { return "profile name"; }
  QString profilePath() const { return "profile path"; }
  QString downloadsPath() const { return "downloads path"; }
  QString overwritePath() const { return "overwrite path"; }
  QString basePath() const { return "base path"; }
  QString modsPath() const { return "mods path"; }
  MOBase::VersionInfo appVersion() const { return MOBase::VersionInfo(2, 5, 4); }

  MOBase::IPluginGame* getGame(const QString& name) const
  {
    proxy_test::note("core.game " + name);
    return proxy_test::token<MOBase::IPluginGame>(3);
  }
  MOBase::IModInterface* createMod(MOBase::GuessedValue<QString>& name)
  {
    proxy_test::note("core.createMod " + static_cast<const QString&>(name));
    return proxy_test::token<MOBase::IModInterface>(4);
  }
  void modDataChanged(MOBase::IModInterface* mod)
  {
    proxy_test::note(
        QString("core.modDataChanged %1").arg(reinterpret_cast<quintptr>(mod)));
  }
  QVariant pluginSetting(const QString& plugin, const QString& key) const
  {
    return plugin + "/" + key;
  }
  void setPluginSetting(const QString& plugin, const QString& key, const QVariant& v)
  {
    proxy_test::note(
        QString("core.setSetting %1 %2 %3").arg(plugin, key, v.toString()));
  }
  QVariant persistent(const QString& plugin, const QString& key,
                      const QVariant& def) const
  {
    return plugin + "." + key + "." + def.toString();
  }
  void setPersistent(const QString& plugin, const QString& key, const QVariant& v,
                     bool sync)
  {
    proxy_test::note(QString("core.setPersistent %1 %2 %3 %4")
                         .arg(plugin, key, v.toString())
                         .arg(sync));
  }
  static QString pluginDataPath() { return "plugin data path"; }

  ProcessRunner processRunner() { return {}; }

  void refresh(bool saveChanges)
  {
    proxy_test::note(QString("core.refresh %1").arg(saveChanges));
  }
  MOBase::IModInterface* installMod(const QString& fileName, int priority,
                                    bool reinstallation, void* mod,
                                    const QString& name)
  {
    proxy_test::note(QString("core.install %1 %2 %3 %4 %5")
                         .arg(fileName)
                         .arg(priority)
                         .arg(reinstallation)
                         .arg(mod != nullptr)
                         .arg(name));
    return proxy_test::token<MOBase::IModInterface>(5);
  }
  QString resolvePath(const QString& n) const { return "resolved " + n; }
  QStringList listDirectories(const QString& n) const { return {n + "/sub"}; }
  QStringList findFiles(const QString& path,
                        const std::function<bool(const QString&)>& filter) const
  {
    proxy_test::note("core.findFiles " + path);
    QStringList result;
    for (const QString& f : files) {
      if (filter(f)) {
        result << f;
      }
    }
    return result;
  }
  QStringList getFileOrigins(const QString& n) const { return {"origin " + n}; }
  QList<MOBase::IOrganizer::FileInfo> findFileInfos(
      const QString& path,
      const std::function<bool(const MOBase::IOrganizer::FileInfo&)>& filter) const
  {
    QList<MOBase::IOrganizer::FileInfo> result;
    for (const QString& f : files) {
      MOBase::IOrganizer::FileInfo info;
      info.filePath = path + "/" + f;
      if (filter(info)) {
        result << info;
      }
    }
    return result;
  }
  MOBase::IProfile* currentProfile() const
  {
    return proxy_test::token<MOBase::IProfile>(6);
  }
  const MOBase::IPluginGame* managedGame() const
  {
    return proxy_test::token<MOBase::IPluginGame>(7);
  }
};
