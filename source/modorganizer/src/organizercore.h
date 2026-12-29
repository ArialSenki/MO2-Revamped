#ifndef ORGANIZERCORE_H
#define ORGANIZERCORE_H

#include <atomic>
#include "downloadmanager.h"
#include "organizerdownloadhost.h"
#include "organizerpluginlisthost.h"
#include "organizermodlisthost.h"
#include "organizerinstallhost.h"
#include "envdump.h"
#include "executableinfo.h"
#include "executableslist.h"
#include "guessedvalue.h"
#include "installationmanager.h"
#include "memoizedlock.h"
#include "moddatacontent.h"
#include "modinfo.h"
#include "modlist.h"
#include "moshortcut.h"
#include "pluginlist.h"
#include "processrunner.h"
#include "rootlaunch.h"
#include "selfupdater.h"
#include "settings.h"
#include "uilocker.h"
#include "usvfsconnector.h"
#include <boost/signals2.hpp>
#include <delayedfilewriter.h>
#include <imoinfo.h>
#include <iplugindiagnose.h>
#include <log.h>
#include <versioninfo.h>

#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <QList>
#include <QObject>
#include <QSet>
#include <QSettings>
#include <QString>
#include <QStringList>
#include <QElapsedTimer>
#include <QThread>
#include <QVariant>

class QTimer;

class ModListSortProxy;
class PluginListSortProxy;
class Profile;
class IUserInterface;
class GameFeatures;
class PluginContainer;
class DirectoryRefresher;

namespace MOBase
{
template <typename T>
class GuessedValue;
class IModInterface;
class IPluginGame;
}  // namespace MOBase

namespace MOShared
{
class DirectoryEntry;
}

class OrganizerCore : public QObject, public MOBase::IPluginDiagnose
{

  Q_OBJECT
  Q_INTERFACES(MOBase::IPluginDiagnose)

private:
  friend class OrganizerProxy;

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

private:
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

public:
  /**
   * Small holder for the game content returned by the ModDataContent feature (the
   * list of all possible contents, not the per-mod content).
   */
  struct ModDataContentHolder
  {

    using Content = MOBase::ModDataContent::Content;

    /**
     * @return true if the hold list of contents is empty, false otherwise.
     */
    bool empty() const { return m_Contents.empty(); }

    /**
     * @param id ID of the content to retrieve.
     *
     * @return the content with the given ID, or a null pointer if it is not found.
     */
    const Content* findById(int id) const
    {
      auto it = std::find_if(std::begin(m_Contents), std::end(m_Contents),
                             [&id](auto const& content) {
                               return content.id() == id;
                             });
      return it == std::end(m_Contents) ? nullptr : &(*it);
    }

    /**
     * Apply the given function to each content whose ID is in the given set.
     *
     * @param ids The set of content IDs.
     * @param fn The function to apply.
     * @param includeFilter true to also apply the function to filter-only contents,
     * false otherwise.
     */
    template <class Fn>
    void forEachContentIn(std::set<int> const& ids, Fn const& fn,
                          bool includeFilter = false) const
    {
      for (const auto& content : m_Contents) {
        if ((includeFilter || !content.isOnlyForFilter()) &&
            ids.find(content.id()) != ids.end()) {
          fn(content);
        }
      }
    }

    /**
     * @brief Apply fnIn to each content whose ID is in the given set, and fnOut to each
     * content not in the given set, excluding filter-only content (from both cases)
     * unless includeFilter is true.
     *
     * @param ids The set of content IDs.
     * @param fnIn Function to apply to content whose IDs are in ids.
     * @param fnOut Function to apply to content whose IDs are not in ids.
     * @param includeFilter true to also apply the function to filter-only contents,
     * false otherwise.
     */
    template <class FnIn, class FnOut>
    void forEachContentInOrOut(std::set<int> const& ids, FnIn const& fnIn,
                               FnOut const& fnOut, bool includeFilter = false) const
    {
      for (const auto& content : m_Contents) {
        if ((includeFilter || !content.isOnlyForFilter())) {
          if (ids.find(content.id()) != ids.end()) {
            fnIn(content);
          } else {
            fnOut(content);
          }
        }
      }
    }

    /**
     * Apply the given function to each content.
     *
     * @param fn The function to apply.
     * @param includeFilter true to also apply the function to filter-only contents,
     * false otherwise.
     */
    template <class Fn>
    void forEachContent(Fn const& fn, bool includeFilter = false) const
    {
      for (const auto& content : m_Contents) {
        if (includeFilter || !content.isOnlyForFilter()) {
          fn(content);
        }
      }
    }

    ModDataContentHolder& operator=(ModDataContentHolder const&) = delete;
    ModDataContentHolder& operator=(ModDataContentHolder&&)      = default;

  private:
    std::vector<Content> m_Contents;

    /**
     * @brief Construct a ModDataContentHolder without any contents (e.g., if the
     * feature is missing).
     */
    ModDataContentHolder() {}

    /**
     * @brief Construct a ModDataContentHold holding the given list of contents.
     */
    ModDataContentHolder(std::vector<MOBase::ModDataContent::Content> contents)
        : m_Contents(std::move(contents))
    {}

    friend class OrganizerCore;
  };

  // enumeration for the mode when adding refresh callbacks
  //
  enum class RefreshCallbackMode : int
  {
    // run the callbacks immediately if no refresh is running
    RUN_NOW_IF_POSSIBLE = 0,

    // wait for the next refresh if none is running
    FORCE_WAIT_FOR_REFRESH = 1
  };

  // enumeration for the groups where refresh callbacks can be put
  //
  enum class RefreshCallbackGroup : int
  {
    // for callbacks by the core itself, highest priority
    CORE = 0,

    // internal MO2 callbacks
    INTERNAL = 1,

    // external callbacks, typically MO2 plugins
    EXTERNAL = 2
  };

public:
  OrganizerCore(Settings& settings);

  ~OrganizerCore();

  void setUserInterface(IUserInterface* ui);
  void connectPlugins(PluginContainer* container);

  void setManagedGame(MOBase::IPluginGame* game);

  void updateExecutablesList();

  // whether updateExecutablesList() took out an entry of a retired launcher
  // (me3, Mod Engine 2, Seamless Co-op's): the program picked before may
  // point elsewhere now
  bool removedBetaLaunchers() const { return m_RemovedBetaLaunchers; }
  void updateModInfoFromDisc();

  void checkForUpdates();
  Settings& settings();
  SelfUpdater* updater() { return &m_Updater; }
  InstallationManager* installationManager();
  MOShared::DirectoryEntry* directoryStructure() { return m_DirectoryStructure; }

  // for a window that keeps pointers into directoryStructure() while it's open: a
  // structure that a refresh replaces meanwhile is only freed once every hold is
  // gone, and the refresh after a deployment is given back waits for that too
  class StructureHold
  {
  public:
    explicit StructureHold(OrganizerCore& core) : m_Core(core)
    {
      ++m_Core.m_StructureHolds;
    }
    ~StructureHold() { m_Core.releaseStructureHold(); }

    StructureHold(const StructureHold&)            = delete;
    StructureHold& operator=(const StructureHold&) = delete;

  private:
    OrganizerCore& m_Core;
  };
  DirectoryRefresher* directoryRefresher() { return m_DirectoryRefresher.get(); }
  ExecutablesList* executablesList() { return &m_ExecutablesList; }
  void setExecutablesList(const ExecutablesList& executablesList)
  {
    m_ExecutablesList = executablesList;
  }

  Profile* currentProfile() const { return m_CurrentProfile.get(); }
  // reload: load the profile again even when it is the current one, so
  // settings changed on disk (an Elden Ring save route) take effect
  void setCurrentProfile(const QString& profileName, bool reload = false);

  std::vector<QString> enabledArchives();

  MOBase::VersionInfo getVersion() const { return m_Updater.getVersion(); }

  // return the plugin container
  //
  PluginContainer& pluginContainer() const;

  // return the game features
  GameFeatures& gameFeatures() const;

  MOBase::IPluginGame const* managedGame() const;

  /**
   * @brief Retrieve the organizer proxy of the currently managed game.
   *
   */
  MOBase::IOrganizer const* managedGameOrganizer() const;

  /**
   * @return the list of contents for the currently managed game, or an empty vector
   *     if the game plugin does not implement the ModDataContent feature.
   */
  const ModDataContentHolder& modDataContents() const { return m_Contents; }

  bool isArchivesInit() const { return m_ArchivesInit; }

  bool saveCurrentLists();

  ProcessRunner processRunner();

  bool beforeRun(const QFileInfo& binary, const QDir& cwd, const QString& arguments,
                 const QString& profileName, const QString& customOverwrite,
                 const QList<MOBase::ExecutableForcedLoadSetting>& forcedLibraries);

  void afterRun(const QFileInfo& binary, DWORD exitCode);

  // MO2 Revamped: how the files of the mods' Root folders that the VFS can't
  // serve reach the program (rootlaunch.h); empty when Root/ isn't mapped
  // forcedLibraries are the run's own (what usvfs will load, see ProcessRunner)
  RootLaunch::Plan
  planRootLaunch(const QString& profileName, const QFileInfo& binary,
                 const QString& arguments,
                 const QList<MOBase::ExecutableForcedLoadSetting>& forcedLibraries);

  // the copy fallback for a run; its result says what failed (a game folder
  // that can't be written to also shows one notice per session)
  RootCopy::Result deployRootCopies(const std::vector<RootCopy::File>& files);

  // takes the copies out and restores the game's files once no program runs
  // in the VFS; true when nothing is left in the game folder
  bool restoreRootCopies(bool exiting = false);

  // a launch from its copies to its start counts as running; endRootRun()
  // takes the started process (or none) and starts the restore timer
  void beginRootRun();
  void endRootRun(HANDLE process);

  // MO2 Revamped: a real deployment (deploymentapi.h). Whether `binary` runs
  // without usvfs, on the profile's files put in place: the instance's
  // deployment is on (its setting, or the game plugin's default), Root
  // Builder is off, the game plugin declares targets. The programs it marks (the game, its launcher) run on
  // it, and so does every other program of the instance (tools such as a mod
  // manager see the real files), except MO2's own, those the plugin keeps on
  // the VFS (the declaration's "vfs") and the executables set to keep it
  // (Executable::UseVfsWhenDeployed)
  bool deploymentMarks(const QString& profileName, const QFileInfo& binary);

  // whether the instance uses a real deployment and the game plugin declares
  // one for the profile (the executable's "keep the VFS" box is shown only then)
  bool deploymentSupported(const QString& profileName);

  // beforeRun() without the VFS: the profile saved and the plugins told
  bool beforeDeployedRun(const QFileInfo& binary, const QDir& cwd,
                         const QString& arguments);

  // puts the profile's files in place for `binary`; a failure gives
  // everything back and tells the user why (false)
  bool deployForRun(QWidget* parent, const QString& profileName, const QFileInfo& binary);

  // the program started on the deployment (or none: it didn't start, and what
  // was deployed for it goes back when nothing else runs)
  void deployedProcessStarted(HANDLE process);

  // whether a real deployment is in place now (a journal in the instance's
  // deploy folder)
  bool deploymentInPlace() const;
  // the same, or a mod's Root files copied in for a program that runs
  bool modFilesInGameFolder() const;

  // gives a deployment in place back now; false with the reason when a
  // program started on it still runs or its files are in use
  bool giveBackDeploymentNow(QString* why = nullptr);

  ProcessRunner::Results
  waitForAllUSVFSProcesses(UILocker::Reasons reason = UILocker::PreventExit);

  void refreshESPList(bool force = false);
  void refreshBSAList();

  void refreshDirectoryStructure();

  // MO2 Revamped: while a collection installs, each mod's refresh would rebuild
  // the whole virtual file structure (every mod's files) again, which grows with
  // the square of the mod count. While deferred, the rebuild waits: it runs
  // once when deferring ends, and before anything that needs the structure
  // (a program's start, waitForDirectoryRefresh())
  void setDirectoryRefreshDeferred(bool deferred);

  // returns once a directory refresh in progress has finished; plugins that
  // look up file origins (forced loads, for one) need the finished structure
  void waitForDirectoryRefresh();

  void updateModInDirectoryStructure(unsigned int index, ModInfo::Ptr modInfo);
  void updateModsInDirectoryStructure(QMap<unsigned int, ModInfo::Ptr> modInfos);
  // switches on the plugins of mods enabled during a refresh, once a refresh
  // that has them is done
  void activateModsAfterRefresh(const QStringList& names);
  void activatePendingMods();
  // those mods, the profile they were enabled in, and whether a refresh's end
  // is already asked to do them (one callback for all of them)
  QSet<QString> m_ActivateAfterRefresh;
  QString m_ActivateProfile;
  bool m_ActivateQueued = false;
  // lower case: plugins the user switched off or on by hand while mods were waiting
  // or after a failed refresh (nothing is saved then, and the next rebuild reads
  // the files), and the profile they were switched in
  QSet<QString> m_HandDisabled;
  QSet<QString> m_HandEnabled;
  QString m_HandProfile;
  // after a rebuild: those plugins as the user left them; true when one changed
  bool reapplyHandToggles();
  void clearHandToggles();

  void doAfterLogin(const std::function<void()>& function)
  {
    m_PostLoginTasks.append(function);
  }
  void loggedInAction(QWidget* parent, std::function<void()> f);

  bool previewFileWithAlternatives(QWidget* parent, QString filename,
                                   int selectedOrigin = -1);
  bool previewFile(QWidget* parent, const QString& originName, const QString& path);

  static bool createAndMakeWritable(const QString& path);
  bool checkPathSymlinks();
  bool bootstrap();
  void createDefaultProfile();

  void prepareVFS();

  void updateVFSParams(MOBase::log::Levels logLevel, env::CoreDumpTypes coreDumpType,
                       const QString& coreDumpsPath, std::chrono::seconds spawnDelay,
                       QString executableBlacklist, const QStringList& skipFileSuffixes,
                       const QStringList& skipDirectories);

  void setLogLevel(MOBase::log::Levels level);

  bool cycleDiagnostics();

  static env::CoreDumpTypes getGlobalCoreDumpType();
  static void setGlobalCoreDumpType(env::CoreDumpTypes type);
  static std::wstring getGlobalCoreDumpPath();

public:
  MOBase::IModRepositoryBridge* createNexusBridge() const;
  QString profileName() const;
  QString profilePath() const;
  QString downloadsPath() const;
  QString overwritePath() const;
  QString basePath() const;
  QString modsPath() const;
  MOBase::VersionInfo appVersion() const;
  MOBase::IPluginGame* getGame(const QString& gameName) const;
  MOBase::IModInterface* createMod(MOBase::GuessedValue<QString>& name);

  // MO2 Revamped: with finishReplace off, a mod that Replace set aside stays aside
  // until finishCreatedMod() says whether the new mod got its files
  MOBase::IModInterface* createMod(MOBase::GuessedValue<QString>& name,
                                   bool finishReplace);
  void finishCreatedMod(bool filled);

  // whether the last createMod() replaced an existing folder
  bool createdModReplaced() const;
  // whether the last createMod() made its folder itself (not Merge or Replace)
  bool createdModIsNew() const;

  void modDataChanged(MOBase::IModInterface* mod);
  QVariant pluginSetting(const QString& pluginName, const QString& key) const;
  void setPluginSetting(const QString& pluginName, const QString& key,
                        const QVariant& value);
  QVariant persistent(const QString& pluginName, const QString& key,
                      const QVariant& def) const;
  void setPersistent(const QString& pluginName, const QString& key,
                     const QVariant& value, bool sync);
  static QString pluginDataPath();
  virtual MOBase::IModInterface* installMod(const QString& fileName, int priority,
                                            bool reinstallation,
                                            ModInfo::Ptr currentMod,
                                            const QString& initModName);
  QString resolvePath(const QString& fileName) const;
  QStringList listDirectories(const QString& directoryName) const;
  QStringList findFiles(const QString& path,
                        const std::function<bool(const QString&)>& filter) const;
  QStringList getFileOrigins(const QString& fileName) const;
  QList<MOBase::IOrganizer::FileInfo> findFileInfos(
      const QString& path,
      const std::function<bool(const MOBase::IOrganizer::FileInfo&)>& filter) const;
  DownloadManager* downloadManager();
  PluginList* pluginList();
  ModList* modList();
  void refresh(bool saveChanges = true);

  // MO2 Revamped: after an install while directory refreshes are deferred (a
  // collection): only that mod's folder is read again; otherwise refresh()
  void refreshInstalledMod(const QString& modName);

  // MO2 Revamped: Nexus collection links (nxm://<game>/collections/...) go to
  // the handler the main window sets; links that come before it wait for it
  void setCollectionHandler(std::function<void(const QString&)> handler);
  void requestCollection(const QString& url);
  // a file link a collection waits for: its download gives no notice, the
  // collection's window shows it
  void setCollectionClaims(std::function<bool(const QString&)> claims);
  // a .wabbajack file from the command line or another MO2 start: the main
  // window shows it; one that comes before the window waits for it
  void setWabbajackHandler(std::function<void(const QString&)> handler);
  // an nxm link a Wabbajack list waits for (a free account's click): taken by
  // the list's window, not downloaded by the download manager
  void setWabbajackClaims(std::function<bool(const QString&)> claims);
  void requestWabbajackList(const QString& path);

  boost::signals2::connection onAboutToRun(
      const std::function<bool(const QString&, const QDir&, const QString&)>& func);
  boost::signals2::connection
  onFinishedRun(const std::function<void(const QString&, unsigned int)>& func);
  boost::signals2::connection
  onUserInterfaceInitialized(std::function<void(QMainWindow*)> const& func);
  boost::signals2::connection
  onProfileCreated(std::function<void(MOBase::IProfile*)> const& func);
  boost::signals2::connection onProfileRenamed(
      std::function<void(MOBase::IProfile*, QString const&, QString const&)> const&
          func);
  boost::signals2::connection
  onProfileRemoved(std::function<void(QString const&)> const& func);
  boost::signals2::connection onProfileChanged(
      std::function<void(MOBase::IProfile*, MOBase::IProfile*)> const& func);
  boost::signals2::connection onPluginSettingChanged(
      std::function<void(QString const&, const QString& key, const QVariant&,
                         const QVariant&)> const& func);
  boost::signals2::connection
  onPluginEnabled(std::function<void(const MOBase::IPlugin*)> const& func);
  boost::signals2::connection
  onPluginDisabled(std::function<void(const MOBase::IPlugin*)> const& func);

  // add a function to be called after the next refresh is done
  //
  // - group to add the function to
  // - if immediateIfReady is true, the function will be called immediately if no
  //   directory update is running
  boost::signals2::connection onNextRefresh(std::function<void()> const& func,
                                            RefreshCallbackGroup group,
                                            RefreshCallbackMode mode);

public:  // IPluginDiagnose interface
  virtual std::vector<unsigned int> activeProblems() const;
  virtual QString shortDescription(unsigned int key) const;
  virtual QString fullDescription(unsigned int key) const;
  virtual bool hasGuidedFix(unsigned int key) const;
  virtual void startGuidedFix(unsigned int key) const;

public slots:

  void syncOverwrite();

  void savePluginList();

  void refreshLists();
  // after files of these mods were renamed on disk (hidden files restored) and
  // the structure read them again: what the mod list says of them (their flags,
  // their conflicts and those of the mods they overlap) is worked out again
  void modFilesRenamed(const std::vector<unsigned int>& mods);
  // after mods were enabled or disabled: the plugin list is only rebuilt when
  // enabling them didn't already rebuild it
  void refreshListsAfterToggle(bool pluginsRebuilt);
  // whether the plugin list still says each plugin of these mods comes from
  // the mod the structure has it from now
  bool pluginOriginsCurrent(const std::vector<unsigned int>& mods);
  // after mods were only disabled: their plugins leave the list without
  // rebuilding every row, unless one of them now comes from another mod or
  // the priorities moved (moved)
  void refreshListsAfterDisable(const std::vector<unsigned int>& mods, bool moved);
  // whether a plugin still in the list (another mod's) loads an INI or an
  // archive these mods have, so its row would keep them after they leave
  bool pluginsUseFilesOf(const std::vector<unsigned int>& mods) const;

  ModInfo::Ptr installDownload(int downloadIndex, int priority = -1);
  // MO2 Revamped: several downloads or archives, one after another. Each one's
  // installer opens in turn; cancelling one asks whether to go on with the
  // rest. One notice when the queue starts and one with what came of it, and
  // the full refresh runs once at the end. A single one installs as before
  // (downloads by file name: the list's rows change as installs go)
  // each an archive's path (DownloadManager::getArchivePath()), which finds
  // that very download, or a download's name
  void installDownloads(const QStringList& downloadNames, int priority = -1);
  // MO2 Revamped: true, after telling the user, when an install the user asks
  // for now would run inside another one (the install queue, a collection)
  bool refuseUserInstall();
  void installArchives(const QStringList& archivePaths, int priority = -1,
                       const QStringList& section = {});
  ModInfo::Ptr installArchive(const QString& archivePath, int priority = -1,
                              bool reinstallation     = false,
                              ModInfo::Ptr currentMod = nullptr,
                              const QString& modName  = QString(),
                              const QStringList& section = {});

  void modPrioritiesChanged(QModelIndexList const& indexes);
  void modStatusChanged(unsigned int index);
  void modStatusChanged(QList<unsigned int> index);
  void downloadRequestedNXM(const QString& url);

  void profileCreated(MOBase::IProfile* profile);
  void profileRenamed(MOBase::IProfile* profile, QString const& oldName,
                      QString const& newName);
  void profileRemoved(QString const& profileName);

  bool nexusApi(bool retry = false);

signals:

  // emitted after a mod has been installed
  //
  void modInstalled(const QString& modName);

  // emitted when the managed game changes
  //
  void managedGameChanged(MOBase::IPluginGame const* gamePlugin);

  // emitted when the profile is changed, before notifying plugins
  //
  // the new profile can be stored but the old one is temporary and
  // should not be
  //
  void profileChanged(Profile* oldProfile, Profile* newProfile);

  // Notify that the directory structure is ready to be used on the main thread
  // Use queued connections
  void directoryStructureReady();

  // MO2 Revamped: a real deployment was put in place or given back
  void deploymentStateChanged(bool inPlace);

  // Notify of a general UI refresh
  void refreshTriggered();

private:
  std::pair<unsigned int, ModInfo::Ptr> doInstall(const QString& archivePath,
                                                  MOBase::GuessedValue<QString> modName,
                                                  ModInfo::Ptr currentMod, int priority,
                                                  bool reinstallation,
                                                  const QStringList& section = {});

  void saveCurrentProfile();
  // true (and the user told) while the mods are being prepared for a program
  bool turnAwayWhilePreparing(const QString& program);
  void storeSettings();

  void updateModActiveState(int index, bool active);
  void updateModsActiveState(const QList<unsigned int>& modIndices, bool active);

  // gives the origins the profile's priorities and sorts the files' origins:
  // all of them if a priority moved (returns true), else only the files of
  // changedMods
  // MO2 Revamped: a full refresh when the game plugin lists its own archives'
  // files (gamearchives.h); whether it asked for one
  bool refreshForGameArchives();
  bool syncOriginPriorities(const std::vector<unsigned int>& changedMods);

  // clear the conflict caches of all the given mods, and the mods in conflict
  // with the given mods
  //
  void clearCaches(std::vector<unsigned int> const& indices) const;

  bool createDirectory(const QString& path);

  // MO2 Revamped: the drive (or share) a path is on isn't there: unplugged, or
  // a letter no longer mapped
  static bool driveMissing(const QString& path);
  // the downloads folder's drive is missing: says so and lets the user choose
  // another folder; the one set stays otherwise (the drive may come back)
  void downloadsDriveMissing();

  QString oldMO1HookDll() const;

  /**
   * @brief return a descriptor of the mappings real file->virtual file
   */
  std::vector<Mapping> fileMapping(const QString& profile,
                                   const QString& customOverwrite);

private slots:

  void onDirectoryRefreshed();
  void onDirectoryRefreshFailed();
  void removeOrigin(const QString& name);
  void downloadSpeed(const QString& serverName, int bytesPerSecond);
  void loginSuccessful(bool necessary);
  void loginFailed(const QString& message);

private:
  static const unsigned int PROBLEM_MO1SCRIPTEXTENDERWORKAROUND = 1;
  // MO2 Revamped: files of a Wabbajack list's manual steps missing in the game folder
  static const unsigned int PROBLEM_WABBAJACKMANUALFILES = 2;
  // MO2 Revamped: the last real deployment copied files it meant to hard link
  // (the volume has no hard links, or the mods are on another one)
  static const unsigned int PROBLEM_DEPLOYCOPIES = 3;

private:
  IUserInterface* m_UserInterface;
  PluginContainer* m_PluginContainer;
  QString m_GameName;
  MOBase::IPluginGame* m_GamePlugin;
  ModDataContentHolder m_Contents;

  std::unique_ptr<Profile> m_CurrentProfile;

  Settings& m_Settings;

  SelfUpdater m_Updater;

  SignalAboutToRunApplication m_AboutToRun;
  SignalFinishedRunApplication m_FinishedRun;
  SignalUserInterfaceInitialized m_UserInterfaceInitialized;
  SignalProfileCreated m_ProfileCreated;
  SignalProfileRenamed m_ProfileRenamed;
  SignalProfileRemoved m_ProfileRemoved;
  SignalProfileChanged m_ProfileChanged;
  SignalPluginSettingChanged m_PluginSettingChanged;
  SignalPluginEnabled m_PluginEnabled;
  SignalPluginEnabled m_PluginDisabled;

  boost::signals2::signal<void()> m_OnNextRefreshCallbacks;

  OrganizerModListHost m_ModListHost;
  ModList m_ModList;
  OrganizerPluginListHost m_PluginListHost;
  PluginList m_PluginList;

  QList<std::function<void()>> m_PostLoginTasks;

  ExecutablesList m_ExecutablesList;
  bool m_RemovedBetaLaunchers = false;
  QStringList m_PendingDownloads;
  QStringList m_DefaultArchives;
  QStringList m_ActiveArchives;

  std::unique_ptr<DirectoryRefresher> m_DirectoryRefresher;
  MOShared::DirectoryEntry* m_DirectoryStructure;
  std::shared_ptr<std::atomic<bool>> m_VirtualFileTreeValid =
      std::make_shared<std::atomic<bool>>(true);
  MOBase::MemoizedLocked<std::shared_ptr<const MOBase::IFileTree>> m_VirtualFileTree;

  OrganizerDownloadHost m_DownloadHost;
  OrganizerInstallHost m_InstallHost;
  DownloadManager m_DownloadManager;
  InstallationManager m_InstallationManager;

  QThread m_RefresherThread;

  std::thread m_StructureDeleter;
  // see StructureHold
  int m_StructureHolds = 0;
  std::vector<MOShared::DirectoryEntry*> m_HeldStructures;
  bool m_RefreshWhenReleased = false;

  void releaseStructureHold();
  void deleteStructures(std::vector<MOShared::DirectoryEntry*> structures);

  std::atomic<bool> m_DirectoryUpdate;

  // mods enabled, disabled or moved, or another profile chosen, while a
  // refresh was running: the structure it delivers is built from the mods as
  // they were when it started, so another one follows. UI thread only
  bool m_RefreshPending = false;
  bool m_DeferDirectoryRefresh  = false;
  // MO2 Revamped: a queue of installs runs (installDownloads/installArchives)
  bool m_InstallQueueRunning = false;
  // how the last doInstall() ended, for the queue
  MOBase::IPluginInstaller::EInstallResult m_LastInstallResult =
      MOBase::IPluginInstaller::RESULT_FAILED;
  // what the user should know about the last cancelled one (files restored)
  QString m_LastInstallNote;
  bool m_DirectoryRefreshWaiting = false;

  // the last refresh failed, so the plugin list and the structure may not match
  // the current profile: they aren't rebuilt or saved until one works, while
  // programs can still be launched
  bool m_LastRefreshFailed = false;

  // full plugin list rebuilds so far: one a post-refresh task already did isn't
  // done again by refreshLists() at the end of the same refresh
  unsigned int m_ESPListRebuilds = 0;
  // plugin list refreshes that only added and removed rows
  unsigned int m_ESPListUpdates = 0;
  // from choosing a profile to the end of the refresh it started
  QElapsedTimer m_ProfileSwitch;

  std::function<void(const QString&)> m_CollectionHandler;
  QStringList m_PendingCollections;
  std::function<bool(const QString&)> m_CollectionClaims;
  std::function<void(const QString&)> m_WabbajackHandler;
  std::function<bool(const QString&)> m_WabbajackClaims;
  QStringList m_PendingWabbajackLists;

  // the last createMod() set an existing folder aside (Replace)
  bool m_CreatedModReplaced = false;
  bool m_CreatedModNew      = false;

  // MO2 Revamped: asks for another name for a mod just installed under a name
  // isReservedModName() refuses, and renames its folder
  // the queue behind installDownloads() and installArchives(): files are the
  // downloads (their archives' paths, see DownloadManager::getArchivePath(),
  // or their names), found again as the list changes, or the archives' paths
  void runInstallQueue(const QStringList& files, bool downloads, int priority,
                       const QStringList& section = {});

  // says when an installed mod has paths this Windows doesn't allow
  void warnLongPaths(const QString& folder);
  bool m_LongPathsTold = false;
  void renameReservedInstall(MOBase::GuessedValue<QString>& modName);

  // MO2 Revamped: plugins whose file time couldn't be set the last time the
  // load order was saved, so the user is told once per change
  QStringList m_UndatedPlugins;

  // MO2 Revamped: the copy fallback's state (<instance>/rootcopy-backup/<game>),
  // and the timer that restores it once the programs in the VFS end
  QString rootCopyBase() const;
  QString rootCopyStateDir() const;

  // MO2 Revamped: the real deployments' state (<instance>/deploy/<game>,
  // deployengine.h); gives back what one left in place, when nothing it
  // started still runs. Whether all were given back
  QString deployBase() const;
  QString deployStateDir() const;
  bool restoreDeployments();
  // before a start with the VFS: a deployment still in place goes back (and
  // stops being watched); false while a program runs on it
  bool giveBackDeploymentForVfs();
  // while deployed: registers the declared programs that run (the launcher's
  // or Steam's start of the game, and their children) and gives everything
  // back once none has run for a while
  void watchDeployment();
  void registerDeployedPrograms();
  void registerDeploymentCandidate(unsigned long pid, const QString& name,
                                   qint64 parentCreated, bool declaredName);
  void finishDeploymentWatch();
  // the data tree read again once a deployment was given back
  void refreshAfterGiveBack();
  QTimer* m_DeployTimer = nullptr;
  QString m_DeployState;
  QStringList m_DeployExes;
  // PID -> creation time. Windows may reuse a PID while its old children live.
  QHash<unsigned long, qint64> m_DeployPids;
  QElapsedTimer m_DeployIdle;
  // since the game itself (a declared program that isn't a launcher) was
  // first seen running on the deployment
  QElapsedTimer m_DeployGameSeen;
  void noteDeployedProgram(const QString& fileName);
  // copies the last deployment made where it wanted hard links, and where
  std::atomic<int> m_DeployCopiesForLinks{0};
  QString m_DeployCopiesVolume;
  // the last copies were because the game is on another drive than the instance
  std::atomic<bool> m_DeployCopiesAcrossDrives{false};
  void notifyDeploymentState();
  QTimer* m_RootCopyTimer    = nullptr;
  bool m_RootCopyNoticeShown = false;
  // launches between their copies and their start, the processes they
  // started, and when the last one started
  int m_RootRunsActive = 0;
  std::vector<HANDLE> m_RootRunHandles;
  HANDLE m_RootLastRun = nullptr;
  QElapsedTimer m_RootRunGrace;
  // files restore left because something else changed them: told once
  bool m_RootConflictNoticeShown   = false;
  bool m_RootConflictNoticePending = false;
  QStringList m_RootConflictFiles;
  bool rootProgramsRunning(bool ignoreGrace = false);
  void showRootConflictNotice();
  // a deployment a crash left in place, found at start: told once there's a
  // window (given back, or still waiting for a program)
  enum class DeployNotice
  {
    None,
    GivenBack,
    Waiting
  };
  DeployNotice m_DeployNotice = DeployNotice::None;
  // the files the last give back kept both of (restoreDeployments)
  int m_DeployConflicts = 0;
  void showDeployNotice();

  bool m_ArchivesInit;
  // MO2 Revamped: the last enabledArchives() couldn't read the list
  bool m_ArchivesUnreadable = false;

  MOBase::DelayedFileWriter m_PluginListsWriter;
  // MO2 Revamped: the plugin list is saved at once, not after a running
  // refresh (before a profile switch)
  bool m_SavePluginListNow = false;
  // MO2 Revamped: the last save of the plugin list failed; the next profile
  // switch or reload writes it again although nothing else is pending
  bool m_PluginListSaveFailed = false;
  UsvfsConnector m_USVFS;

  UILocker m_UILocker;
};

#endif  // ORGANIZERCORE_H
