// MO2 Revamped: stand-ins for what OrganizerCore holds and talks to (not shipped): the
// download and installation managers, the mod and plugin lists, their hosts, the plugin
// container and game features, Nexus, the VFS connector, the process runner, the updater,
// the lock widget and the windows it opens. coverage.ps1 force-includes this into every
// translation unit of organizercore_test (moc runs on it), and the include guards below
// keep the real headers out, so organizercore.cpp runs its own code against these, with
// the real Settings, Profile, ModInfo, directory structure and refresher, and Root-copy
// code. Everything they are asked is written to oc_fakes::calls.
#pragma once

#define DOWNLOADMANAGER_H
#define ORGANIZERDOWNLOADHOST_H
#define ORGANIZERPLUGINLISTHOST_H
#define ORGANIZERMODLISTHOST_H
#define ORGANIZERINSTALLHOST_H
#define INSTALLATIONMANAGER_H
#define MODLIST_H
#define PLUGINLIST_H
#define SELFUPDATER_H
#define MODORGANIZER_UILOCKER_INCLUDED
#define USVFSCONNECTOR_H
#define PROCESSRUNNER_H
#define NEXUSINTERFACE_H
#define NXMACCESSMANAGER_H
#define PLUGINCONTAINER_H
#define MO2_GAME_FEATURES_H
#define MESSAGEDIALOG_H
#define CATEGORIESDIALOG_H
#define SYNCOVERWRITEDIALOG_H
#define PREVIEWDIALOG_H
#define ORGANIZERPROXY_H
#define MODLISTSORTPROXY_H
#define MODINFODIALOG_H
#define OVERWRITEINFODIALOG_H

#include "envdump.h"
#include "modinfo.h"
#include "shared/directoryentry.h"
#include "shared/fileentry.h"
#include "shared/fileregister.h"
#include "shared/filesorigin.h"
#include "updatechannel.h"

#include <executableinfo.h>
#include <filemapping.h>
#include <game_feature.h>
#include <gameplugins.h>
#include <guessedvalue.h>
#include <imodrepositorybridge.h>
#include <imoinfo.h>
#include <iplugin.h>
#include <iplugindiagnose.h>
#include <ipluginfilemapper.h>
#include <iplugingame.h>
#include <iplugininstaller.h>
#include <ipluginlist.h>
#include <log.h>
#include <memoizedlock.h>
#include <moddatachecker.h>
#include <moddatacontent.h>
#include <unmanagedmods.h>
#include <utility.h>
#include <versioninfo.h>

#include <QByteArray>
#include <QDialog>
#include <QMap>
#include <QModelIndex>
#include <QObject>
#include <QRegularExpression>
#include <QString>
#include <QStringList>
#include <QVariant>
#include <QWidget>

#include <functional>
#include <map>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

class OrganizerCore;
class PluginContainer;
class Profile;
class Settings;
class IUserInterface;

namespace oc_fakes
{
inline QStringList calls;
inline void note(const QString& what)
{
  calls << what;
}
// whether a call was made; calls are cleared by the tests
inline bool called(const QString& what)
{
  return calls.contains(what);
}
inline int count(const QString& prefix)
{
  int n = 0;
  for (const QString& c : calls) {
    if (c.startsWith(prefix)) {
      ++n;
    }
  }
  return n;
}
}  // namespace oc_fakes

// ---- the hosts: the core only makes them and passes the profile and plugins on

class OrganizerDownloadHost
{
public:
  explicit OrganizerDownloadHost(OrganizerCore&) {}
};

class OrganizerPluginListHost
{
public:
  explicit OrganizerPluginListHost(OrganizerCore&) {}
};

class OrganizerModListHost
{
public:
  explicit OrganizerModListHost(OrganizerCore&) {}
  Profile* profile              = nullptr;
  PluginContainer* container    = nullptr;
  void setProfile(Profile* p) { profile = p; }
  void setPluginContainer(PluginContainer* c) { container = c; }
};

class OrganizerInstallHost
{
public:
  explicit OrganizerInstallHost(OrganizerCore&) {}
  const PluginContainer* container = nullptr;
  void setPluginContainer(const PluginContainer* c) { container = c; }
};

// ---- the game's features

class GameFeatures : public QObject
{
  Q_OBJECT

public:
  std::vector<std::shared_ptr<MOBase::GameFeature>> features;

  template <class T>
  std::shared_ptr<T> gameFeature() const
  {
    for (const auto& feature : features) {
      if (auto found = std::dynamic_pointer_cast<T>(feature)) {
        return found;
      }
    }
    return nullptr;
  }

signals:
  void modDataContentUpdated(MOBase::ModDataContent const* feature);
};

// ---- the plugins

class PreviewGenerator
{
public:
  // what the preview plugins make: a widget, or none
  bool makes = true;

  QWidget* genPreview(const QString& fileName) const
  {
    oc_fakes::note("preview " + fileName);
    return makes ? new QWidget() : nullptr;
  }
  QWidget* genArchivePreview(const QByteArray& data, const QString& fileName) const
  {
    oc_fakes::note(QString("archive preview %1 [%2]")
                       .arg(fileName, QString::fromUtf8(data)));
    return makes ? new QWidget() : nullptr;
  }
};

struct PluginRequirements
{
  MOBase::IOrganizer* m_Organizer = nullptr;
};

class PluginContainer : public QObject
{
  Q_OBJECT

public:
  std::vector<MOBase::IPluginGame*> games;
  std::vector<MOBase::IPluginFileMapper*> mappers;
  std::set<QString> enabledNames;
  std::set<const MOBase::IPlugin*> disabled;
  mutable PluginRequirements m_requirements;
  PreviewGenerator m_preview;

  GameFeatures& gameFeatures() const { return m_features; }
  const PreviewGenerator& previewGenerator() const { return m_preview; }

  template <class T>
  std::vector<T*> plugins() const
  {
    if constexpr (std::is_same_v<T, MOBase::IPluginFileMapper>) {
      return mappers;
    } else {
      return std::vector<T*>(games.begin(), games.end());
    }
  }

  MOBase::IPluginGame* game(const QString& name) const
  {
    for (auto* g : games) {
      if (g->gameName() == name) {
        return g;
      }
    }
    return nullptr;
  }
  const PluginRequirements& requirements(MOBase::IPlugin*) const
  {
    return m_requirements;
  }
  bool isEnabled(const QString& name) const { return enabledNames.contains(name); }
  bool isEnabled(MOBase::IPlugin* plugin) const { return !disabled.contains(plugin); }

signals:
  void pluginEnabled(MOBase::IPlugin* plugin);
  void pluginDisabled(MOBase::IPlugin* plugin);

private:
  mutable GameFeatures m_features;
};

// ---- Nexus

class NXMAccessManager : public QObject
{
  Q_OBJECT

public:
  bool attempted   = false;
  bool isValidated = false;
  // whether there are stored credentials to check
  bool stored = false;

  bool validated() const { return isValidated; }
  bool validateAttempted() const { return attempted; }
  bool startStoredCheck(bool = false)
  {
    oc_fakes::note("nexus check");
    return stored;
  }
  void refuseValidation()
  {
    oc_fakes::note("nexus refuse");
    attempted = true;
  }

signals:
  void validateSuccessful(bool necessary);
  void validateFailed(const QString& message);
};

QString nexusKeyRefusedMessage();

class NexusInterface : public QObject
{
  Q_OBJECT

public:
  enum UpdatePeriod
  {
    NONE,
    DAY,
    WEEK,
    MONTH
  };

  static NexusInterface& instance()
  {
    static NexusInterface nexus;
    return nexus;
  }

  NXMAccessManager access;
  QString cacheDirectory;

  NXMAccessManager* getAccessManager() { return &access; }
  void setCacheDirectory(const QString& directory) { cacheDirectory = directory; }
  void loginCompleted() { oc_fakes::note("nexus login completed"); }

  int requestUpdates(int, QObject*, const QVariant&, const QString&, const QString&)
  {
    return 0;
  }
  int requestUpdateInfo(const QString&, UpdatePeriod, QObject*, const QVariant&,
                        const QString&)
  {
    return 0;
  }
  static bool parseCurrentNexusFileName(const QString&, QString&, int&, QString&,
                                        int* = nullptr)
  {
    return false;
  }

signals:
  void nxmRequestDropped(int requestID);
};

class NexusBridge : public MOBase::IModRepositoryBridge
{
public:
  PluginContainer* container;
  explicit NexusBridge(PluginContainer* c) : container(c) {}
  void requestDescription(QString, int, QVariant) override {}
  void requestFiles(QString, int, QVariant) override {}
  void requestFileInfo(QString, int, int, QVariant) override {}
  void requestDownloadURL(QString, int, int, QVariant) override {}
  void requestToggleEndorsement(QString, int, QString, bool, QVariant) override {}
  void requestToggleTracking(const QString&, int, bool, const QVariant&) {}
};

// ---- the downloads

struct FakeFileInfo
{
  int fileID = 0;
  QString name;
};

class DownloadManager : public QObject
{
  Q_OBJECT

public:
  enum DownloadState
  {
    STATE_STARTED = 0,
    STATE_DOWNLOADING,
    STATE_PAUSED,
    STATE_READY,
    STATE_INSTALLED,
    STATE_UNINSTALLED
  };

  struct Download
  {
    QString path;
    QString game;
    int modID = 0;
    FakeFileInfo info;
    DownloadState state = STATE_READY;
  };

  std::vector<Download> downloads;
  std::vector<std::pair<QString, QString>> readOnlySources;
  QString outputDirectory;
  QWidget* parentWidget      = nullptr;
  PluginContainer* container = nullptr;
  int watcherDisabled        = 0;

  DownloadManager(OrganizerDownloadHost*, QObject* parent) : QObject(parent) {}

  void setReadOnlySources(std::vector<std::pair<QString, QString>> sources)
  {
    readOnlySources = std::move(sources);
  }
  void setOutputDirectory(const QString& dir, const bool = true)
  {
    outputDirectory = dir;
  }
  void setParentWidget(QWidget* w) { parentWidget = w; }
  void setPluginContainer(PluginContainer* c) { container = c; }
  void addNXMDownload(const QString& url, bool announce = true)
  {
    oc_fakes::note(QString("nxm %1 %2").arg(url).arg(announce));
  }

  QString getFilePath(int index) const { return downloads.at(index).path; }
  QString getGameName(int index) const { return downloads.at(index).game; }
  int getModID(int index) const { return downloads.at(index).modID; }
  const FakeFileInfo* getFileInfo(int index) const { return &downloads.at(index).info; }
  DownloadState getState(int index) const { return downloads.at(index).state; }
  int indexByArchive(const QString& path) const
  {
    for (size_t i = 0; i < downloads.size(); ++i) {
      if (downloads[i].path.compare(path, Qt::CaseInsensitive) == 0) {
        return static_cast<int>(i);
      }
    }
    return -1;
  }
  int indexByName(const QString& name) const
  {
    for (size_t i = 0; i < downloads.size(); ++i) {
      if (QFileInfo(downloads[i].path).fileName().compare(name, Qt::CaseInsensitive) ==
          0) {
        return static_cast<int>(i);
      }
    }
    return -1;
  }
  void markInstalled(int index)
  {
    oc_fakes::note(QString("installed #%1").arg(index));
    downloads.at(index).state = STATE_INSTALLED;
  }
  void markInstalled(QString download) { oc_fakes::note("installed " + download); }
  void removeDownload(int index, bool deleteFile)
  {
    oc_fakes::note(QString("remove #%1 %2").arg(index).arg(deleteFile));
  }

signals:
  void downloadSpeed(const QString& serverName, int bytesPerSecond);

public slots:
  void managedGameChanged(MOBase::IPluginGame const* game)
  {
    oc_fakes::note("downloads game " + (game ? game->gameName() : QString()));
  }
  void nxmRequestFailed(int requestID)
  {
    oc_fakes::note(QString("request dropped %1").arg(requestID));
  }
};

class ScopedDisableDirWatcher
{
public:
  explicit ScopedDisableDirWatcher(DownloadManager* m) : manager(m)
  {
    ++manager->watcherDisabled;
  }
  ~ScopedDisableDirWatcher() { --manager->watcherDisabled; }

private:
  DownloadManager* manager;
};

// ---- the installations

class InstallationResult
{
public:
  MOBase::IPluginInstaller::EInstallResult code =
      MOBase::IPluginInstaller::RESULT_SUCCESS;
  bool isMerged   = false;
  bool isReplaced = false;
  bool iniTweaks  = false;

  auto result() const { return code; }
  bool merged() const { return isMerged; }
  bool replaced() const { return isReplaced; }
  bool hasIniTweaks() const { return iniTweaks; }
  bool mergedOrReplaced() const { return merged() || replaced(); }
  explicit operator bool() const
  {
    return code == MOBase::IPluginInstaller::RESULT_SUCCESS;
  }
};

class InstallationManager : public QObject
{
  Q_OBJECT

public:
  // what install() does with the archive and the name it gets
  std::function<InstallationResult(const QString&, MOBase::GuessedValue<QString>&)>
      onInstall;
  std::function<InstallationResult(MOBase::GuessedValue<QString>&)> onTestOverwrite;
  bool running          = false;
  bool cancelled        = false;
  bool replacedRestored = false;
  bool mergeUntouched   = false;
  bool newRemoved       = false;
  QString modsDirectory, downloadDirectory;
  QWidget* parentWidget = nullptr;

  explicit InstallationManager(OrganizerInstallHost*) {}

  void setParentWidget(QWidget* w) { parentWidget = w; }
  void setModsDirectory(const QString& dir) { modsDirectory = dir; }
  void setDownloadDirectory(const QString& dir) { downloadDirectory = dir; }
  bool isRunning() const { return running; }
  void notifyInstallationStart(QString const& archive, bool reinstallation,
                               MOBase::IModInterface* currentMod)
  {
    oc_fakes::note(QString("start %1 %2 %3")
                       .arg(QFileInfo(archive).fileName())
                       .arg(reinstallation)
                       .arg(currentMod ? currentMod->name() : QStringLiteral("-")));
  }
  void notifyInstallationEnd(const InstallationResult& result,
                             MOBase::IModInterface* mod)
  {
    oc_fakes::note(QString("end %1 %2")
                       .arg(static_cast<int>(result.result()))
                       .arg(mod ? mod->name() : QStringLiteral("-")));
  }
  InstallationResult install(const QString& fileName,
                             MOBase::GuessedValue<QString>& modName, int modID = 0)
  {
    oc_fakes::note(QString("install %1 [%2] %3")
                       .arg(QFileInfo(fileName).fileName(), QString(modName))
                       .arg(modID));
    if (onInstall) {
      return onInstall(fileName, modName);
    }
    InstallationResult r;
    r.code = MOBase::IPluginInstaller::RESULT_FAILED;
    return r;
  }
  InstallationResult testOverwrite(MOBase::GuessedValue<QString>& modName)
  {
    oc_fakes::note("testOverwrite " + QString(modName));
    return onTestOverwrite ? onTestOverwrite(modName) : InstallationResult();
  }
  void removeUnfinishedNewMod() { oc_fakes::note("remove unfinished"); }
  void restoreReplacedMod() { oc_fakes::note("restore replaced"); }
  void discardReplacedMod() { oc_fakes::note("discard replaced"); }
  bool wasCancelled() const { return cancelled; }
  bool replacedModRestored() const { return replacedRestored; }
  bool mergedModUntouched() const { return mergeUntouched; }
  bool newModRemoved() const { return newRemoved; }
  QStringList getSupportedExtensions() const { return {"zip", "7z"}; }
};

// ---- the mod list

class ModList : public QObject
{
  Q_OBJECT

public:
  enum
  {
    IndexRole = Qt::UserRole + 1
  };

  ModList(OrganizerModListHost&, QObject* parent) : QObject(parent) {}

  int rowCount() const { return static_cast<int>(ModInfo::getNumMods()); }
  void notifyChange(int rowStart, int = -1)
  {
    oc_fakes::note(QString("modlist change %1").arg(rowStart));
  }
  void changeModPriority(int index, int priority)
  {
    oc_fakes::note(QString("priority %1 %2").arg(index).arg(priority));
    if (onChangePriority) {
      onChangePriority(index, priority);
    }
  }
  std::function<void(int, int)> onChangePriority;
  void notifyModInstalled(MOBase::IModInterface* mod) const
  {
    oc_fakes::note("mod installed " + mod->name());
  }
  void notifyModStateChanged(QList<unsigned int> indices) const
  {
    QStringList s;
    for (auto i : indices) {
      s << QString::number(i);
    }
    oc_fakes::note("mod state " + s.join(","));
  }

signals:
  void modPrioritiesChanged(const QModelIndexList& indices) const;
  void modStatesChanged(const QModelIndexList& indices) const;
  void removeOrigin(const QString& name);
};

// ---- the plugin list: the plugins of the structure's root, kept by name

class PluginList : public QObject
{
  Q_OBJECT

public:
  struct Plugin
  {
    bool enabled = false;
    QString origin;
  };
  // by name, lower case
  std::map<QString, Plugin> plugins;
  bool throwOnRefresh = false;
  bool throwOnSave    = false;
  // plugins the next refreshes don't find, and what runs at the end of one (as a
  // plugin listening to the list would)
  std::set<QString> hidden;
  std::function<void()> afterRefresh;
  // the plugins whose file time the next saveLoadOrder() couldn't set
  QStringList locked;
  int refreshes = 0, forced = 0, saves = 0;

  PluginList(OrganizerPluginListHost&, QObject* parent) : QObject(parent) {}

  void refresh(const QString& profileName, const MOShared::DirectoryEntry& structure,
               const QString&, bool force)
  {
    oc_fakes::note(QString("esp refresh %1 %2").arg(profileName).arg(force));
    if (throwOnRefresh) {
      throw std::runtime_error("the plugin list can't be read");
    }
    ++refreshes;
    if (force) {
      ++forced;
    }
    std::map<QString, Plugin> next;
    for (const auto& file : structure.getFiles()) {
      const QString name = QString::fromStdWString(file->getName()).toLower();
      if ((!name.endsWith(".esp") && !name.endsWith(".esm") &&
           !name.endsWith(".esl")) ||
          hidden.contains(name)) {
        continue;
      }
      Plugin p;
      if (auto found = plugins.find(name); found != plugins.end()) {
        p = found->second;
        if (!force) {
          // only a rebuild looks again at where a plugin comes from
          next[name] = p;
          continue;
        }
      }
      p.origin = QString::fromStdWString(
          const_cast<MOShared::DirectoryEntry&>(structure)
              .getOriginByID(file->getOrigin())
              .getName());
      const unsigned int mod = ModInfo::getIndex(p.origin);
      if (mod != UINT_MAX) {
        p.origin = ModInfo::getByIndex(mod)->name();
      }
      next[name] = p;
    }
    plugins = next;
    if (afterRefresh) {
      afterRefresh();
    }
  }
  MOBase::IPluginList::PluginStates state(const QString& name) const
  {
    const auto found = plugins.find(name.toLower());
    if (found == plugins.end()) {
      return MOBase::IPluginList::STATE_MISSING;
    }
    return found->second.enabled ? MOBase::IPluginList::STATE_ACTIVE
                                 : MOBase::IPluginList::STATE_INACTIVE;
  }
  bool isEnabled(const QString& name)
  {
    return state(name) == MOBase::IPluginList::STATE_ACTIVE;
  }
  void enableESP(const QString& name, bool enable = true)
  {
    oc_fakes::note(QString("esp %1 %2 %3")
                       .arg(name.toLower())
                       .arg(enable)
                       .arg(signalsBlocked()));
    const auto found = plugins.find(name.toLower());
    if (found != plugins.end()) {
      found->second.enabled = enable;
    }
  }
  void refreshLoadOrder() { oc_fakes::note("load order"); }
  // false: a list couldn't be written (the real one has reported it)
  bool failSave = false;
  bool saveTo(const QString& lockedOrder) const
  {
    oc_fakes::note("save lists " + lockedOrder);
    if (throwOnSave) {
      throw std::runtime_error("the lists can't be written");
    }
    return !failSave;
  }
  bool saveLoadOrder(MOShared::DirectoryEntry&, QStringList* undated)
  {
    ++saves;
    oc_fakes::note("save load order");
    *undated = locked;
    return true;
  }
  void notifyStatesChanged() { oc_fakes::note("esp states changed"); }
  QStringList pluginNames() const
  {
    QStringList names;
    for (const auto& [name, p] : plugins) {
      names << name;
    }
    return names;
  }
  QString origin(const QString& name) const
  {
    const auto found = plugins.find(name.toLower());
    return found == plugins.end() ? QString() : found->second.origin;
  }

signals:
  void writePluginsList();
  void userToggledPlugins(const QStringList& names, bool enabled);
};

// ---- the updater

class SelfUpdater : public QObject
{
  Q_OBJECT

public:
  using UpdateChannel = ::UpdateChannel;
  static UpdateChannel buildChannel() { return UpdateChannel::Stable; }

  explicit SelfUpdater(NexusInterface*) {}
  QWidget* ui                = nullptr;
  PluginContainer* container = nullptr;
  void setUserInterface(QWidget* w) { ui = w; }
  void setPluginContainer(PluginContainer* c) { container = c; }
  void testForUpdate(const Settings&) { oc_fakes::note("update check"); }
  MOBase::VersionInfo getVersion() const { return MOBase::VersionInfo(2, 5, 3); }
};

// ---- the lock widget and the process runner

class UILocker
{
public:
  enum Reasons
  {
    NoReason = 0,
    LockUI,
    OutputRequired,
    PreventExit
  };
  QWidget* ui = nullptr;
  void setUserInterface(QWidget* w) { ui = w; }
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
  OrganizerCore& core;
  IUserInterface* ui;
  ProcessRunner(OrganizerCore& c, IUserInterface* u) : core(c), ui(u) {}
  Results waitForAllUSVFSProcessesWithLock(UILocker::Reasons reason)
  {
    oc_fakes::note(QString("wait processes %1").arg(static_cast<int>(reason)));
    return Completed;
  }
};

// ---- the VFS

class UsvfsConnectorException : public std::exception
{
public:
  UsvfsConnectorException(const QString& text) : m_Message(text.toLocal8Bit()) {}
  const char* what() const noexcept override { return m_Message.constData(); }

private:
  QByteArray m_Message;
};

namespace oc_fakes
{
inline MappingType mapping;
inline QList<MOBase::ExecutableForcedLoadSetting> forced;
// 1: the connector fails, 2: another error
inline int mappingFails = 0;
// the mods are being prepared for another program
inline bool updatingMapping = false;
inline QString vfsParams;
}  // namespace oc_fakes

class UsvfsConnector : public QObject
{
public:
  bool isUpdatingMapping() const { return oc_fakes::updatingMapping; }
  void updateMapping(const MappingType& m)
  {
    if (oc_fakes::mappingFails == 1) {
      throw UsvfsConnectorException("no VFS");
    }
    if (oc_fakes::mappingFails == 2) {
      throw std::runtime_error("the mapping is broken");
    }
    oc_fakes::mapping = m;
    oc_fakes::note("mapping");
  }
  void updateParams(MOBase::log::Levels level, env::CoreDumpTypes dumps,
                    const QString& dumpsPath, std::chrono::seconds delay,
                    QString blacklist, const QStringList& suffixes,
                    const QStringList& directories)
  {
    oc_fakes::vfsParams = QString("%1|%2|%3|%4|%5|%6|%7")
                              .arg(static_cast<int>(level))
                              .arg(static_cast<int>(dumps))
                              .arg(dumpsPath)
                              .arg(delay.count())
                              .arg(blacklist, suffixes.join(","), directories.join(","));
    oc_fakes::note("vfs params");
  }
  void updateForcedLibraries(const QList<MOBase::ExecutableForcedLoadSetting>& f)
  {
    oc_fakes::forced = f;
    oc_fakes::note("forced libraries");
  }
};

// ---- the windows

namespace oc_fakes
{
inline QStringList messages;
// the answers of the dialogs
inline bool acceptCategories = false;
inline bool acceptSync       = false;
// what happens while the Overwrite sync window is open
inline std::function<void()> onSync;
// the variants of the last preview window
inline QStringList previews;
inline int previewsShown = 0;
}  // namespace oc_fakes

class MessageDialog
{
public:
  static void showMessage(const QString& text, QWidget*, bool = true)
  {
    oc_fakes::messages << text;
  }
  static void showStatus(const QString& text) { oc_fakes::messages << text; }
};

class CategoriesDialog
{
public:
  explicit CategoriesDialog(QWidget*) {}
  int exec()
  {
    oc_fakes::note("categories");
    return oc_fakes::acceptCategories ? QDialog::Accepted : QDialog::Rejected;
  }
  void commitChanges() { oc_fakes::note("categories saved"); }
};

class SyncOverwriteDialog
{
public:
  QString path;
  SyncOverwriteDialog(const QString& p, MOShared::DirectoryEntry* structure,
                      const QString& modsDirectory, QWidget*)
      : path(p)
  {
    oc_fakes::note(QString("sync overwrite %1 %2").arg(p).arg(structure != nullptr));
    oc_fakes::note("sync choices from " + modsDirectory);
  }
  int exec()
  {
    if (oc_fakes::onSync) {
      oc_fakes::onSync();
    }
    return oc_fakes::acceptSync ? QDialog::Accepted : QDialog::Rejected;
  }
  void apply(const QString& modsDirectory)
  {
    oc_fakes::note("sync apply " + modsDirectory);
  }
};

class PreviewDialog
{
public:
  PreviewDialog(const QString& name, QWidget*)
  {
    oc_fakes::previews = QStringList{name};
  }
  void addVariant(const QString& origin, QWidget* widget)
  {
    oc_fakes::previews << origin;
    delete widget;
    ++m_variants;
  }
  int numVariants() const { return m_variants; }
  int exec()
  {
    ++oc_fakes::previewsShown;
    return QDialog::Accepted;
  }

private:
  int m_variants = 0;
};

// the core's signals carry profiles, which moc needs complete
#include "profile.h"
