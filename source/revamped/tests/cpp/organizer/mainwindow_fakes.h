// MO2 Revamped: stand-ins for everything MainWindow holds, owns or opens (not shipped), for
// mainwindow_test. coverage.ps1 force-includes this into every translation unit of the test
// (moc runs on it) and the include guards below keep the real headers out, so mainwindow.cpp
// and fluentmainwindow.cpp run their own code over the real form (uic of mainwindow.ui), the
// real Settings, Profile, ModInfo, categories, executables, log list and Fluent pieces, and
// these stand-ins for the core, the plugins, the lists, the managers, Nexus, the form's own
// widgets, the tabs and the windows.
//
// What the stand-ins are asked is written to mw::calls (mw::note); a test clears it, does
// something and looks with mw::called() / mw::count(). What they answer is in plain public
// members or in mw:: knobs, set by the test before it acts.
//
// To extend (the later blocks of the main window's tests):
// - a call mainwindow.cpp makes that isn't here yet: add the member to the stand-in in its
//   section below, note() it, and answer from a public member the test can set;
// - a window MainWindow opens: its class goes in "the windows", with a static `answer` (or a
//   std::function hook) the test sets; exec() notes "<class> exec" and returns the answer, so
//   no modal loop runs;
// - a real class instead of a stand-in: drop its guard and its class here, add its .cpp to the
//   test's Src (and its header to Moc) in coverage.ps1;
// - a free function of the rest of the program (declared in a real header, ExitModOrganizer,
//   FileDialogMemory, QuickUi, ...): defined once, in mainwindow_test.cpp's stand-ins section,
//   never here (this header is in every translation unit);
// - keep each stand-in's own state in it (or in mw::), so a test sets what it needs and
//   World (mainwindow_test.cpp) gives each section a fresh core, settings and profile;
// - in mainwindow_test.cpp: World opens the window (World::open), OnDialog answers the next
//   modal dialog, the shell (uibase's ShellExecuteExW) and web links are noted, not opened,
//   and a crash prints its stack into the log;
// - sections past the helpers' own go in a file of their kind beside the test
//   (mainwindow_window.inc: construction and connections, with the shared helpers;
//   mainwindow_bar.inc: the command bar, menus, notifications and Help;
//   mainwindow_close.inc: showing, closing and the saved layout; mainwindow_profiles.inc:
//   the profile box, the programs and Run, the mod pages' menu and the archives list;
//   mainwindow_backups.inc: the profile's backups, the first start's questions, what an
//   earlier run left half done, the script extender's offer, drag and drop;
//   mainwindow_menus.inc: the folders menu, the shortcuts, what Settings changed, the
//   categories, Nexus, the crash and first steps notices, collections and Wabbajack
//   lists; mainwindow_nexus.inc: the language, the update notice, endorsing, Nexus'
//   answers and failures, drag and drop's line in the log),
//   included at the end of mainwindow_test.cpp's namespace. World::restart() reads the
//   settings file again, and the offscreen screen is 1920 x 1080 (main()).
#pragma once

// ---- the headers kept out
#define ABOUTDIALOG_H
#define BORDERLESSWINDOW_H
#define CATEGORIESDIALOG_H
#define COLLECTIONBROWSER_H
#define COLLECTIONDIALOG_H
#define MODORGANIZER_CREATEINSTANCEDIALOG_INCLUDED
#define MODORGANIZER_DATATAB_INCLUDED
#define DIRECTORYREFRESHER_H
#define DOWNLOADLIST_H
#define DOWNLOADLISTWIDGET_H
#define MODORGANIZER_DOWNLOADTAB_INCLUDED
#define EDITEXECUTABLESDIALOG_H
#define ENV_SHORTCUT_H
#define MODORGANIZER_CATEGORIESLIST_INCLUDED
#define FLUENTDASHBOARD_H
#define INSTALLATIONMANAGER_H
#define MODORGANIZER_INSTANCEMANAGER_INCLUDED
#define MODORGANIZER_INSTANCEMANAGERDIALOG_INCLUDED
#define LISTDIALOG_H
#define MESSAGEDIALOG_H
#define MODLIST_H
#define MODLISTCONTEXTMENU_H
#define MODLISTVIEWACTIONS_H
#define MODLISTSORTPROXY_H
#define MODLISBYPRIORITYPROXY_H
#define NEXUSINTERFACE_H
#define MODORGANIZER_NOLVUS_INCLUDED
#define NXMACCESSMANAGER_H
#define ORGANIZERCORE_H
#define OVERWRITEINFODIALOG_H
#define PLUGINCONTAINER_H
#define PLUGINLIST_H
#define PREVIEWDIALOG_H
#define PREVIEWGENERATOR_H
#define PROBLEMSDIALOG_H
#define PROFILESDIALOG_H
#define REVAMPEDGUIDE_H
#define MODORGANIZER_SAVESTAB_INCLUDED
#define SCRIPTEXTENDERSETUP_H
#define SELFUPDATER_H
#define SETTINGSDIALOG_H
#define SPAWN_H
#define MO_STATUSBAR_H
#define MODORGANIZER_UILOCKER_INCLUDED
#define UPDATENOTICEDIALOG_H
#define WABBAJACKBROWSER_H
#define WABBAJACKDIALOG_H
#define WABBAJACKINSTANCE_H
#define MO2_GAME_FEATURES_H
#define MODINFODIALOG_H
#define MODLISTVIEW_H
#define PLUGINLISTVIEW_H
#define PROCESSRUNNER_H

#include "apiuseraccount.h"
#include "collectionmanifest.h"
#include "iuserinterface.h"
#include "executableslist.h"
#include "installslots.h"
#include "modinfo.h"
#include "categories.h"
#include "shared/directoryentry.h"
#include "shared/util.h"
#include "updatechannel.h"

#include <executableinfo.h>
#include <filterwidget.h>
#include <game_feature.h>
#include <gameplugins.h>
#include <imodinterface.h>
#include <imoinfo.h>
#include <iplugin.h>
#include <iplugindiagnose.h>
#include <ipluginproxy.h>
#include <iplugingame.h>
#include <ipluginmodpage.h>
#include <ipluginlist.h>
#include <iplugintool.h>
#include <log.h>
#include <memoizedlock.h>
#include <moddatachecker.h>
#include <moddatacontent.h>
#include <scriptextender.h>
#include <unmanagedmods.h>
#include <utility.h>
#include <versioninfo.h>

#include <QDialog>
#include <QDir>
#include <QHeaderView>
#include <QJsonArray>
#include <QLineEdit>
#include <QMap>
#include <QMenu>
#include <QModelIndex>
#include <QObject>
#include <QSortFilterProxyModel>
#include <QStatusBar>
#include <QString>
#include <QStringList>
#include <QToolButton>
#include <QThread>
#include <QTreeView>
#include <QUrl>
#include <QVariant>
#include <QWidget>

#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <vector>

class OrganizerCore;
class PluginContainer;
class Profile;
class Settings;
class CategoriesDialog;
namespace Ui
{
class MainWindow;
}

namespace mw
{
inline QStringList calls;
inline void note(const QString& what)
{
  calls << what;
}
inline bool called(const QString& what)
{
  return calls.contains(what);
}
// the calls starting with the prefix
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

// QDesktopServices' handler for web and file links in the test: notes them, opens nothing
class UrlCatcher : public QObject
{
  Q_OBJECT

public slots:
  void open(const QUrl& url) { note("url " + url.toString()); }
};
}  // namespace mw

// ==== the game's features and the plugins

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

class PreviewGenerator
{
public:
  bool previewSupported(const QString&, bool) const { return false; }
};

struct PluginRequirements
{
  // the plugin's proxy (Python): the problems check asks those on the interface thread
  MOBase::IPluginProxy* m_proxy = nullptr;
  MOBase::IPluginProxy* proxy() const { return m_proxy; }
};

// the plugins the tests register: moc'd here, so qobject_cast finds their interfaces
namespace mw
{
class ToolPlugin : public MOBase::IPluginTool
{
  Q_OBJECT
  Q_INTERFACES(MOBase::IPlugin MOBase::IPluginTool)

public:
  ToolPlugin(QString name, QString shown)
      : m_name(std::move(name)), m_shown(std::move(shown))
  {}
  QString m_name, m_shown;
  QIcon m_icon;
  // what display() throws: nothing, a std::exception, or something else
  int fails             = 0;
  mutable int displayed = 0;
  QWidget* window() const { return parentWidget(); }

  bool init(MOBase::IOrganizer*) override { return true; }
  QString name() const override { return m_name; }
  QString author() const override { return {}; }
  QString description() const override { return {}; }
  MOBase::VersionInfo version() const override { return {}; }
  QList<MOBase::PluginSetting> settings() const override { return {}; }
  QString displayName() const override { return m_shown; }
  QString tooltip() const override { return "about " + m_name; }
  QIcon icon() const override { return m_icon; }
  void display() const override
  {
    ++displayed;
    if (fails == 1) {
      throw std::runtime_error("broken tool");
    }
    if (fails == 2) {
      throw 7;
    }
  }
};

class ModPagePlugin : public MOBase::IPluginModPage
{
  Q_OBJECT
  Q_INTERFACES(MOBase::IPlugin MOBase::IPluginModPage)

public:
  explicit ModPagePlugin(QString shown) : m_shown(std::move(shown)) {}
  QString m_shown;

  bool init(MOBase::IOrganizer*) override { return true; }
  QString name() const override { return m_shown; }
  QString author() const override { return {}; }
  QString description() const override { return {}; }
  MOBase::VersionInfo version() const override { return {}; }
  QList<MOBase::PluginSetting> settings() const override { return {}; }
  QString displayName() const override { return m_shown; }
  QIcon icon() const override { return {}; }
  QUrl pageURL() const override { return QUrl("https://example.invalid/" + m_shown); }
  bool useIntegratedBrowser() const override { return false; }
  bool handlesDownload(const QUrl&, const QUrl&,
                       MOBase::ModRepositoryFileInfo&) const override
  {
    return false;
  }
};

class DiagnosePlugin : public QObject,
                       public virtual MOBase::IPlugin,
                       public MOBase::IPluginDiagnose
{
  Q_OBJECT
  Q_INTERFACES(MOBase::IPlugin MOBase::IPluginDiagnose)

public:
  explicit DiagnosePlugin(QString name) : m_name(std::move(name)) {}
  QString m_name;
  std::atomic<int> problems{0};
  mutable std::atomic<int> asked{0};
  std::atomic<bool> fails{false};
  // how long a check takes, ms
  std::atomic<int> takes{0};
  // the thread the last check ran on
  mutable std::atomic<QThread*> thread{nullptr};

  bool init(MOBase::IOrganizer*) override { return true; }
  QString name() const override { return m_name; }
  QString author() const override { return {}; }
  QString description() const override { return {}; }
  MOBase::VersionInfo version() const override { return {}; }
  QList<MOBase::PluginSetting> settings() const override { return {}; }
  std::vector<unsigned int> activeProblems() const override
  {
    thread = QThread::currentThread();
    if (takes > 0) {
      QThread::msleep(takes.load());
    }
    ++asked;
    if (fails) {
      throw std::runtime_error("broken check");
    }
    return std::vector<unsigned int>(problems.load(), 1u);
  }
  QString shortDescription(unsigned int) const override { return {}; }
  QString fullDescription(unsigned int) const override { return {}; }
  bool hasGuidedFix(unsigned int) const override { return false; }
  void startGuidedFix(unsigned int) const override {}
};
}  // namespace mw

class PluginContainer : public QObject
{
  Q_OBJECT

public:
  std::vector<MOBase::IPluginGame*> games;
  std::vector<MOBase::IPluginTool*> tools;
  std::vector<MOBase::IPluginModPage*> modPages;
  std::vector<MOBase::IPluginDiagnose*> diagnoses;
  // every plugin as plugins<QObject>() gives them (the problems check)
  std::vector<QObject*> objects;
  QStringList fileNames;
  std::set<const MOBase::IPlugin*> disabled;
  mutable PluginRequirements m_requirements;
  // the plugins that come from a proxy (Python)
  std::set<const MOBase::IPlugin*> proxied;
  mutable PluginRequirements m_proxiedRequirements;
  PreviewGenerator m_preview;

  GameFeatures& gameFeatures() const { return m_features; }
  const PreviewGenerator& previewGenerator() const { return m_preview; }
  QStringList pluginFileNames() const { return fileNames; }

  template <class T>
  std::vector<T*> plugins() const
  {
    if constexpr (std::is_same_v<T, MOBase::IPluginTool>) {
      return tools;
    } else if constexpr (std::is_same_v<T, MOBase::IPluginModPage>) {
      return modPages;
    } else if constexpr (std::is_same_v<T, MOBase::IPluginDiagnose>) {
      return diagnoses;
    } else if constexpr (std::is_same_v<T, MOBase::IPluginGame>) {
      return games;
    } else if constexpr (std::is_same_v<T, QObject>) {
      return objects;
    } else {
      return {};
    }
  }

  template <class T>
  bool implementInterface(MOBase::IPlugin* plugin) const
  {
    return dynamic_cast<T*>(plugin) != nullptr;
  }

  const PluginRequirements& requirements(MOBase::IPlugin* plugin) const
  {
    if (proxied.contains(plugin)) {
      // only whether there is a proxy is asked
      m_proxiedRequirements.m_proxy = reinterpret_cast<MOBase::IPluginProxy*>(
          const_cast<PluginContainer*>(this));
      return m_proxiedRequirements;
    }
    return m_requirements;
  }
  bool isEnabled(const MOBase::IPlugin* plugin) const { return !disabled.contains(plugin); }
  void startPlugins(IUserInterface*) { mw::note("plugins started"); }

signals:
  void diagnosisUpdate();
  void pluginEnabled(MOBase::IPlugin* plugin);
  void pluginDisabled(MOBase::IPlugin* plugin);
  void pluginRegistered(MOBase::IPlugin* plugin);
  void pluginUnregistered(MOBase::IPlugin* plugin);

private:
  mutable GameFeatures m_features;
};

// ==== Nexus

class NXMAccessManager : public QObject
{
  Q_OBJECT

public:
  bool isValidated = false;
  bool waiting = false;
  mutable int validationChecks = 0;
  bool validateWaiting() const { return waiting; }
  bool validated() const
  {
    ++validationChecks;
    return isValidated;
  }

signals:
  void credentialsReceived(const APIUserAccount& user);
};

class NexusBridge : public QObject
{
  Q_OBJECT

public:
  explicit NexusBridge(PluginContainer*) {}
  void requestDescription(const QString&, int, const QVariant&) {}
  void requestToggleEndorsement(const QString&, int, const QString&, bool, const QVariant&) {}
  void requestToggleTracking(const QString&, int, bool, const QVariant&) {}

signals:
  void descriptionAvailable(QString gameName, int modID, QVariant userData,
                            QVariant resultData);
  void endorsementToggled(QString gameName, int modID, QVariant userData,
                          QVariant resultData);
  void trackingToggled(QString gameName, int modID, QVariant userData, bool tracked);
  void requestFailed(QString gameName, int modID, int fileID, QVariant userData,
                     int errorCode, const QString& errorMessage);
};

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
  APIUserAccount user;
  APIStats stats;
  PluginContainer* container = nullptr;
  // what requestApiPath() answers: the request's id, or -1 when it can't be sent
  int nextRequest = 1;
  bool sendRequests = true;
  QString cacheDirectory;

  NXMAccessManager* getAccessManager() { return &access; }
  APIUserAccount getAPIUserAccount() const { return user; }
  APIStats getAPIStats() const { return stats; }
  void setCacheDirectory(const QString& directory) { cacheDirectory = directory; }
  void setPluginContainer(PluginContainer* c) { container = c; }

  int requestApiPath(const QString& path, const QVariant&, const QString& tag)
  {
    mw::note(QString("nexus api %1 %2").arg(path, tag));
    return sendRequests ? nextRequest++ : -1;
  }
  int requestUpdates(int modID, QObject*, const QVariant&, const QString& game,
                     const QString&)
  {
    mw::note(QString("nexus updates %1 %2").arg(game).arg(modID));
    return sendRequests ? nextRequest++ : -1;
  }
  int requestUpdateInfo(const QString& game, UpdatePeriod, QObject*, const QVariant&,
                        const QString&)
  {
    mw::note("nexus update info " + game);
    return sendRequests ? nextRequest++ : -1;
  }
  int requestModInfo(const QString& game, int modID, QObject*, const QVariant&,
                     const QString&)
  {
    mw::note(QString("nexus mod info %1 %2").arg(game).arg(modID));
    return sendRequests ? nextRequest++ : -1;
  }
  enum FileStatus
  {
    MAIN            = 1,
    UPDATE          = 2,
    OPTIONAL_FILE   = 3,
    OLD_VERSION     = 4,
    MISCELLANEOUS   = 5,
    REMOVED         = 6,
    ARCHIVED        = 7,
    ARCHIVED_HIDDEN = 1000
  };

  // the sentences of the problems Nexus names by a code (IS_OWN_MOD, UNAUTHORIZED, ...)
  static QString knownProblem(const QString& code) { return "known problem " + code; }
  static QString problemCode(const QString& text)
  {
    return text.startsWith("known problem ") ? text.mid(14) : QString();
  }

  // as the real one, the receiver's slots get the answer and the failures
  int requestToggleEndorsement(const QString& game, int modID, const QString& version,
                               bool endorse, QObject* receiver, const QVariant&,
                               const QString&, const MOBase::IPluginGame* = nullptr)
  {
    mw::note(QString("nexus endorse %1 %2 %3 %4").arg(game).arg(modID).arg(version).arg(endorse));
    connect(this, SIGNAL(nxmEndorsementToggled(QString, int, QVariant, QVariant, int)),
            receiver, SLOT(nxmEndorsementToggled(QString, int, QVariant, QVariant, int)),
            Qt::UniqueConnection);
    connect(
        this, SIGNAL(nxmRequestFailed(QString, int, int, QVariant, int, int, QString)),
        receiver, SLOT(nxmRequestFailed(QString, int, int, QVariant, int, int, QString)),
        Qt::UniqueConnection);
    return sendRequests ? nextRequest++ : -1;
  }
  int requestGameInfo(const QString& game, QObject*, const QVariant&, const QString&)
  {
    mw::note("nexus game info " + game);
    return sendRequests ? nextRequest++ : -1;
  }
  // the games Nexus has no page for
  QStringList withoutPage;
  QString getGameURL(const QString& game) const
  {
    if (withoutPage.contains(game)) {
      return {};
    }
    return "https://www.nexusmods.com/" + game.toLower();
  }
  QString getModURL(int modID, const QString& game) const
  {
    return getGameURL(game) + "/mods/" + QString::number(modID);
  }
  static bool parseCurrentNexusFileName(const QString&, QString&, int&, QString&,
                                        int* = nullptr)
  {
    return false;
  }

signals:
  void requestNXMDownload(const QString& url);
  void nxmDownloadURLsAvailable(QString gameName, int modID, int fileID, QVariant userData,
                                QVariant resultData, int requestID);
  void needLogin();
  void nxmApiV2Available(QVariant userData, QVariant resultData, int requestID);
  void nxmEndorsementToggled(QString gameName, int modID, QVariant userData,
                             QVariant resultData, int requestID);
  void nxmRequestFailed(QString gameName, int modID, int fileID, QVariant userData,
                        int requestID, int errorCode, const QString& errorMessage);
  void requestsChanged(const APIStats& stats, const APIUserAccount& user);
  void requestsPaused(const QDateTime& until);
};

// ==== the core's managers and lists

class DirectoryRefreshProgress : public QObject
{
  Q_OBJECT

public:
  bool done   = true;
  int percent = 100;
  bool finished() const { return done; }
  int percentDone() const { return percent; }
};

class DirectoryRefresher : public QObject
{
  Q_OBJECT

public:
  static void reloadOrigin(MOShared::DirectoryEntry*, int originID)
  {
    mw::note(QString("reload origin %1").arg(originID));
  }

signals:
  void progress(const DirectoryRefreshProgress* p);
  void error(const QString& error);
};

class DownloadManager : public QObject
{
  Q_OBJECT

public:
  QString outputDirectory;
  bool inProgress = false;

  QString getOutputDirectory() const { return outputDirectory; }
  bool downloadsInProgressNoPause() const { return inProgress; }
  bool downloadsInProgress() const { return inProgress; }
  void setOutputDirectory(const QString& dir, bool = true)
  {
    outputDirectory = dir;
    mw::note("downloads in " + dir);
  }
  // a free name in the downloads folder, as the real one gives with rename
  QString getDownloadFileName(const QString& baseName, bool rename = false) const
  {
    return rename ? outputDirectory + "/renamed " + baseName : baseName;
  }
  void markUninstalled(const QString& name) { mw::note("download uninstalled " + name); }
  void pauseAll() { mw::note("downloads paused"); }
  void setShowHidden(bool show) { mw::note(QString("downloads hidden shown %1").arg(show)); }
  void startDownloadURLs(const QStringList& urls) { mw::note("download " + urls.join(",")); }

signals:
  void showMessage(const QString& message);
};

class InstallationManager : public QObject
{
  Q_OBJECT

public:
  bool running = false;
  bool isRunning() const { return running; }
  void setModsDirectory(const QString& dir) { mw::note("installer mods " + dir); }
  void setDownloadDirectory(const QString& dir) { mw::note("installer downloads " + dir); }

  // what an earlier run left behind: merges stopped half way, old versions a Replace kept
  std::vector<InstallSlots::MergeLeftover> merges;
  QStringList replaced, replacedOlder;
  bool leftoverResult = true;
  std::vector<InstallSlots::MergeLeftover> mergeLeftovers() const { return merges; }
  bool finishMerge(const InstallSlots::MergeLeftover& l)
  {
    mw::note("finish merge " + l.mod);
    return leftoverResult;
  }
  bool undoMerge(const InstallSlots::MergeLeftover& l)
  {
    mw::note("undo merge " + l.mod);
    return leftoverResult;
  }
  QStringList replacedLeftovers(QStringList* older = nullptr) const
  {
    if (older != nullptr) {
      *older = replacedOlder;
    }
    return replaced;
  }
  bool restoreLeftover(const QString& aside)
  {
    mw::note("restore leftover " + aside);
    return leftoverResult;
  }
  bool discardLeftover(const QString& aside)
  {
    mw::note("discard leftover " + aside);
    return leftoverResult;
  }
  QStringList getSupportedExtensions() const { return {"zip", "7z", "rar"}; }

signals:
  void modReplaced(const QString& name);
};

class ModList : public QObject
{
  Q_OBJECT

public:
  enum EColumn
  {
    COL_NAME,
    COL_CONFLICTFLAGS,
    COL_FLAGS,
    COL_CONTENT,
    COL_CATEGORY,
    COL_MODID,
    COL_GAME,
    COL_VERSION,
    COL_INSTALLTIME,
    COL_PRIORITY,
    COL_NOTES,

    COL_LASTCOLUMN = COL_NOTES,
  };

  // the real list is a model: its rows are the mods
  QModelIndex index(int, int) const { return {}; }
  // names the list has without a mod behind them
  QStringList gone;
  QStringList allMods() const
  {
    QStringList names = gone;
    for (unsigned int i = 0; i < ModInfo::getNumMods(); ++i) {
      names << ModInfo::getByIndex(i)->name();
    }
    return names;
  }
  void notifyChange(int rowStart, int = -1)
  {
    mw::note(QString("modlist change %1").arg(rowStart));
  }

signals:
  void showMessage(const QString& message);
  void modRenamed(const QString& oldName, const QString& newName);
  void modUninstalled(const QString& fileName);
  void fileMoved(const QString& relativePath, const QString& oldOriginName,
                 const QString& newOriginName);
  void modPrioritiesChanged(const QModelIndexList& indices) const;
  void modStatesChanged(const QModelIndexList& indices) const;
};

class PluginList : public QObject
{
  Q_OBJECT

public:
  QStringList names;
  QStringList pluginNames() const { return names; }
  MOBase::IPluginList::PluginStates state(const QString& name) const
  {
    return names.contains(name, Qt::CaseInsensitive) ? MOBase::IPluginList::STATE_ACTIVE
                                                     : MOBase::IPluginList::STATE_MISSING;
  }
};

class SelfUpdater : public QObject
{
  Q_OBJECT

public:
  struct ReleaseInfo
  {
    QString tag;
    QString name;
    QString body;
  };
  std::vector<ReleaseInfo> releases;
  static QString revampedVersionString() { return QStringLiteral("1.1.0-test"); }
  static UpdateChannel buildChannel() { return UpdateChannel::Stable; }
  std::vector<ReleaseInfo> newerReleases() const { return releases; }

signals:
  void updateAvailable();
};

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
  static UILocker& instance()
  {
    static UILocker locker;
    return locker;
  }
  bool isLocked = false;
  bool locked() const { return isLocked; }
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
    WaitForRefresh = 0x04,
  };
  using WaitFlags = QFlags<WaitFlag>;

  // what run() answers
  static inline Results result = Completed;
  QString title;
  ProcessRunner& setFromExecutable(const Executable& exe)
  {
    title = exe.title();
    return *this;
  }
  ProcessRunner& setWaitForCompletion(WaitFlags flags = NoFlags,
                                      UILocker::Reasons = UILocker::LockUI)
  {
    mw::note(QString("wait flags %1").arg(flags.toInt()));
    return *this;
  }
  Results run()
  {
    mw::note("run " + title);
    return result;
  }
};

// an instance as the manager lists it: what Instance reads from its ini is kept here,
// by folder
namespace mw
{
struct InstanceData
{
  QString name;
  QString game;
  QString identifier;
  bool active    = false;
  bool hasPlugin = true;
};
inline std::map<QString, InstanceData> instances;
// the game plugin an instance with hasPlugin has (set by the test)
inline MOBase::IPluginGame* instanceGame = nullptr;
}  // namespace mw

class Instance
{
public:
  Instance(QString dir, bool portable, QString = {}) : m_dir(dir), m_portable(portable) {}
  bool readFromIni() { return mw::instances.contains(m_dir); }
  const mw::InstanceData data() const
  {
    const auto found = mw::instances.find(m_dir);
    return found == mw::instances.end() ? mw::InstanceData{} : found->second;
  }
  QString displayName() const
  {
    const QString name = data().name;
    return name.isEmpty() ? QFileInfo(m_dir).fileName() : name;
  }
  QString gameName() const { return data().game; }
  QString instanceIdentifier() const { return data().identifier; }
  QString iniPath() const { return QDir(m_dir).filePath("ModOrganizer.ini"); }
  QString commandLineIdentifier() const
  {
    const auto id = instanceIdentifier();
    return id.isEmpty() && isPortable() ? QStringLiteral("portable/") : id;
  }
  QString directory() const { return m_dir; }
  bool isPortable() const { return m_portable; }
  bool isActive() const { return data().active; }

private:
  QString m_dir;
  bool m_portable;
};

class InstanceManager
{
public:
  static InstanceManager& singleton()
  {
    static InstanceManager m;
    return m;
  }
  bool allowed = true;
  QString globalRoot;
  std::vector<QString> globalPaths, portablePaths;
  bool allowedToChangeInstance() const { return allowed; }
  void setCurrentInstance(const QString& name) { mw::note("instance " + name); }
  void setCurrentInstance(const Instance& i) { mw::note("instance " + i.directory()); }
  std::unique_ptr<Instance> currentInstance() const
  {
    for (const auto& [dir, data] : mw::instances) {
      if (data.active) {
        return std::make_unique<Instance>(dir, false);
      }
    }
    return nullptr;
  }
  QString globalInstancesRootPath() const { return globalRoot; }
  std::vector<QString> globalInstancePaths() const { return globalPaths; }
  std::vector<QString> portableInstancePaths() const { return portablePaths; }
  MOBase::IPluginGame* gamePluginForDirectory(const QString& dir, const PluginContainer& pc) const
  {
    const auto found = mw::instances.find(dir);
    if (found == mw::instances.end() || !found->second.hasPlugin) {
      return nullptr;
    }
    (void)pc;
    return found->second.hasPlugin ? mw::instanceGame : nullptr;
  }
};

// ==== the core

class OrganizerCore : public QObject
{
  Q_OBJECT

  // ModInfo makes the mods through its friend the core
  friend class ModInfo;

public:
  OrganizerCore(Settings& s, PluginContainer& c) : m_settings(s), m_container(c) {}

  MOBase::IPluginGame* game                = nullptr;
  MOShared::DirectoryEntry* directory      = nullptr;
  Profile* profile                         = nullptr;
  IUserInterface* ui                       = nullptr;
  ExecutablesList executables;
  ModList mods;
  PluginList plugins;
  DownloadManager downloads;
  InstallationManager installer;
  DirectoryRefresher refresher;
  SelfUpdater selfUpdater;
  boost::signals2::signal<bool(const QString&)> aboutToRun;
  std::function<void(const QString&)> collectionHandler, wabbajackHandler;
  std::function<bool(const QString&)> collectionClaims, wabbajackClaims;

  Settings& settings() const { return m_settings; }
  PluginContainer& pluginContainer() const { return m_container; }
  GameFeatures& gameFeatures() const { return m_container.gameFeatures(); }
  MOBase::IPluginGame const* managedGame() const { return game; }
  MOShared::DirectoryEntry* directoryStructure() const { return directory; }
  Profile* currentProfile() const { return profile; }
  ExecutablesList* executablesList() { return &executables; }
  ModList* modList() { return &mods; }
  PluginList* pluginList() { return &plugins; }
  DownloadManager* downloadManager() { return &downloads; }
  InstallationManager* installationManager() { return &installer; }
  DirectoryRefresher* directoryRefresher() { return &refresher; }
  SelfUpdater* updater() { return &selfUpdater; }
  ProcessRunner processRunner() { return ProcessRunner(); }
  static inline MOBase::VersionInfo version{1, 1, 0};
  MOBase::VersionInfo getVersion() const { return version; }
  // the crash dumps' folder (none unless a test sets it)
  static inline std::wstring dumpPath;
  static std::wstring getGlobalCoreDumpPath() { return dumpPath; }

  void setUserInterface(IUserInterface* u)
  {
    ui = u;
    mw::note(u ? "ui set" : "ui cleared");
  }
  void setCollectionHandler(std::function<void(const QString&)> f) { collectionHandler = f; }
  void setWabbajackHandler(std::function<void(const QString&)> f) { wabbajackHandler = f; }
  void setCollectionClaims(std::function<bool(const QString&)> f) { collectionClaims = f; }
  void setWabbajackClaims(std::function<bool(const QString&)> f) { wabbajackClaims = f; }
  boost::signals2::connection onAboutToRun(const std::function<bool(const QString&)>& f)
  {
    return aboutToRun.connect(f);
  }

  void refresh(bool saveChanges = true) { mw::note(QString("refresh %1").arg(saveChanges)); }
  void refreshESPList(bool force = false) { mw::note(QString("refresh esp %1").arg(force)); }
  void refreshBSAList() { mw::note("refresh bsa"); }
  void refreshLists() { mw::note("refresh lists"); }
  void installArchives(const QStringList& paths, int priority = -1)
  {
    mw::note(QString("install archives %1 %2").arg(paths.join(",")).arg(priority));
  }
  bool saveCurrentLists()
  {
    mw::note("save lists");
    return true;
  }
  void savePluginList() { mw::note("save plugins"); }
  void waitForDirectoryRefresh() { mw::note("wait refresh"); }
  void setLogLevel(MOBase::log::Levels level)
  {
    mw::note(QString("log level %1").arg(static_cast<int>(level)));
  }
  void cycleDiagnostics() { mw::note("cycle diagnostics"); }
  void checkForUpdates() { mw::note("check updates"); }
  bool isArchivesInit() const { return archivesInit; }
  bool archivesInit = true;
  // what a test does when the profile is switched (the profile in use stays otherwise)
  std::function<void(const QString&)> onSetProfile;
  void setCurrentProfile(const QString& name, bool reload = false)
  {
    mw::note(QString("profile %1 %2").arg(name).arg(reload));
    if (onSetProfile) {
      onSetProfile(name);
    }
  }
  // the game plugin of a short name, as the real core looks it up
  MOBase::IPluginGame* getGame(const QString& name) const
  {
    for (MOBase::IPluginGame* g : m_container.games) {
      if (g != nullptr && g->gameShortName().compare(name, Qt::CaseInsensitive) == 0) {
        return g;
      }
    }
    return nullptr;
  }
  // the files of the virtual folder's top, for findFiles()
  QStringList files;
  QStringList findFiles(const QString&, const std::function<bool(const QString&)>& filter) const
  {
    QStringList found;
    for (const QString& f : files) {
      if (filter(f)) {
        found << f;
      }
    }
    return found;
  }
  ProcessRunner::Results waitAnswer = ProcessRunner::Completed;
  ProcessRunner::Results waitForAllUSVFSProcesses(UILocker::Reasons = UILocker::PreventExit)
  {
    mw::note("wait processes");
    return waitAnswer;
  }
  bool betaLaunchersRemoved = false;
  bool removedBetaLaunchers() const { return betaLaunchersRemoved; }
  bool deployedNow = false;
  bool deploymentInPlace() const { return deployedNow; }
  bool modFilesInGameFolder() const { return deployedNow; }
  bool giveBackDeploymentNow(QString* why)
  {
    mw::note("give back now");
    if (why != nullptr) {
      *why = QStringLiteral("still running");
    }
    return false;
  }

public slots:
  void downloadRequestedNXM(const QString& url) { mw::note("nxm " + url); }
  void nexusApi() { mw::note("nexus api asked"); }

signals:
  void directoryStructureReady();
  void refreshTriggered();
  void modInstalled(const QString& modName);
  void deploymentStateChanged(bool inPlace);

private:
  Settings& m_settings;
  PluginContainer& m_container;
};

// ==== the proxies of the lists (mainwindow.h names them; the views own them)

class ModListSortProxy : public QSortFilterProxyModel
{
  Q_OBJECT
};

class ModListByPriorityProxy : public QAbstractProxyModel
{
  Q_OBJECT
};

// ==== the form's own widgets (custom widgets of mainwindow.ui)

class ModListViewActions : public QObject
{
  Q_OBJECT

public:
  void installMod(const QString& archive = {}) const { mw::note("install mod " + archive); }
  void checkModsForUpdates() const { mw::note("check mods for updates"); }
  void checkModsForUpdates(const QModelIndexList& indices) const
  {
    mw::note(QString("check mods for updates %1").arg(indices.size()));
  }
  void displayModInformation(const QString& name) const { mw::note("mod information " + name); }
  void displayModInformation(ModInfo::Ptr mod, unsigned int index, ModInfoTabIDs tab) const
  {
    mw::note(QString("mod information %1 %2 %3")
                 .arg(mod ? mod->name() : QString())
                 .arg(index)
                 .arg(static_cast<int>(tab)));
  }

signals:
  void overwriteCleared() const;
  void originModified(int originID) const;
};

class ModListView : public QTreeView
{
  Q_OBJECT

public:
  explicit ModListView(QWidget* parent = nullptr) : QTreeView(parent) {}

  ModListViewActions m_actions;
  ModListViewActions& actions() const { return const_cast<ModListViewActions&>(m_actions); }
  void setup(OrganizerCore&, CategoryFactory&, QWidget*, Ui::MainWindow*)
  {
    mw::note("modlist setup");
  }
  void refresh() { mw::note("modlist refresh"); }
  void refreshFilters() { mw::note("modlist filters"); }
  void invalidateFilter() { mw::note("modlist invalidate"); }
  void updateModCount() { mw::note("modlist count"); }
  void restoreState(const Settings&) { mw::note("modlist restore"); }
  void saveState(Settings&) const { mw::note("modlist save"); }
};

class PluginListView : public QTreeView
{
  Q_OBJECT

public:
  explicit PluginListView(QWidget* parent = nullptr) : QTreeView(parent) {}
  std::function<void()> backupCreate, backupRestore;
  void setup(OrganizerCore&, QWidget*, Ui::MainWindow*) { mw::note("pluginlist setup"); }
  void setBackupActions(std::function<void()> create, std::function<void()> restore)
  {
    backupCreate  = std::move(create);
    backupRestore = std::move(restore);
  }
  void updatePluginCount() { mw::note("pluginlist count"); }

public slots:
  void onSortButtonClicked() { mw::note("pluginlist sort"); }
};

class StatusBar : public QStatusBar
{
  Q_OBJECT

public:
  explicit StatusBar(QWidget* parent = nullptr) : QStatusBar(parent) {}
  int progress           = -1;
  bool notifications     = false;
  bool updateAvailable   = false;
  void setup(Ui::MainWindow*, const Settings&) { mw::note("statusbar setup"); }
  void setNotifications(bool b) { notifications = b; }
  void setProgress(int percent) { progress = percent; }
  void setUpdateAvailable(bool b) { updateAvailable = b; }
  bool deployed = false;
  void setDeployed(bool b) { deployed = b; }
  QAction* giveBackAction() const { return m_giveBack; }
  QAction* m_giveBack = new QAction(this);
  void updateNormalMessage(OrganizerCore&) { mw::note("statusbar message"); }
  void checkSettings(const Settings&) { mw::note("statusbar settings"); }

public slots:
  void setAPI(const APIStats&, const APIUserAccount& user)
  {
    mw::note("statusbar api " + user.name());
  }
};

class DownloadListHeader : public QHeaderView
{
  Q_OBJECT

public:
  explicit DownloadListHeader(QWidget* parent = nullptr)
      : QHeaderView(Qt::Horizontal, parent)
  {}
  void compactSections() { mw::note("download columns compacted"); }
  void ensureReadableSections() { mw::note("download columns readable"); }
};

class DownloadListView : public QTreeView
{
  Q_OBJECT

public:
  explicit DownloadListView(QWidget* parent = nullptr) : QTreeView(parent)
  {
    setHeader(new DownloadListHeader(this));
  }
};

class DownloadList
{
public:
  enum EColumn
  {
    COL_NAME = 0,
    COL_STATUS,
    COL_SIZE,
    COL_FILETIME,
    COL_MODNAME,
    COL_VERSION,
    COL_ID,
    COL_SOURCEGAME,
    COL_COUNT
  };
};

// ==== the tabs and panels MainWindow makes

class DataTab : public QObject
{
  Q_OBJECT

public:
  // the window's tab
  static inline DataTab* last = nullptr;
  DataTab(OrganizerCore&, PluginContainer&, QWidget*, Ui::MainWindow*)
  {
    last = this;
    mw::note("data tab");
  }
  void saveState(Settings&) const { mw::note("data tab save"); }
  void restoreState(Settings&) { mw::note("data tab restore"); }
  void activated() { mw::note("data tab activated"); }
  void updateTree() { mw::note("data tab tree"); }

signals:
  void executablesChanged();
  void originModified(int originID);
  void displayModInformation(ModInfo::Ptr m, unsigned int i, ModInfoTabIDs tab);
};

class DownloadsTab : public QObject
{
  Q_OBJECT

public:
  DownloadsTab(OrganizerCore&, Ui::MainWindow*) { mw::note("downloads tab"); }
  void update() { mw::note("downloads tab update"); }
};

class SavesTab : public QObject
{
  Q_OBJECT

public:
  // the window's tab
  static inline SavesTab* last = nullptr;
  SavesTab(QWidget*, OrganizerCore&, Ui::MainWindow*)
  {
    last = this;
    mw::note("saves tab");
  }
  QDir savesDir;
  QDir currentSavesDir() const { return savesDir; }
  void refreshSaveList() { mw::note("saves refresh"); }
  void stopMonitorSaves() { mw::note("saves unwatched"); }
};

class QPushButton;
class FluentDashboard : public QObject
{
  Q_OBJECT

public:
  FluentDashboard(Ui::MainWindow*, OrganizerCore&, QWidget* window) : QObject(window)
  {
    mw::note("dashboard");
  }
  std::function<QDir()> savesDirectory;
  void setSavesDirectory(std::function<QDir()> provider) { savesDirectory = provider; }
  void retranslate() { mw::note("dashboard retranslated"); }
  // "Deployed" next to Run while a real deployment is in place
  void setDeployed(bool inPlace) { mw::note(inPlace ? "dashboard deployed" : "dashboard not deployed"); }
  QPushButton* deployedButton() const { return m_deployed.get(); }
  std::unique_ptr<QPushButton> m_deployed = std::make_unique<QPushButton>();
};

// ==== the windows

class MessageDialog
{
public:
  static inline QStringList shown;
  static void showMessage(const QString& text, QWidget*, bool = true) { shown << text; }
};

class AboutDialog : public QDialog
{
  Q_OBJECT

public:
  explicit AboutDialog(const QString& version, QWidget* parent = nullptr, bool = false)
      : QDialog(parent)
  {
    mw::note("about " + version);
  }
  int exec() override
  {
    mw::note("about exec");
    return Rejected;
  }
  static void showAboutQt(QWidget*) { mw::note("about Qt"); }
};

class CategoriesDialog : public QDialog
{
  Q_OBJECT

public:
  static inline int answer = Rejected;
  explicit CategoriesDialog(QWidget* parent = nullptr) : QDialog(parent) {}
  int exec() override
  {
    mw::note("categories exec");
    return answer;
  }
  void commitChanges() { mw::note("categories saved"); }
  void setNexusRequest(int requestID) { mw::note(QString("categories request %1").arg(requestID)); }
};

class ProfilesDialog : public QDialog
{
  Q_OBJECT

public:
  static inline std::optional<QString> selection;
  static inline bool activeChanged = false;
  // what the user does in it (makes or removes profiles)
  static inline std::function<void()> onExec;
  ProfilesDialog(const QString& name, OrganizerCore&, QWidget* parent = nullptr)
      : QDialog(parent)
  {
    mw::note("profiles " + name);
  }
  int exec() override
  {
    mw::note("profiles exec");
    if (onExec) {
      onExec();
    }
    return Accepted;
  }
  std::optional<QString> selectedProfile() const { return selection; }
  bool activeProfileChanged() const { return activeChanged; }
};

class EditExecutablesDialog : public QDialog
{
  Q_OBJECT

public:
  static inline int answer = Rejected;
  // what the user does in it, and whether it throws
  static inline std::function<void()> onExec;
  static inline bool fails = false;
  EditExecutablesDialog(OrganizerCore&, int selection = -1, QWidget* parent = nullptr)
      : QDialog(parent)
  {
    mw::note(QString("executables %1").arg(selection));
  }
  int exec() override
  {
    mw::note("executables exec");
    if (fails) {
      throw std::runtime_error("broken programs");
    }
    if (onExec) {
      onExec();
    }
    return answer;
  }
};

class SettingsDialog : public QDialog
{
  Q_OBJECT

public:
  static inline int answer = Rejected;
  static inline bool restart = false;
  static inline ExitFlags exit = Exit::None;
  // what the user changes in it
  static inline std::function<void(Settings&)> onExec;
  SettingsDialog(PluginContainer*, Settings& s, QWidget* parent = nullptr)
      : QDialog(parent), m_settings(s)
  {}
  int exec() override
  {
    mw::note("settings exec");
    if (onExec) {
      onExec(m_settings);
    }
    return answer;
  }
  bool restartConfirmed() const { return restart; }
  ExitFlags exitNeeded() const { return exit; }

private:
  Settings& m_settings;
};

class ProblemsDialog : public QDialog
{
  Q_OBJECT

public:
  explicit ProblemsDialog(PluginContainer const&, QWidget* parent = nullptr) : QDialog(parent)
  {}
  // the user picks "manage Overwrite" while it is open
  static inline bool askOverwrite = false;
  int exec() override
  {
    mw::note("problems exec");
    if (askOverwrite) {
      emit manageOverwriteRequested();
    }
    return result();
  }

signals:
  void manageOverwriteRequested();
};

class InstanceManagerDialog : public QDialog
{
  Q_OBJECT

public:
  static inline bool switchAnswer = false;
  explicit InstanceManagerDialog(PluginContainer&, QWidget* parent = nullptr) : QDialog(parent)
  {}
  int exec() override
  {
    mw::note("instances exec");
    return Rejected;
  }
  static bool confirmSwitch(QWidget*, const Instance& to)
  {
    mw::note("confirm switch " + to.displayName());
    return switchAnswer;
  }
};

class CreateInstanceDialog : public QDialog
{
  Q_OBJECT

public:
  CreateInstanceDialog(const PluginContainer&, Settings*, QWidget* parent = nullptr)
      : QDialog(parent)
  {}
};

class ListDialog : public QDialog
{
  Q_OBJECT

public:
  explicit ListDialog(QWidget* parent = nullptr) : QDialog(parent) {}
  QStringList choices;
  QString choice;
  void setChoices(QStringList c) { choices = c; }
  QString getChoice() const { return choice; }
};

class OverwriteInfoDialog : public QDialog
{
  Q_OBJECT

public:
  explicit OverwriteInfoDialog(ModInfo::Ptr, QWidget* parent = nullptr) : QDialog(parent) {}
  void setModInfo(ModInfo::Ptr) {}
};

class PreviewDialog : public QDialog
{
  Q_OBJECT

public:
  explicit PreviewDialog(const QString& fileName, QWidget* parent = nullptr) : QDialog(parent)
  {
    mw::note("preview " + fileName);
  }
  void addVariant(const QString&, QWidget* widget) { widget->setParent(this); ++variants; }
  int numVariants() const { return variants; }
  int variants = 0;
};

class UpdateNoticeDialog : public QDialog
{
  Q_OBJECT

public:
  template <class Releases>
  UpdateNoticeDialog(QWidget* parent, Settings&, const QString& version, const Releases&)
      : QDialog(parent)
  {
    mw::note("update notice " + version);
  }
};

class CollectionDialog : public QDialog
{
  Q_OBJECT

public:
  static inline std::optional<Collections::CollectionLink> asked;
  CollectionDialog(OrganizerCore&, const Collections::CollectionLink& link,
                   QWidget* parent = nullptr)
      : QDialog(parent), m_link(link)
  {
    mw::note("collection " + link.slug);
  }
  static std::optional<Collections::CollectionLink> askLink(QWidget*)
  {
    mw::note("collection asked");
    return asked;
  }
  bool claims(const QString&) const { return false; }
  Collections::CollectionLink m_link;
  bool waiting = false, running = false, pauseAnswer = true;
  const Collections::CollectionLink& link() const { return m_link; }
  bool isWaiting() const { return waiting; }
  bool isRunning() const { return running; }
  bool askToPause(QWidget*, const QString& action)
  {
    mw::note("collection pause " + action);
    if (whilePausing) {
      whilePausing();
    }
    return pauseAnswer;
  }
  std::function<void()> whilePausing;
  void setAutoStart(bool b) { mw::note(QString("collection autostart %1").arg(b)); }
  void setUpdateFrom(int revision) { mw::note(QString("collection update from %1").arg(revision)); }
  std::function<void(const QString&, int)> openUpdate;
  std::function<bool(const QString&)> switchProfile;
  std::function<void()> runLoot;
  void setOpenUpdate(std::function<void(const QString&, int)> f) { openUpdate = f; }
  void setSwitchProfile(std::function<bool(const QString&)> f) { switchProfile = f; }
  void setRunLoot(std::function<void()> f) { runLoot = f; }
};

class CollectionSession
{
public:
  struct Unfinished
  {
    QString link;
    QString name;
    QString statePath;
    int done  = 0;
    int total = 0;
  };
  static inline QString pending;
  static inline std::optional<Unfinished> unfinished;
  static QString takePendingCollection() { return std::exchange(pending, {}); }
  static std::optional<Unfinished> findUnfinished() { return unfinished; }
  static void stopOfferingResume(const QString& path) { mw::note("stop resume " + path); }
};

class CollectionBrowser : public QDialog
{
  Q_OBJECT

public:
  struct Game
  {
    QString domain;
    QString name;
  };
  // what the last browser was given: the games' domains, those that install here, and
  // what choosing a collection calls
  static inline QStringList games, domains;
  static inline std::function<void(const QString&)> open;
  CollectionBrowser(std::vector<Game> given, const QStringList& instanceDomains,
                    std::function<void(const QString&)> f, QWidget* parent)
      : QDialog(parent)
  {
    mw::note(QString("collection browser %1").arg(given.size()));
    games.clear();
    for (const Game& g : given) {
      games << g.domain;
    }
    domains = instanceDomains;
    open    = std::move(f);
  }
};

class WabbajackDialog : public QDialog
{
  Q_OBJECT

public:
  static inline QString resume, asked;
  WabbajackDialog(OrganizerCore&, const QString& path, QWidget* anchor = nullptr)
      : QDialog(anchor), m_path(path)
  {
    mw::note("wabbajack " + path);
  }
  static QString resumeList() { return resume; }
  static QString askFile(QWidget*)
  {
    mw::note("wabbajack asked");
    return asked;
  }
  bool claimNxm(const QString&) { return false; }
  QString path() const { return m_path; }
  bool hasQuestion() const { return false; }
  void stopInstallAndWait() { mw::note("wabbajack stopped"); }
  bool installing = false, runningNow = false;
  int modals = 0;
  bool isInstalling() const { return installing; }
  bool isRunning() const { return runningNow; }
  bool hasModalOpen() const { return modals > 0; }

private:
  QString m_path;
};

namespace Wabbajack
{
class ListBrowser : public QDialog
{
  Q_OBJECT

public:
  // what the last gallery was given
  static inline QString downloads;
  static inline std::function<void(const QString&)> open;
  static inline std::function<bool(const QString&)> inUse;
  ListBrowser(std::vector<MOBase::IPluginGame*>, const MOBase::IPluginGame*,
              const QString& folder, std::function<void(const QString&)> o,
              std::function<bool(const QString&)> u, QWidget* parent)
      : QDialog(parent)
  {
    mw::note("wabbajack browser");
    downloads = folder;
    open      = std::move(o);
    inUse     = std::move(u);
  }
};

inline bool manualSteps = false;
inline int manualReminder = 0;
inline void showListNotice(QWidget*, OrganizerCore&) { mw::note("wabbajack notice"); }
inline bool hasManualSteps(OrganizerCore&) { return manualSteps; }
inline void showManualSteps(QWidget*, OrganizerCore&) { mw::note("wabbajack steps"); }
inline int manualFilesReminder(OrganizerCore&) { return manualReminder; }
}  // namespace Wabbajack

class ScriptExtenderSetup
{
public:
  static QString displayName(const MOBase::ScriptExtender& extender)
  {
    return extender.BinaryName();
  }
  static void fitHeight(QDialog&, int) {}
  static bool isLoader(const QString& path, const MOBase::ScriptExtender& extender)
  {
    return QFileInfo(path).fileName().compare(extender.loaderName(), Qt::CaseInsensitive) == 0;
  }
};

namespace RevampedGuide
{
using Action = std::function<void(const QString& id)>;
// what the open guide's buttons call
inline Action lastAction;
// the game's own page, when it has one
inline QString topicOfGame;
inline const QString FirstSteps    = QStringLiteral("first-steps");
inline const QString SettingsTopic = QStringLiteral("settings");
inline void show(QWidget*, const QString& topic = {}, const Action& action = {},
                 const QString& = {})
{
  mw::note("guide " + topic);
  lastAction = action;
}
inline QString gameTopic(const MOBase::IPluginGame*) { return topicOfGame; }
inline void applyWhatsThis(Ui::MainWindow*) { mw::note("whats this"); }
}  // namespace RevampedGuide

class BorderlessWindow
{
public:
  static inline bool on = false, available = false;
  static bool supported(const MOBase::IPluginGame*) { return available; }
  static bool enabled(OrganizerCore&) { return on; }
  static void setEnabled(OrganizerCore&, bool enabled) { on = enabled; }
};

namespace Nolvus
{
inline bool keepsNxmHandler = false;
inline bool skipsNxmRegistration(const QString&) { return keepsNxmHandler; }
}  // namespace Nolvus

class ModListContextMenu
{
public:
  static void populateAllModsMenu(QMenu*, ModListView*) { mw::note("all mods menu"); }
  static void populateAddToListMenu(QMenu*, ModListView*) { mw::note("add to list menu"); }
};

class ModListGlobalContextMenu : public QMenu
{
  Q_OBJECT

public:
  template <class... Actions>
  ModListGlobalContextMenu(OrganizerCore&, ModListView*, QWidget* parent, Actions... actions)
      : QMenu(parent)
  {
    (m_actions.push_back(actions), ...);
  }
  std::vector<std::function<void()>> m_actions;
};

namespace env
{
class Shortcut
{
public:
  enum Locations
  {
    None = 0,
    Desktop,
    StartMenu
  };
  Shortcut() = default;
  explicit Shortcut(const Executable& exe) : m_name(exe.title()) {}
  static inline std::set<std::pair<QString, int>> made;
  bool exists(Locations loc) const { return made.contains({m_name, loc}); }
  bool toggle(Locations loc)
  {
    mw::note(QString("shortcut %1 %2").arg(m_name).arg(loc));
    if (!made.erase({m_name, loc})) {
      made.insert({m_name, loc});
    }
    return true;
  }

private:
  QString m_name;
};
}  // namespace env

