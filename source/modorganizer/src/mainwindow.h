/*
Copyright (C) 2012 Sebastian Herbord. All rights reserved.

This file is part of Mod Organizer.

Mod Organizer is free software: you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation, either version 3 of the License, or
(at your option) any later version.

Mod Organizer is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with Mod Organizer.  If not, see <http://www.gnu.org/licenses/>.
*/

#ifndef MAINWINDOW_H
#define MAINWINDOW_H

#include "bsafolder.h"
#include "delayedfilewriter.h"
#include "errorcodes.h"
#include "imoinfo.h"
#include "iplugingame.h"  //namespace MOBase { class IPluginGame; }
#include "iuserinterface.h"
#include "modinfo.h"
#include "modlistbypriorityproxy.h"
#include "modlistsortproxy.h"
#include "plugincontainer.h"  //class PluginContainer;
#include "shared/fileregisterfwd.h"
#include <log.h>

class Executable;
class CategoryFactory;
class OrganizerCore;
class FilterList;
class FluentDashboard;
class DataTab;
class DownloadsTab;
class SavesTab;
class QDialog;
class QLabel;

class PluginListSortProxy;
namespace BSA
{
class Archive;
}

namespace MOBase
{
class IPluginModPage;
}
namespace MOBase
{
class IPluginTool;
}

namespace MOShared
{
class DirectoryEntry;
}

#include <QByteArray>
#include <QDir>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QFutureWatcher>
#include <QHeaderView>
#include <QList>
#include <QMainWindow>
#include <QMargins>
#include <QObject>
#include <QPointer>
#include <QPersistentModelIndex>
#include <QProcess>
#include <QString>
#include <QStringList>
#include <QTime>
#include <QTimer>
#include <QToolButton>
#include <QVariant>
#include <Qt>
#include <QtConcurrent/QtConcurrentRun>

class QAction;
class QAbstractItemModel;
class QDateTime;
class QEvent;
class QFile;
class QListWidgetItem;
class QMenu;
class QModelIndex;
class QPoint;
class QProgressDialog;
class QTranslator;
class QTreeWidgetItem;
class QUrl;
class CollectionDialog;
class WabbajackDialog;
namespace Wabbajack
{
class ListBrowser;
}
class QWidget;

#ifndef Q_MOC_RUN
#include <boost/signals2.hpp>
#endif

// Sigh - just for HANDLE
#define WIN32_LEAN_AND_MEAN
#include <Windows.h>

#include <functional>
#include <set>
#include <string>
#include <vector>

namespace Ui
{
class MainWindow;
}

class Settings;

class MainWindow : public QMainWindow, public IUserInterface
{
  Q_OBJECT

  friend class OrganizerProxy;

public:
  // before the first web view: Mod information's Nexus page, LOOT's report
  static void prepareWebEngine();

  explicit MainWindow(Settings& settings, OrganizerCore& organizerCore,
                      PluginContainer& pluginContainer, QWidget* parent = 0);
  ~MainWindow();

  void processUpdates();

  QMainWindow* mainWindow() override;

  void updateBSAList(const QStringList& defaultArchives,
                     const QStringList& activeArchives);

  void saveArchiveList();

  void installTranslator(const QString& name);

  void displayModInformation(ModInfo::Ptr modInfo, unsigned int modIndex,
                             ModInfoTabIDs tabID) override;

  bool canExit();
  void onBeforeClose();

  virtual bool closeWindow();
  virtual void setWindowEnabled(bool enabled);

  virtual MOBase::DelayedFileWriterBase& archivesWriter() override
  {
    return m_ArchiveListWriter;
  }

public slots:
  void refresherProgress(const DirectoryRefreshProgress* p);
  void requestRestartFromPlugin();
  // loads the current profile again, as switching to another and back does
  bool reloadProfileFromPlugin();

signals:
  /**
   * @brief emitted when the selected style changes
   */
  void styleChanged(const QString& styleFile);

  void checkForProblemsDone();

protected:
  void showEvent(QShowEvent* event) override;
  void paintEvent(QPaintEvent* event) override;
  void closeEvent(QCloseEvent* event) override;
  bool eventFilter(QObject* obj, QEvent* event) override;
  void dragEnterEvent(QDragEnterEvent* event) override;
  void dropEvent(QDropEvent* event) override;
  void dragMoveEvent(QDragMoveEvent* event) override;
  void dragLeaveEvent(QDragLeaveEvent* event) override;

private slots:
  void on_actionChange_Game_triggered();

private:
  // update data tab and schedule a problem check after a directory
  // structure update
  //
  void onDirectoryStructureChanged();

  void cleanup();

  void setupToolbar();
  void setupActionMenu(QAction* a);
  void createHelpMenu();
  void configureEldenRingHelp();
  void showEldenRingGuide();
  void updateRunButton();
  QString gameGuideTitle(const MOBase::IPluginGame* game) const;
  void createEndorseMenu();
  void updateShortcutActionIcons();

  void updatePinnedExecutables();
  // invokable: the Settings dialog changes the toolbar through these, which
  // also reset the buttons' fixed sizes and the notification badge
  Q_INVOKABLE void setToolbarSize(const QSize& s);
  Q_INVOKABLE void setToolbarButtonStyle(Qt::ToolButtonStyle s);
  void stabilizeToolbarButtonGeometry(bool recapture);

  // Fluent v4 layer, see fluentmainwindow.cpp
  enum class RunState
  {
    Idle,
    Mounting,
    Starting,
    Running
  };

  static bool usesFluentMica();
  void setupFluentLayout();
  void updateMoreActionsMenu();
  void setRunState(RunState state);
  void waitForRunningProcess();
  void applyFluentToolbarDefaults(const QSize& iconSize);
  void setupFluentCommandBar();
  // the instances to switch to, by game, with the manager and New instance
  void fillInstanceSwitchMenu(QMenu* menu);
  void applyFluentActionIcons();
  static QIcon fluentToolIcon(const QString& name);
  QIcon fluentNotificationIcon(std::size_t count) const;
  QToolButton* m_moreActionsButton = nullptr;
  FluentDashboard* m_fluentDashboard = nullptr;
  QAction* m_fluentOverflowAction     = nullptr;
  // the command bar's Endorse button, shown until the user decides
  QAction* m_endorseBarAction         = nullptr;
  RunState m_runState              = RunState::Idle;
  // the core outlives the window: the run state callback goes with it
  boost::signals2::scoped_connection m_aboutToRunConnection;

  bool m_toolbarButtonGeometryInitialized = false;
  QMargins m_toolbarContentsMargins;
  int m_toolbarLayoutSpacing = -1;

  void registerModPage(MOBase::IPluginModPage* modPage);
  bool registerNexusPage(const QString& gameName);
  void registerPluginTool(MOBase::IPluginTool* tool, QString name = QString(),
                          QMenu* menu = nullptr);

  void updateToolbarMenu();
  void updateToolMenu();
  void updateModPageMenu();
  void updateViewMenu();

  // MO2 Revamped: Nexus collections; a link (nxm:// or the website's) opens
  // the collection's window, one at a time
  void openCollection(const QString& link, bool autoStart = false, int updateFrom = -1);
  void askForCollection();
  void askForWabbajackList();
  void checkGameFiles();
  void browseWabbajackLists();
  void openWabbajackList(const QString& path);
  // opens m_WabbajackPending once no question of the list's window is up
  void openPendingWabbajackList();
  void browseCollections();
  // the collection a new instance was made for, once its first start is done
  void openPendingCollection(int idleChecks = 0);
  // MO2 Revamped: tells the user once about a crash dump the last run left
  void noticeLastCrash(int tries = 0);
  // a new instance without mods: offers the guide's first steps, once
  void offerFirstSteps(int ticks = 0, int idle = 0);
  bool selectProfileByName(const QString& name);

  QMenu* createPopupMenu() override;
  void activateSelectedProfile();

  bool refreshProfiles(bool selectProfile = true);
  // after the Profiles dialog: shows `target` in the rebuilt profile box; the
  // profile in use is only reloaded when another one was chosen or the dialog
  // changed its settings
  void selectProfileAfterDialog(const QString& target, bool activeChanged);
  void refreshExecutablesList();

  bool modifyExecutablesDialog(int selection);

  // remove invalid category-references from mods
  void fixCategories();

  bool extractProgress(QProgressDialog& extractProgress, int percentage,
                       std::string fileName);
  // the paths of the archives of a row of the archives list: a mod's row
  // stands for all of its archives
  QStringList archivePaths(const QTreeWidgetItem* item) const;

  // Performs checks, sets the m_NumberOfProblems and signals checkForProblemsDone().
  void checkForProblemsImpl();

  static void setupNetworkProxy(bool activate);
  void activateProxy(bool activate);

  bool createBackup(const QString& filePath, const QDateTime& time, bool removeOld = true);
  bool backUpBeforeRestore(const QStringList& files);
  void syncCategoriesWhenReady();
  void requestCategories(bool automatic);
  void applyCachedNexusCategories();

  void offerReplacedModsRecovery();
  void offerMergeRecovery();

  // MO2 Revamped: once per instance, when the script extender is installed
  // and Run starts something else: offers to start the game through it
  void offerScriptExtenderLaunch();

  // the programs the mods bring, added to the list next to Run
  void listNewPrograms();
  bool m_ScriptExtenderOffered      = false;
  bool m_RootModEnabled = false;  // a mod with a Root folder was switched on
  bool m_ScriptExtenderOfferPending = false;
  QString queryRestore(const QString& filePath);
  void createProfileBackup(bool includeModList, bool includePluginOrder);
  void createPluginOrderBackup();
  void restorePluginOrderBackup();
  void createModListBackup();
  void restoreModListBackup();
  void deleteProfileModListBackup();
  void deleteProfileLoadOrderBackup();

  QMenu* createModListOptionsMenu();
  QMenu* openFolderMenu();

  void dropLocalFile(const QUrl& url, const QString& outputDir, bool move);
  // MO2 Revamped: whether Windows drag and drop can work in this thread (OLE
  // in a single-threaded apartment, same integrity as Explorer), in the log
  void logDragDropState();
  // MO2 Revamped: "Drop to add to Downloads" over the downloads while
  // archives from Explorer are dragged there (see drophint.h)
  QPointer<class DropHintOverlay> m_downloadsDropHint;
  bool m_dragHasArchives = false;
  void updateDownloadsDropHint(const QPoint& globalPos);
  // all the dragged local files are archives an installer takes; anyLocal
  // says whether there is one (web links aren't)
  bool droppableArchives(const class QMimeData* data, bool* anyLocal) const;

  void toggleRevampedEndorseState();

  void updateSortButton();

  // update info
  struct NxmUpdateInfoData
  {
    QString game;
    std::set<ModInfo::Ptr> finalMods;
  };
  void finishUpdateInfo(const NxmUpdateInfoData& data);

private:
  static const char* PATTERN_BACKUP_GLOB;
  static const char* PATTERN_BACKUP_REGEX;
  static const char* PATTERN_BACKUP_DATE;

private:
  Ui::MainWindow* ui;

  bool m_WasVisible;
  bool m_FirstPaint;  bool m_ToolMenuDirty;
  QDialog* m_FilterOptionsDialog = nullptr;

  // the update notice while it is open, see showUpdateNotice()
  QPointer<QDialog> m_UpdateNotice;
  QPointer<CollectionDialog> m_CollectionDialog;
  QPointer<WabbajackDialog> m_WabbajackDialog;
  // the list to open once the open list's window has no question up, see
  // openWabbajackList()
  QString m_WabbajackPending;
  QPointer<Wabbajack::ListBrowser> m_WabbajackBrowser;
  // Only the latest request may open a deferred notice.
  quint64 m_UpdateNoticeRequest = 0;
  // the Update command as it is without an update, to put back
  QString m_UpdateActionText, m_UpdateActionTip;
  bool m_UpdateShown = false;
  void applyUpdateActionTexts();

  // the status bar and the Update command no longer show an update
  void clearUpdateAvailable();

  // opens the update notice once no other window waits for an answer; with
  // onlyIfNotSkipped, not for the release the user skipped
  void showUpdateNotice(bool onlyIfNotSkipped);
  QLabel* m_FilterDialogTitle = nullptr;
  QLabel* m_FilterDialogDescription = nullptr;

  // last separator on the toolbar, used to add spacer for right-alignment and
  // as an insert point for executables
  QAction* m_linksSeparator;

  std::unique_ptr<DataTab> m_DataTab;
  std::unique_ptr<DownloadsTab> m_DownloadsTab;
  std::unique_ptr<SavesTab> m_SavesTab;

  int m_OldProfileIndex;
  // Only the window's own request may update the catalogue. The editor
  // receives the same signal, but owns a separate, cancellable draft.
  int m_categoryImportRequest = -1;
  bool m_categoryImportAutomatic = false;
  bool m_categorySyncAttempted = false;
  QString m_categoryImportDomain;

  QStringList m_DefaultArchives;

  int m_OldExecutableIndex;

  CategoryFactory& m_CategoryFactory;

  QTimer m_CheckBSATimer;
  QTimer m_SaveMetaTimer;
  QTimer m_UpdateProblemsTimer;
  // one Data tab refresh for a burst of mods switched on or off
  QTimer m_DataTabFollowTimer;

  QFuture<void> m_MetaSave;

  OrganizerCore& m_OrganizerCore;
  PluginContainer& m_PluginContainer;

  QByteArray m_ArchiveListHash;

  MOBase::DelayedFileWriter m_ArchiveListWriter;

  QAction* m_LinkToolbar;
  QAction* m_LinkDesktop;
  QAction* m_LinkStartMenu;

  std::atomic<std::size_t> m_NumberOfProblems;
  // MO2 Revamped: the problems of the Python plugins, counted on the interface
  // thread before the worker counts the others
  std::atomic<std::size_t> m_ProxiedProblems{0};
  std::atomic<bool> m_ProblemsCheckRequired;
  std::mutex m_CheckForProblemsMutex;
  // MO2 Revamped: the checks still running, waited for in cleanup()
  QList<QFuture<void>> m_ProblemChecks;

  Executable* getSelectedExecutable();

private slots:
  void updateWindowTitle(const APIUserAccount& user);
  void showMessage(const QString& message);
  void showError(const QString& message);

  // main window actions
  void issueTriggered();
  void revampedRepositoryTriggered();
  void gameSupportTriggered();
  void extractBSATriggered(const QStringList& archivePaths);

  void refreshProfile_activated();

  void linkToolbar();
  void linkDesktop();
  void linkMenu();

  void languageChange(const QString& newLanguage);

  // nexus related
  void updateAvailable();

  void actionEndorseMO();
  void actionWontEndorseMO();
  // MO2 Revamped: the checks before an endorsement request, and the request
  bool revampedEndorsementBlocked(bool endorse);
  void sendRevampedEndorsement(bool endorse);

  void originModified(int originID);

  void modInstalled(const QString& modName);

  void importCategories(bool);

  void refreshNexusCategories(CategoriesDialog* dialog);
  void categoriesSaved();

  // update info
  void nxmUpdateInfoAvailable(QString gameName, QVariant userData, QVariant resultData,
                              int requestID);

  void nxmEndorsementsAvailable(QVariant userData, QVariant resultData, int);
  void nxmUpdatesAvailable(QString gameName, int modID, QVariant userData,
                           QVariant resultData, int requestID);
  void nxmModInfoAvailable(QString gameName, int modID, QVariant userData,
                           QVariant resultData, int requestID);
  void nxmEndorsementToggled(QString, int, QVariant, QVariant resultData, int);
  void nxmTrackedModsAvailable(QVariant userData, QVariant resultData, int);
  void nxmDownloadURLs(QString, int modID, int fileID, QVariant userData,
                       QVariant resultData, int requestID);
  void nxmGameInfoAvailable(QString gameName, QVariant, QVariant resultData, int);
  void nxmRequestFailed(QString gameName, int modID, int fileID, QVariant userData,
                        int requestID, int errorCode, const QString& errorString);

  void modRenamed(const QString& oldName, const QString& newName);
  void modRemoved(const QString& fileName);

  void openInstanceFolder();
  void openInstallFolder();
  void openPluginsFolder();
  void openStylesheetsFolder();
  void openDownloadsFolder();
  void openModsFolder();
  void openProfileFolder();
  void openIniFolder();
  void openGameFolder();
  void openMyGamesFolder();
  QDir myGamesFolder() const;
  void startExeAction();

  void checkBSAList();

  // Only visually update the problems icon.
  void updateProblemsButton();

  // Queue a problem check to allow collapsing of multiple requests in short amount of
  // time.
  void scheduleCheckForProblems();

  // Perform the actual problem check in another thread.
  QFuture<void> checkForProblemsAsync();

  void saveModMetas();

  void updateStyle(const QString& style);

  void resizeLists(bool pluginListCustom);

  void fileMoved(const QString& filePath, const QString& oldOriginName,
                 const QString& newOriginName);

  /**
   * @brief allow columns in mod list and plugin list to be resized
   */
  void allowListResize();

  void toolBar_customContextMenuRequested(const QPoint& point);
  void removeFromToolbar(QAction* action);

  void about();

  void resetActionIcons();

private slots:  // ui slots
  // actions
  void on_actionAdd_Profile_triggered();
  void on_actionInstallMod_triggered();
  void on_action_Refresh_triggered();
  void on_actionModify_Executables_triggered();
  void on_actionNexus_triggered();
  void on_actionNotifications_triggered();
  void on_actionSettings_triggered();
  void on_actionUpdate_triggered();
  void on_actionStatusBarToggle_triggered();
  void on_actionToolBarSmallIcons_triggered();
  void on_actionToolBarMediumIcons_triggered();
  void on_actionToolBarLargeIcons_triggered();
  void on_actionToolBarIconsOnly_triggered();
  void on_actionToolBarTextOnly_triggered();
  void on_actionToolBarIconsAndText_triggered();
  void on_actionViewLog_triggered();

  void on_centralWidget_customContextMenuRequested(const QPoint& pos);
  void on_bsaList_customContextMenuRequested(const QPoint& pos);
  void on_executablesListBox_currentIndexChanged(int index);
  void on_profileBox_currentIndexChanged(int index);
  void launchSelectedExecutable();
  void on_tabWidget_currentChanged(int index);

  void on_displayCategoriesBtn_toggled(bool checked);
  void on_showHiddenBox_toggled(bool checked);
  void on_bsaList_itemChanged(QTreeWidgetItem* item, int column);

  void on_managedArchiveLabel_linkHovered(const QString& link);

  void onPluginRegistrationChanged();

  void storeSettings();
  void readSettings();

  void setupModList();
};

#endif  // MAINWINDOW_H
