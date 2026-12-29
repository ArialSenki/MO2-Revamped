#include "organizercore.h"
#include "../../revamped/wine/qtstartup.h"
#include <QUrl>
#include "testerevents.h"
#include "nolvus.h"
#include "collectionmanifest.h"
#include <QDateTime>
#include <QElapsedTimer>
#include <QStorageInfo>
#include <QTextDocument>
#include <QTextDocumentFragment>
#include "categoriesdialog.h"
#include "delayedfilewriter.h"
#include "deployengine.h"
#include "deploymentapi.h"
#include "gamearchives.h"
#include "directoryrefresher.h"
#include "eldenringsavesettings.h"
#include "env.h"
#include "envfs.h"
#include "envmodule.h"
#include "filedialogmemory.h"
#include "filesystemutilities.h"
#include "guessedvalue.h"
#include "imodinterface.h"
#include "imoinfo.h"
#include "installationdecisions.h"
#include "instancemanager.h"
#include "iplugingame.h"
#include "iuserinterface.h"
#include "messagedialog.h"
#include "modlistsortproxy.h"
#include "modrepositoryfileinfo.h"
#include "nexusinterface.h"
#include "nxmaccessmanager.h"
#include "plugincontainer.h"
#include "previewdialog.h"
#include "profile.h"
#include "shared/appconfig.h"
#include "shared/directoryentry.h"
#include "shared/fileregister.h"
#include "shared/fileentry.h"
#include "shared/filesorigin.h"
#include "shared/util.h"
#include "spawn.h"
#include "syncoverwritedialog.h"
#include "virtualfiletree.h"
#include <dataarchives.h>
#include <ipluginmodpage.h>
#include <localsavegames.h>
#include <questionboxmemory.h>
#include <report.h>
#include <scopeguard.h>
#include <scriptextender.h>
#include <usvfs.h>
#include <utility.h>

#include <QApplication>
#include <QBuffer>
#include <QCoreApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QInputDialog>
#include <QMessageBox>
#include <QNetworkInterface>
#include <QProcess>
#include <QScopeGuard>
#include <QTimer>
#include <QUrl>
#include <QWidget>
#include <QThread>

#include "wabbajackinstance.h"

#include <QtDebug>
#include <QtGlobal>  // for qUtf8Printable, etc

#include <Psapi.h>
#include <Shlobj.h>
#include <tchar.h>  // for _tcsicmp
#include <tlhelp32.h>

#include <limits.h>
#include <stddef.h>
#include <string.h>  // for memset, wcsrchr

#include <boost/algorithm/string/predicate.hpp>
#include <exception>
#include <functional>
#include <memory>
#include <set>
#include <string>  //for wstring
#include <tuple>
#include <utility>

#include "bs_archive.h"

#include "organizerproxy.h"

using namespace MOShared;
using namespace MOBase;

static env::CoreDumpTypes g_coreDumpType = env::CoreDumpTypes::Mini;

template <typename InputIterator>
QStringList toStringList(InputIterator current, InputIterator end)
{
  QStringList result;
  for (; current != end; ++current) {
    result.append(*current);
  }
  return result;
}

static std::optional<bool> vfsProgramsRunning();

OrganizerCore::OrganizerCore(Settings& settings)
    : m_UserInterface(nullptr), m_PluginContainer(nullptr), m_GamePlugin(nullptr),
      m_CurrentProfile(nullptr), m_Settings(settings),
      m_Updater(&NexusInterface::instance()), m_ModListHost(*this),
      m_ModList(m_ModListHost, this),
      m_PluginListHost(*this), m_PluginList(m_PluginListHost, this),
      m_DirectoryRefresher(new DirectoryRefresher(this, settings.refreshThreadCount())),
      m_DirectoryStructure(new DirectoryEntry(L"data", nullptr, 0)),
      m_VirtualFileTree([this]() {
        return VirtualFileTree::makeTree(m_DirectoryStructure, m_VirtualFileTreeValid);
      }),
      m_DownloadHost(*this), m_InstallHost(*this),
      m_DownloadManager(&m_DownloadHost, this), m_InstallationManager(&m_InstallHost),
      m_DirectoryUpdate(false),
      m_ArchivesInit(false),
      m_PluginListsWriter(std::bind(&OrganizerCore::savePluginList, this))
{
  env::setHandleCloserThreadCount(settings.refreshThreadCount());
  // MO2 Revamped: a Nolvus instance lists Nolvus' archives too, read-only
  m_DownloadManager.setReadOnlySources(Nolvus::archiveSources(m_Settings.filename()));
  m_DownloadManager.setOutputDirectory(m_Settings.paths().downloads(), false);

  NexusInterface::instance().setCacheDirectory(m_Settings.paths().cache());

  m_InstallationManager.setModsDirectory(m_Settings.paths().mods());
  m_InstallationManager.setDownloadDirectory(m_Settings.paths().downloads());

  connect(&m_DownloadManager, SIGNAL(downloadSpeed(QString, int)), this,
          SLOT(downloadSpeed(QString, int)));
  // requests dropped at the rate limit: the pending downloads and the ones fetching
  // information don't stay that way
  connect(&NexusInterface::instance(), &NexusInterface::nxmRequestDropped,
          &m_DownloadManager, &DownloadManager::nxmRequestFailed);
  connect(m_DirectoryRefresher.get(), &DirectoryRefresher::refreshed, this,
          &OrganizerCore::onDirectoryRefreshed);
  connect(m_DirectoryRefresher.get(), &DirectoryRefresher::refreshFailed, this,
          &OrganizerCore::onDirectoryRefreshFailed);

  connect(&m_ModList, SIGNAL(removeOrigin(QString)), this, SLOT(removeOrigin(QString)));
  connect(&m_ModList, &ModList::modStatesChanged, [=] {
    currentProfile()->writeModlist();
  });
  connect(&m_ModList, &ModList::modPrioritiesChanged, [this](auto&& indexes) {
    modPrioritiesChanged(indexes);
  });

  connect(NexusInterface::instance().getAccessManager(),
          SIGNAL(validateSuccessful(bool)), this, SLOT(loginSuccessful(bool)));
  connect(NexusInterface::instance().getAccessManager(),
          SIGNAL(validateFailed(QString)), this, SLOT(loginFailed(QString)));

  // This seems awfully imperative
  connect(this, SIGNAL(managedGameChanged(MOBase::IPluginGame const*)), &m_Settings,
          SLOT(managedGameChanged(MOBase::IPluginGame const*)));
  connect(this, SIGNAL(managedGameChanged(MOBase::IPluginGame const*)),
          &m_DownloadManager, SLOT(managedGameChanged(MOBase::IPluginGame const*)));
  connect(&m_PluginList, &PluginList::writePluginsList, &m_PluginListsWriter,
          &DelayedFileWriterBase::write);
  // MO2 Revamped: while mods wait for their plugins to be switched on, and after
  // a failed refresh (the lists aren't saved then), the plugins the user switches
  // on or off by hand are remembered and stay as they were left
  connect(&m_PluginList, &PluginList::userToggledPlugins, this,
          [this](const QStringList& names, bool enabled) {
            const bool remember = !m_ActivateAfterRefresh.isEmpty() || m_LastRefreshFailed;
            const QString profile =
                m_CurrentProfile != nullptr ? m_CurrentProfile->name() : QString();
            if (remember && profile != m_HandProfile) {
              clearHandToggles();
              m_HandProfile = profile;
            }
            for (const QString& name : names) {
              const QString lower = name.toLower();
              if (enabled) {
                m_HandDisabled.remove(lower);
                if (remember) {
                  m_HandEnabled.insert(lower);
                }
              } else {
                m_HandEnabled.remove(lower);
                if (remember) {
                  m_HandDisabled.insert(lower);
                }
              }
            }
          });

  // make directory refresher run in a separate thread
  m_RefresherThread.start();
  m_DirectoryRefresher->moveToThread(&m_RefresherThread);

  // MO2 Revamped: tied to the core: the settings outlive it (plugins are
  // unloaded after it), and a setting changed then called into the freed core
  connect(&settings.plugins(), &PluginSettings::pluginSettingChanged, this,
          [this](auto const&... args) {
            m_PluginSettingChanged(args...);
          });

  // MO2 Revamped: the Root files' launch decisions and copies, in MO2's log
  RootCopy::setLogger([](bool warning, const QString& message) {
    if (warning) {
      log::warn("{}", message);
    } else {
      log::info("{}", message);
    }
  });
  m_RootCopyTimer = new QTimer(this);
  m_RootCopyTimer->setInterval(5000);
  connect(m_RootCopyTimer, &QTimer::timeout, this, [this] {
    restoreRootCopies();
  });

  // MO2 Revamped: a real deployment's watch (deploymentapi.h)
  m_DeployTimer = new QTimer(this);
  m_DeployTimer->setInterval(2000);
  connect(m_DeployTimer, &QTimer::timeout, this, [this] {
    watchDeployment();
  });
}

OrganizerCore::~OrganizerCore()
{
  // MO2 Revamped: the game folder as it was; if a program still runs in the
  // VFS, the next start restores it. When the last program ended within 3 s
  // of its start (a loader handing over to the game), the rest of the grace
  // window (at most 15 s) is waited for the game to show up in the VFS; then,
  // or right away otherwise, the VFS list decides alone
  if (RootCopy::anyManifest(rootCopyBase()) && m_RootRunGrace.isValid() &&
      RootCopy::endedWithin(m_RootLastRun, 3000)) {
    while (m_RootRunGrace.elapsed() < 15000 &&
           !RootCopy::programsRunning(0, m_RootRunHandles, -1, 0, [] {
             return vfsProgramsRunning();
           })) {
      ::Sleep(250);
    }
  }
  if (!restoreRootCopies(true)) {
    log::warn("root copy: files copied into the game folder stay until the next "
              "start, a program still runs or uses them");
  }
  // MO2 Revamped: a game Steam is starting for a deployment counts too
  if (!m_DeployState.isEmpty()) {
    registerDeployedPrograms();
  }
  restoreDeployments();
  for (HANDLE h : m_RootRunHandles) {
    ::CloseHandle(h);
  }
  m_RootRunHandles.clear();
  if (m_RootLastRun != nullptr) {
    ::CloseHandle(m_RootLastRun);
    m_RootLastRun = nullptr;
  }

  log::debug("exit: core: game folder restored");
  m_RefresherThread.exit();
  m_RefresherThread.wait();

  if (m_StructureDeleter.joinable()) {
    m_StructureDeleter.join();
  }
  log::debug("exit: core: refresher stopped");

  saveCurrentProfile();

  // profile has to be cleaned up before the modinfo-buffer is cleared
  m_CurrentProfile.reset();
  log::debug("exit: core: profile saved");

  ModInfo::clear();
  m_ModListHost.setProfile(nullptr);
  //  NexusInterface::instance()->cleanup();
  log::debug("exit: core: mods cleared");

  // MO2 Revamped: when MO2 is closing, the process ends right after this; the
  // system frees the structure's memory at once, where freeing its entries one
  // by one held the exit ~0.5 s with a Nolvus list (~550,000 files). A core
  // replaced inside the process (a restart during setup) still frees it
  if (ModOrganizerCanCloseNow()) {
    m_DirectoryStructure = nullptr;
  } else {
    delete m_DirectoryStructure;
  }
  log::debug("exit: core: files structure released");
}

void OrganizerCore::storeSettings()
{
  if (m_CurrentProfile != nullptr) {
    m_Settings.game().setSelectedProfileName(m_CurrentProfile->name());
  }

  m_ExecutablesList.store(m_Settings);

  FileDialogMemory::save(m_Settings);

  const auto result = m_Settings.sync();

  if (result != QSettings::NoError) {
    QString reason;

    if (result == QSettings::AccessError) {
      reason = tr("File is write protected");
      // cov-exclude-begin: Settings::sync() gives a format error as no error, and QSettings has no other status
    } else if (result == QSettings::FormatError) {
      reason = tr("Invalid file format (probably a bug)");
    } else {
      reason = tr("Unknown error %1").arg(result);
    }
    // cov-exclude-end

    QMessageBox::critical(
        qApp->activeWindow(), tr("Failed to write settings"),
        tr("An error occurred trying to write back MO2 settings to %1: %2")
            .arg(m_Settings.filename(), reason));
  }
}

void OrganizerCore::updateExecutablesList()
{
  if (m_PluginContainer == nullptr) {
    log::error("can't update executables list now");
    return;
  }

  m_ExecutablesList.load(managedGame(), m_Settings);

  // the entries the me3 and Mod Engine 2 betas added (both are gone) leave
  // the instances that still have them
  for (const QString title : {QStringLiteral("me3 (beta)"), QStringLiteral("Mod Engine 2 (beta)")}) {
    if (m_ExecutablesList.titleExists(title)) {
      m_ExecutablesList.remove(title);
      m_RemovedBetaLaunchers = true;
    }
  }

  // Elden Ring and Nightreign run their mods from MO2 alone: me3, Mod Engine 2
  // (and its launchmod scripts) and Seamless Co-op's launchers have no part
  // in it any more, so their entries leave too, however they were added.
  // Seamless Co-op runs from its MO2 mod with the game.
  if (EldenRingSaveSettings::supports(managedGame())) {
    static const QStringList retired = {
        QStringLiteral("me3.exe"),           QStringLiteral("me3-launcher.exe"),
        QStringLiteral("modengine2_launcher.exe"), QStringLiteral("ersc_launcher.exe"),
        QStringLiteral("launch_elden_ring_seamlesscoop.exe"),
        QStringLiteral("nrsc_launcher.exe")};
    QStringList titles;
    for (const auto& exe : m_ExecutablesList) {
      const QString name = exe.binaryInfo().fileName().toLower();
      const bool script = name.startsWith(QStringLiteral("launchmod")) &&
                          (name.endsWith(QStringLiteral(".bat")) ||
                           name.endsWith(QStringLiteral(".cmd")));
      if (retired.contains(name) || script) {
        titles.push_back(exe.title());
      }
    }
    for (const auto& title : titles) {
      log::info("removing the retired launcher '{}' from the executables", title);
      m_ExecutablesList.remove(title);
      m_RemovedBetaLaunchers = true;
    }
  }
}

void OrganizerCore::updateModInfoFromDisc()
{
  ModInfo::updateFromDisc(m_Settings.paths().mods(), *this,
                          m_Settings.interface().displayForeign(),
                          m_Settings.refreshThreadCount());
}

void OrganizerCore::setUserInterface(IUserInterface* ui)
{
  storeSettings();

  m_UserInterface = ui;

  QWidget* w = nullptr;
  if (m_UserInterface) {
    w = m_UserInterface->mainWindow();
  }

  m_InstallationManager.setParentWidget(w);
  m_Updater.setUserInterface(w);
  m_UILocker.setUserInterface(w);
  m_DownloadManager.setParentWidget(w);

  // MO2 Revamped: a restore on start that left files is told once there's a window
  showRootConflictNotice();
  showDeployNotice();

  checkForUpdates();
}

void OrganizerCore::checkForUpdates()
{
  // this currently wouldn't work reliably if the ui isn't initialized yet to
  // display the result
  if (m_UserInterface != nullptr) {
    m_Updater.testForUpdate(m_Settings);
  }
}

void OrganizerCore::connectPlugins(PluginContainer* container)
{
  m_PluginContainer = container;
  m_Updater.setPluginContainer(m_PluginContainer);
  m_InstallHost.setPluginContainer(m_PluginContainer);
  m_DownloadManager.setPluginContainer(m_PluginContainer);
  m_ModListHost.setPluginContainer(m_PluginContainer);

  if (!m_GameName.isEmpty()) {
    m_GamePlugin = m_PluginContainer->game(m_GameName);
    emit managedGameChanged(m_GamePlugin);
  }

  connect(m_PluginContainer, &PluginContainer::pluginEnabled, this,
          [this](IPlugin* plugin) {
            m_PluginEnabled(plugin);
          });
  connect(m_PluginContainer, &PluginContainer::pluginDisabled, this,
          [this](IPlugin* plugin) {
            m_PluginDisabled(plugin);
          });

  connect(&m_PluginContainer->gameFeatures(), &GameFeatures::modDataContentUpdated, this,
          [this](ModDataContent const* contentFeature) {
            if (contentFeature) {
              m_Contents = ModDataContentHolder(contentFeature->getAllContents());
            } else {
              m_Contents = ModDataContentHolder();
            }
          });
}

void OrganizerCore::setManagedGame(MOBase::IPluginGame* game)
{
  m_GameName   = game->gameName();
  m_GamePlugin = game;
  qApp->setProperty("managed_game", QVariant::fromValue(m_GamePlugin));
  emit managedGameChanged(m_GamePlugin);
}

Settings& OrganizerCore::settings()
{
  return m_Settings;
}

bool OrganizerCore::nexusApi(bool retry)
{
  auto* accessManager = NexusInterface::instance().getAccessManager();

  if ((accessManager->validateAttempted() || accessManager->validated()) && !retry) {
    // previous attempt, maybe even successful
    return false;
  } else {
    // MO2 Revamped: the Nexus sign-in (OAuth) or the API key
    if (accessManager->startStoredCheck()) {
      // credentials stored or user entered them manually
      log::debug("attempt to verify nexus credentials");
      return true;
    } else {
      // no credentials stored and user didn't enter them
      accessManager->refuseValidation();
      return false;
    }
  }
}

void OrganizerCore::setCollectionHandler(std::function<void(const QString&)> handler)
{
  m_CollectionHandler = std::move(handler);
  if (m_CollectionHandler) {
    const QStringList pending = m_PendingCollections;
    m_PendingCollections.clear();
    for (const QString& url : pending) {
      m_CollectionHandler(url);
    }
  }
}

void OrganizerCore::requestCollection(const QString& url)
{
  log::debug("collection requested: {}", url.section(QLatin1Char('?'), 0, 0));
  if (m_CollectionHandler) {
    m_CollectionHandler(url);
  } else {
    m_PendingCollections.append(url);
  }
}

void OrganizerCore::setWabbajackHandler(std::function<void(const QString&)> handler)
{
  m_WabbajackHandler = std::move(handler);
  if (m_WabbajackHandler) {
    const QStringList pending = m_PendingWabbajackLists;
    m_PendingWabbajackLists.clear();
    for (const QString& path : pending) {
      m_WabbajackHandler(path);
    }
  }
}

void OrganizerCore::setWabbajackClaims(std::function<bool(const QString&)> claims)
{
  m_WabbajackClaims = std::move(claims);
}

void OrganizerCore::requestWabbajackList(const QString& path)
{
  log::debug("wabbajack list requested: {}", path);
  if (m_WabbajackHandler) {
    m_WabbajackHandler(path);
  } else {
    m_PendingWabbajackLists.append(path);
  }
}

void OrganizerCore::downloadRequestedNXM(const QString& url)
{
  if (mo2r::wine::nativeWine() && !qEnvironmentVariableIsEmpty("STEAM_COMPAT_DATA_PATH")) {
    const auto domain = QUrl(url).host();
    const auto* game = managedGame();
    if (!game || domain.isEmpty() ||
        (domain.compare(game->gameNexusName(), Qt::CaseInsensitive) != 0 &&
         domain.compare(game->gameShortName(), Qt::CaseInsensitive) != 0)) {
      log::warn("Rejected Nexus link for another game in this Proton prefix");
      MessageDialog::showMessage(tr("This link belongs to a different game. Open its instance first."),
                                 qApp->activeWindow(), true);
      return;
    }
    log::info("Linux Nexus link accepted for {}", game->gameNexusName());
  }
  // MO2 Revamped: a collection opens its window; it isn't a file to download
  if (Collections::isCollectionNxmLink(url)) {
    requestCollection(url);
    return;
  }

  // MO2 Revamped: without the link's key and expiry
  log::debug("NXM download requested");
  // MO2 Revamped: a file a Wabbajack list waits for goes to its folder
  if (m_WabbajackClaims && m_WabbajackClaims(url)) {
    log::debug("taken by the Wabbajack list's downloads");
    return;
  }
  // MO2 Revamped: offline the sign-in it would wait for never happens, and
  // without an account Nexus would still be asked about the file
  if (m_Settings.network().offlineMode()) {
    MessageDialog::showMessage(
        tr("Offline mode is on, so nothing was downloaded. Turn it off in "
           "Settings and click the download on Nexus again."),
        qApp->activeWindow(), true);
    return;
  }
  if (nexusApi()) {
    m_PendingDownloads.append(url);
  } else {
    const bool claimed = m_CollectionClaims && m_CollectionClaims(url);
    m_DownloadManager.addNXMDownload(url, !claimed);
  }
}

void OrganizerCore::setCollectionClaims(std::function<bool(const QString&)> claims)
{
  m_CollectionClaims = std::move(claims);
}

void OrganizerCore::profileCreated(MOBase::IProfile* profile)
{
  m_ProfileCreated(profile);
}

void OrganizerCore::profileRenamed(MOBase::IProfile* profile, QString const& oldName,
                                   QString const& newName)
{
  m_ProfileRenamed(profile, oldName, newName);
}

void OrganizerCore::profileRemoved(QString const& profileName)
{
  m_ProfileRemoved(profileName);
}

// MO2 Revamped: a mod named like one of MO2's own origins ("data", a secondary data
// folder, "Overwrite") is left out of the file structure; looked up by its name,
// the game's origin (or Overwrite's) would be found and changed instead
static bool ownsOriginName(const ModInfo::Ptr& mod)
{
  return mod->isOverwrite() || !ModInfo::isReservedModName(mod->internalName());
}

void OrganizerCore::removeOrigin(const QString& name)
{
  // a mod removed before the structure knew it (or after a refresh dropped it);
  // only regular mods are removed, so a reserved name is never their own origin
  if (ModInfo::isReservedModName(name) ||
      !m_DirectoryStructure->originExists(ToWString(name))) {
    refreshLists();
    return;
  }

  FilesOrigin& origin = m_DirectoryStructure->getOriginByName(ToWString(name));
  origin.enable(false);
  refreshLists();
}

void OrganizerCore::downloadSpeed(const QString& serverName, int bytesPerSecond)
{
  m_Settings.network().setDownloadSpeed(serverName, bytesPerSecond);
}

InstallationManager* OrganizerCore::installationManager()
{
  return &m_InstallationManager;
}

bool OrganizerCore::createDirectory(const QString& path)
{
  if (!QDir(path).exists() && !QDir().mkpath(path)) {
    QMessageBox::critical(nullptr, QObject::tr("Error"),
                          QObject::tr("Failed to create \"%1\". Your user "
                                      "account probably lacks permission.")
                              .arg(QDir::toNativeSeparators(path)));
    return false;
  } else {
    return true;
  }
}

bool OrganizerCore::driveMissing(const QString& path)
{
  QString at = QFileInfo(path).absoluteFilePath();
  // MO2 Revamped: a network folder's root is its share (//server/share); going up past
  // it ended at the current drive's root, which is there
  if (at.startsWith(u"//")) {
    const QStringList parts = at.mid(2).split(u'/');
    return !QFileInfo::exists("//" + parts.value(0) + "/" + parts.value(1));
  }
  while (!QFileInfo::exists(at)) {
    const QString up = QFileInfo(at).absolutePath();
    if (up == at) {
      // the root itself isn't there
      return true;
    }
    at = up;
  }
  return false;
}

void OrganizerCore::downloadsDriveMissing()
{
  const QString folder = QDir::toNativeSeparators(m_Settings.paths().downloads());
  log::warn("the downloads folder '{}' is on a drive that isn't there", folder);

  QMessageBox box(QMessageBox::Warning, QObject::tr("Downloads folder unavailable"),
                  QObject::tr("The downloads folder \"%1\" is on a drive that isn't "
                              "there right now (unplugged, or a letter no longer "
                              "mapped).\n\nMod Organizer starts without it: your "
                              "downloads aren't listed and new ones can't be saved "
                              "until the drive is back or you choose another folder. "
                              "The folder set in Settings > Paths stays as it is.")
                      .arg(folder),
                  QMessageBox::Open | QMessageBox::Ignore);
  box.button(QMessageBox::Open)->setText(QObject::tr("Choose another folder…"));
  box.button(QMessageBox::Ignore)->setText(QObject::tr("Start without it"));
  box.setDefaultButton(QMessageBox::Ignore);
  if (box.exec() != QMessageBox::Open) {
    return;
  }

  const QString chosen = FileDialogMemory::getExistingDirectory(
      QStringLiteral("downloadsFolder"), nullptr,
      QObject::tr("Choose the downloads folder"), m_Settings.paths().base());
  if (chosen.isEmpty()) {
    return;
  }
  m_Settings.paths().setDownloads(chosen);
  log::info("downloads folder changed to '{}'", QDir::toNativeSeparators(chosen));
  m_DownloadManager.setOutputDirectory(m_Settings.paths().downloads(), false);
  m_InstallationManager.setDownloadDirectory(m_Settings.paths().downloads());
}

bool OrganizerCore::checkPathSymlinks()
{
  const bool hasSymlink = (QFileInfo(m_Settings.paths().profiles()).isSymLink() ||
                           QFileInfo(m_Settings.paths().mods()).isSymLink() ||
                           QFileInfo(m_Settings.paths().overwrite()).isSymLink());

  if (hasSymlink) {
    log::warn(
        "{}",
        QObject::tr(
            "One of the configured MO2 directories (profiles, mods, or overwrite) "
            "is on a path containing a symbolic (or other) link. This is likely to "
            "be incompatible with MO2's virtual filesystem."));

    return false;
  }

  return true;
}

bool OrganizerCore::bootstrap()
{
  const auto dirs = {m_Settings.paths().profiles(), m_Settings.paths().mods(),
                     m_Settings.paths().downloads(), m_Settings.paths().overwrite(),
                     QString::fromStdWString(getGlobalCoreDumpPath())};

  for (auto&& dir : dirs) {
    // MO2 Revamped: downloads on a drive that isn't there don't stop the start;
    // nothing is created for them (nowhere else either)
    if (dir == m_Settings.paths().downloads() && driveMissing(dir)) {
      downloadsDriveMissing();
      continue;
    }
    if (!createDirectory(dir)) {
      return false;
    }
  }

  if (!checkPathSymlinks()) {
    return false;
  }

  // MO2 Revamped: copies a crash left in the game folder come out first
  if (RootCopy::anyManifest(rootCopyBase())) {
    log::info("root copy: the last session left copies in the game folder, "
              "restoring it");
    restoreRootCopies();
  }

  // MO2 Revamped: and a deployment a crash left in place (deployengine.h)
  if (!Deploy::pendingStates(deployBase()).isEmpty()) {
    m_DeployNotice = restoreDeployments() ? DeployNotice::GivenBack : DeployNotice::Waiting;
    // a program from before the restart still runs on it: watched like one
    // this session started, so it goes back once that program closes, not
    // only when MO2 does
    const QStringList waiting = Deploy::pendingStates(deployBase());
    if (m_DeployNotice == DeployNotice::Waiting && !waiting.isEmpty() &&
        m_DeployTimer != nullptr) {
      m_DeployState = waiting.first();
      m_DeployIdle.invalidate();
      m_DeployTimer->start();
    }
  }

  if (!cycleDiagnostics()) {
    return false;  // cov-exclude: cycleDiagnostics() only ever returns true
  }

  // log if there are any dmp files
  const auto hasCrashDumps = !QDir(QString::fromStdWString(getGlobalCoreDumpPath()))
                                  .entryList({"*.dmp"}, QDir::Files)
                                  .empty();

  if (hasCrashDumps) {
    log::debug("there are crash dumps in '{}'",
               QString::fromStdWString(getGlobalCoreDumpPath()));
  }

  return true;
}

void OrganizerCore::createDefaultProfile()
{
  QString profilesPath = settings().paths().profiles();

  if (InstanceManager::singleton().isEldenRingOnlyPortableMode()) {
    QString selectedProfile =
        QString::fromStdWString(AppConfig::defaultProfileName());
    if (const auto savedProfile = settings().game().selectedProfileName()) {
      if (MOBase::validFileName(*savedProfile)) {
        selectedProfile = *savedProfile;
      }
    }

    const QString selectedProfilePath =
        QDir(profilesPath).filePath(selectedProfile);
    if (!QFileInfo(selectedProfilePath).isDir()) {
      Profile newProf(selectedProfile, managedGame(), gameFeatures(), false);
      m_ProfileCreated(&newProf);
    }
    return;
  }

  if (QDir(profilesPath).entryList(QDir::AllDirs | QDir::NoDotAndDotDot).size() == 0) {
    Profile newProf(QString::fromStdWString(AppConfig::defaultProfileName()),
                    managedGame(), gameFeatures(), false);

    m_ProfileCreated(&newProf);
  }
}

// MO2 Revamped: while the mods are being prepared for a program, the progress
// window keeps the event loop going, so another start (a click, a shortcut from
// LOOT or the desktop) came in and cleared the mappings half made: the program
// could run without part of the mods. That start is turned away, with a word.
// Only while the mappings are made: a plugin that starts a program before that
// (FNIS from Check FNIS, in onAboutToRun) still can
bool OrganizerCore::turnAwayWhilePreparing(const QString& program)
{
  if (!m_USVFS.isUpdatingMapping()) {
    return false;
  }
  log::warn("not starting {}: the mods are still being prepared for another program",
            program);
  MessageDialog::showMessage(
      tr("MO2 is still preparing the mods for the program that is starting, so %1 "
         "wasn't started. Wait until that program has started, then try again.")
          .arg(program),
      m_UserInterface != nullptr ? m_UserInterface->mainWindow() : nullptr, true);
  return true;
}

void OrganizerCore::prepareVFS()
{
  if (turnAwayWhilePreparing(QStringLiteral("LOOT"))) {
    throw UsvfsConnectorException("VFS mapping already in progress");
  }
  m_USVFS.updateMapping(fileMapping(m_CurrentProfile->name(), QString()));
}

void OrganizerCore::updateVFSParams(log::Levels logLevel,
                                    env::CoreDumpTypes coreDumpType,
                                    const QString& crashDumpsPath,
                                    std::chrono::seconds spawnDelay,
                                    QString executableBlacklist,
                                    const QStringList& skipFileSuffixes,
                                    const QStringList& skipDirectories)
{
  setGlobalCoreDumpType(coreDumpType);

  m_USVFS.updateParams(logLevel, coreDumpType, crashDumpsPath, spawnDelay,
                       executableBlacklist, skipFileSuffixes, skipDirectories);
}

void OrganizerCore::setLogLevel(log::Levels level)
{
  m_Settings.diagnostics().setLogLevel(level);

  updateVFSParams(
      m_Settings.diagnostics().logLevel(), m_Settings.diagnostics().coreDumpType(),
      QString::fromStdWString(getGlobalCoreDumpPath()),
      m_Settings.diagnostics().spawnDelay(), m_Settings.executablesBlacklist(),
      m_Settings.skipFileSuffixes(), m_Settings.skipDirectories());

  log::getDefault().setLevel(m_Settings.diagnostics().logLevel());
}

bool OrganizerCore::cycleDiagnostics()
{
  const auto maxDumps = settings().diagnostics().maxCoreDumps();
  const auto path     = QString::fromStdWString(getGlobalCoreDumpPath());

  if (maxDumps > 0) {
    const QFileInfoList dumps =
        QDir(path).entryInfoList({"*.dmp"}, QDir::Files,
                                 QDir::Time | QDir::Reversed);
    const qsizetype excess = dumps.size() > maxDumps ? dumps.size() - maxDumps : 0;
    for (qsizetype i = 0; i < excess; ++i) {
      QFile oldDump(dumps.at(i).absoluteFilePath());
      if (!oldDump.remove()) {
        log::warn("failed to remove old crash dump '{}': {}",
                  oldDump.fileName(), oldDump.errorString());
      }
    }
  }

  return true;
}

env::CoreDumpTypes OrganizerCore::getGlobalCoreDumpType()
{
  return g_coreDumpType;
}

void OrganizerCore::setGlobalCoreDumpType(env::CoreDumpTypes type)
{
  g_coreDumpType = type;
}

std::wstring OrganizerCore::getGlobalCoreDumpPath()
{
  if (qApp) {
    const auto dp = qApp->property("dataPath");
    if (!dp.isNull()) {
      return dp.toString().toStdWString() + L"/" + AppConfig::dumpsDir();
    }
  }

  return {};
}

void OrganizerCore::setCurrentProfile(const QString& profileName, bool reload)
{
  if (!reload && (m_CurrentProfile != nullptr) &&
      (profileName == m_CurrentProfile->name())) {
    return;
  }

  log::debug("selecting profile '{}'", profileName);
  if (m_CurrentProfile != nullptr) {
    m_ProfileSwitch.start();
  }

  QDir profileBaseDir(settings().paths().profiles());

  const auto subdirs = profileBaseDir.entryList(QDir::AllDirs | QDir::NoDotAndDotDot);

  QString profileDir;

  // the profile name may not have the correct case, which breaks other parts
  // of the ui like the profile combobox, which walks directories on its own
  //
  // find the real name with the correct case by walking the directories
  for (auto&& dirName : subdirs) {
    if (QString::compare(dirName, profileName, Qt::CaseInsensitive) == 0) {
      profileDir = profileBaseDir.absoluteFilePath(dirName);
      break;
    }
  }

  if (profileDir.isEmpty()) {
    log::error("profile '{}' does not exist", profileName);

    // selected profile doesn't exist. Ensure there is at least one profile,
    // then pick any one
    createDefaultProfile();

    profileDir = profileBaseDir.absoluteFilePath(
        profileBaseDir.entryList(QDir::AllDirs | QDir::NoDotAndDotDot).at(0));

    log::error("picked profile '{}' instead", QDir(profileDir).dirName());

    reportError(tr("The selected profile '%1' does not exist. The profile '%2' will be "
                   "used instead")
                    .arg(profileName, QDir(profileDir).dirName()));
  }

  // a change still waiting to be written goes to disk first: reloading the
  // same profile reads its modlist.txt, and the old object would otherwise
  // write it back after the new one has read the stale file
  if (m_CurrentProfile != nullptr) {
    m_CurrentProfile->writeModlistNow(true);
    // MO2 Revamped: and the plugin list's, into this profile's plugins.txt,
    // now even while a refresh runs (it would then wait, and find another
    // profile current); one that failed is tried again
    m_SavePluginListNow = true;
    m_PluginListsWriter.writeImmediately(!m_PluginListSaveFailed);
    m_SavePluginListNow = false;
    // what still failed stays with the old profile (already reported)
    m_PluginListSaveFailed = false;
  }

  // first: one that can't be read throws here, and the current one stays
  auto newProfile =
      std::make_unique<Profile>(QDir(profileDir), managedGame(), gameFeatures());

  // Keep the old profile to emit signal-changed:
  auto oldProfile = std::move(m_CurrentProfile);

  m_CurrentProfile = std::move(newProfile);
  // MO2 Revamped: when it was last chosen, for the Profiles window (the mod
  // list's date changes whenever any profile's list is written)
  m_CurrentProfile->storeSetting(QString(), QStringLiteral("LastUsed"),
                                 QDateTime::currentDateTime());

  m_ModListHost.setProfile(m_CurrentProfile.get());

  if (m_CurrentProfile->invalidationActive(nullptr)) {
    m_CurrentProfile->activateInvalidation();
  } else {
    m_CurrentProfile->deactivateInvalidation();
  }

  m_Settings.game().setSelectedProfileName(m_CurrentProfile->name());

  connect(m_CurrentProfile.get(), qOverload<uint>(&Profile::modStatusChanged),
          [this](auto&& index) {
            modStatusChanged(index);
          });
  connect(m_CurrentProfile.get(), qOverload<QList<uint>>(&Profile::modStatusChanged),
          [this](auto&& indexes) {
            modStatusChanged(indexes);
          });

  // a refresh still running is for the previous profile's mods
  if (m_DirectoryUpdate) {
    m_RefreshPending = true;
  }
  refreshDirectoryStructure();

  m_CurrentProfile->debugDump();

  emit profileChanged(oldProfile.get(), m_CurrentProfile.get());
  if (oldProfile) {
    // The views now point at the new profile. Rebuild cached separator trees
    // and filtered priorities without rescanning the shared mods directory.
    m_ModList.notifyChange(-1);
  }
  m_ProfileChanged(oldProfile.get(), m_CurrentProfile.get());
  if (m_ProfileSwitch.isValid()) {
    log::debug("profile switch: chosen in {} ms", m_ProfileSwitch.elapsed());
  }
}

MOBase::IModRepositoryBridge* OrganizerCore::createNexusBridge() const
{
  return new NexusBridge(m_PluginContainer);
}

QString OrganizerCore::profileName() const
{
  if (m_CurrentProfile != nullptr) {
    return m_CurrentProfile->name();
  } else {
    return "";
  }
}

QString OrganizerCore::profilePath() const
{
  if (m_CurrentProfile != nullptr) {
    return m_CurrentProfile->absolutePath();
  } else {
    return "";
  }
}

QString OrganizerCore::downloadsPath() const
{
  return QDir::fromNativeSeparators(m_Settings.paths().downloads());
}

QString OrganizerCore::overwritePath() const
{
  return QDir::fromNativeSeparators(m_Settings.paths().overwrite());
}

QString OrganizerCore::basePath() const
{
  return QDir::fromNativeSeparators(m_Settings.paths().base());
}

QString OrganizerCore::modsPath() const
{
  return QDir::fromNativeSeparators(m_Settings.paths().mods());
}

MOBase::VersionInfo OrganizerCore::appVersion() const
{
  return m_Updater.getVersion();
}

MOBase::IPluginGame* OrganizerCore::getGame(const QString& name) const
{
  for (IPluginGame* game : m_PluginContainer->plugins<IPluginGame>()) {
    if (game != nullptr &&
        game->gameShortName().compare(name, Qt::CaseInsensitive) == 0)
      return game;
  }
  return nullptr;
}

MOBase::IModInterface* OrganizerCore::createMod(GuessedValue<QString>& name)
{
  return createMod(name, true);
}

MOBase::IModInterface* OrganizerCore::createMod(GuessedValue<QString>& name,
                                                bool finishReplace)
{
  m_CreatedModReplaced = false;
  m_CreatedModNew      = false;

  // MO2 Revamped: a mod named like the game's own folders (data, a secondary data
  // folder) or Overwrite would have its files mixed with theirs
  if (ModInfo::isReservedModName(name)) {
    reportError(ModInfo::reservedModNameMessage(name));
    return nullptr;
  }

  auto result = m_InstallationManager.testOverwrite(name);
  if (!result) {
    return nullptr;
  }
  // with Merge the folder was there before; with Replace it is put back through
  // finishCreatedMod(); a folder this made itself is new
  const bool folderExisted =
      result.merged() ||
      QDir(QDir::fromNativeSeparators(m_Settings.paths().mods()) + "/" +
           static_cast<const QString&>(name))
          .exists();

  // the name typed for "install as a new mod" in the question above
  if (ModInfo::isReservedModName(name)) {
    m_InstallationManager.removeUnfinishedNewMod();
    reportError(ModInfo::reservedModNameMessage(name));
    return nullptr;
  }

  // runs after the settings file below has been written
  bool created = false;
  ON_BLOCK_EXIT([&]() {
    if (!created) {
      m_InstallationManager.restoreReplacedMod();
    }
  });

  m_InstallationManager.setModsDirectory(m_Settings.paths().mods());

  QString targetDirectory =
      QDir::fromNativeSeparators(m_Settings.paths().mods()).append("/").append(name);

  QSettings settingsFile(targetDirectory + "/meta.ini", QSettings::IniFormat);

  if (!result.merged()) {
    // MO2 Revamped: Replace put the old meta.ini back so the mod keeps its Nexus
    // id, version and categories; only what tied it to its old download goes
    if (!result.replaced()) {
      settingsFile.setValue("modid", 0);
      settingsFile.setValue("version", "");
      settingsFile.setValue("newestVersion", "");
      settingsFile.setValue("category", 0);
    }
    settingsFile.setValue("installationFile", "");

    settingsFile.remove("installedFiles");
    settingsFile.beginWriteArray("installedFiles", 0);
    settingsFile.endArray();
  }
  settingsFile.sync();

  // shouldn't this use the existing mod in case of a merge? also, this does not refresh
  // the indices in the ModInfo structure
  MOBase::IModInterface* mod = ModInfo::createFrom(QDir(targetDirectory), *this).data();
  created = mod != nullptr;
  m_CreatedModReplaced = created && result.replaced();
  m_CreatedModNew      = created && !result.replaced() && !folderExisted;
  // a custom installer fills the mod after this: install() finishes the job when it
  // knows how that went; so does a caller that fills it itself (finishReplace off),
  // through finishCreatedMod()
  if (created && finishReplace && !m_InstallationManager.isRunning()) {
    m_InstallationManager.discardReplacedMod();
  }
  return mod;
}

void OrganizerCore::finishCreatedMod(bool filled)
{
  if (!m_CreatedModReplaced) {
    return;
  }
  m_CreatedModReplaced = false;

  // MO2 Revamped: the old version goes to the Recycle Bin only once the new one
  // has its files; otherwise it is put back in place of the empty new folder
  if (filled) {
    m_InstallationManager.discardReplacedMod();
  } else {
    m_InstallationManager.restoreReplacedMod();
  }
}

bool OrganizerCore::createdModReplaced() const
{
  return m_CreatedModReplaced;
}

bool OrganizerCore::createdModIsNew() const
{
  return m_CreatedModNew;
}

void OrganizerCore::modDataChanged(MOBase::IModInterface*)
{
  refresh(false);
}

QVariant OrganizerCore::pluginSetting(const QString& pluginName,
                                      const QString& key) const
{
  return m_Settings.plugins().setting(pluginName, key);
}

void OrganizerCore::setPluginSetting(const QString& pluginName, const QString& key,
                                     const QVariant& value)
{
  m_Settings.plugins().setSetting(pluginName, key, value);
}

QVariant OrganizerCore::persistent(const QString& pluginName, const QString& key,
                                   const QVariant& def) const
{
  return m_Settings.plugins().persistent(pluginName, key, def);
}

void OrganizerCore::setPersistent(const QString& pluginName, const QString& key,
                                  const QVariant& value, bool sync)
{
  m_Settings.plugins().setPersistent(pluginName, key, value, sync);
}

QString OrganizerCore::pluginDataPath()
{
  return qApp->applicationDirPath() + "/" + ToQString(AppConfig::pluginPath()) +
         "/data";
}

MOBase::IModInterface* OrganizerCore::installMod(const QString& archivePath,
                                                 int priority, bool reinstallation,
                                                 ModInfo::Ptr currentMod,
                                                 const QString& initModName)
{
  return installArchive(archivePath, reinstallation ? -1 : priority, reinstallation,
                        currentMod, initModName)
      .get();
}

std::pair<unsigned int, ModInfo::Ptr>
OrganizerCore::doInstall(const QString& archivePath, GuessedValue<QString> modName,
                         ModInfo::Ptr currentMod, int priority, bool reinstallation,
                         const QStringList& section)
{
  m_LastInstallResult = MOBase::IPluginInstaller::RESULT_FAILED;
  m_LastInstallNote.clear();
  if (m_CurrentProfile == nullptr) {
    return {-1, nullptr};
  }

  if (m_InstallationManager.isRunning()) {
    QMessageBox::information(qApp->activeWindow(), tr("Installation cancelled"),
                             tr("Another installation is currently in progress."),
                             QMessageBox::Ok);
    return {-1, nullptr};
  }

  // A refresh after extraction rebuilds the order from disk. Don't start
  // another install if we would lose the previous mod's position doing so.
  if (!m_CurrentProfile->writeModlistNow()) {
    return {-1, nullptr};
  }
  m_InstallationManager.setModsDirectory(m_Settings.paths().mods());
  m_InstallationManager.notifyInstallationStart(archivePath, reinstallation,
                                                currentMod.get());
  auto result = m_InstallationManager.install(archivePath, modName);
  m_LastInstallResult = result.result();
  m_LastInstallNote.clear();

  if (result && ModInfo::isReservedModName(modName)) {
    // MO2 Revamped: the installers' name fields allow "data", a secondary data
    // folder's name or "Overwrite"; the folder gets another name before the mod
    // list reads it, or its files would count as the game's or Overwrite's
    renameReservedInstall(modName);
  }

  if (result) {
    MessageDialog::showMessage(tr("Installation successful"), qApp->activeWindow());

    // we wait for the directory structure to be ready before notifying the mod list,
    // this prevents issue with third-party plugins, e.g., if the installed mod is
    // activated before the structure is ready
    //
    // we need to fetch modIndex() within the call back because the index is only
    // valid after the call to refresh(), but we do not want to connect after
    // refresh()
    //
    connect(
        this, &OrganizerCore::directoryStructureReady, this,
        [=] {
          const int modIndex = ModInfo::getIndex(modName);
          if (modIndex != UINT_MAX) {
            const auto modInfo = ModInfo::getByIndex(modIndex);
            m_ModList.notifyModInstalled(modInfo.get());
          }
        },
        Qt::SingleShotConnection);

    // the new files aren't in a refresh that is already running
    if (m_DirectoryUpdate) {
      m_RefreshPending = true;
    }
    refreshInstalledMod(modName);

    const auto modIndex  = ModInfo::getIndex(modName);
    ModInfo::Ptr modInfo = nullptr;
    if (modIndex != UINT_MAX) {
      modInfo = ModInfo::getByIndex(modIndex);

      if (priority != -1 && !result.mergedOrReplaced()) {
        m_ModList.changeModPriority(modIndex, priority);
      }

      // Only a new installation has a new default section. Replacements
      // retain the original placement and every profile keeps its own order.
      if (!result.mergedOrReplaced() && !reinstallation && section.size() == 2) {
        auto hint = section;
        hint.append(QString::number(QDateTime::currentMSecsSinceEpoch()));
        modInfo->setPluginSetting("MO2Revamped", "installSection", hint);
      }

      // MO2 Revamped: asked from the result (install() never set the flag it
      // was given here, which it read as a Nexus id); not in the middle of a
      // queue or a collection
      if (result.hasIniTweaks() && m_UserInterface != nullptr &&
          !m_InstallQueueRunning &&
          !qApp->property("mo2r.collectionQuiet").toBool() &&
          (QMessageBox::question(qApp->activeWindow(), tr("Configure mod"),
                                 tr("This mod contains ini tweaks. Do you "
                                    "want to configure them now?"),
                                 QMessageBox::Yes | QMessageBox::No) ==
           QMessageBox::Yes)) {
        m_UserInterface->displayModInformation(modInfo, modIndex,
                                               ModInfoTabIDs::IniFiles);
      }

      m_InstallationManager.notifyInstallationEnd(result, modInfo.get());
    } else {
      // installer plugins still hear that the installation ended: one that
      // set something up for it keeps it until it does (the bundled
      // installers accept no mod)
      m_InstallationManager.notifyInstallationEnd(result, nullptr);
      reportError(tr("mod not found: %1").arg(qUtf8Printable(modName)));
    }
    if (modInfo != nullptr) {
      warnLongPaths(modInfo->absolutePath());
    }
    emit modInstalled(modName);
    return {modIndex, modInfo};
  } else {
    if (result.result() == MOBase::IPluginInstaller::RESULT_CATEGORYREQUESTED) {
      m_InstallationManager.notifyInstallationEnd(result, nullptr);
      CategoriesDialog dialog(qApp->activeWindow());

      if (dialog.exec() == QDialog::Accepted) {
        dialog.commitChanges();
        refresh();
      }
    } else {
      m_InstallationManager.notifyInstallationEnd(result, nullptr);
      if (m_InstallationManager.wasCancelled()) {
        m_LastInstallResult = MOBase::IPluginInstaller::RESULT_CANCELED;
        const QString note =
            m_InstallationManager.replacedModRestored()
                ? tr("The installation was cancelled while extracting files. The "
                     "installed mod is back as it was.")
            : m_InstallationManager.mergedModUntouched()
                ? tr("The installation was cancelled while extracting files. None of "
                     "them were added to the installed mod, which is as it was.")
            : m_InstallationManager.newModRemoved()
                ? tr("The installation was cancelled while extracting files. Nothing was installed.")
                : tr("The installation was cancelled while extracting files. "
                     "If this was prior to a FOMOD setup, this warning may be ignored. "
                     "However, if this was during installation, the mod will likely be "
                     "missing "
                     "files.");
        // MO2 Revamped: in a queue, the question whether to go on says it
        if (m_InstallQueueRunning) {
          m_LastInstallNote = note;
        } else if (qApp->property("mo2r.collectionInstall").toBool()) {
          // cut by the collection's pause: its window says it
          log::info("install cut by the collection's pause: {}", note);
        } else {
          QMessageBox::information(qApp->activeWindow(), tr("Extraction cancelled"),
                                   note, QMessageBox::Ok);
        }
        refresh();
      } else if (m_InstallationManager.replacedModRestored() ||
                 m_InstallationManager.newModRemoved()) {
        refresh();
      }
    }
  }

  return {-1, nullptr};
}

void OrganizerCore::warnLongPaths(const QString& folder)
{
  if (InstallDecisions::windowsAllowsLongPaths()) {
    return;
  }
  const InstallDecisions::LongPaths found = InstallDecisions::longPaths(folder);
  if (found.count == 0) {
    return;
  }
  log::warn("{} files of this mod have paths of {} characters or more, and this Windows "
            "doesn't allow them (LongPathsEnabled is off): some programs won't find "
            "them. The first: {}",
            found.count, InstallDecisions::LongPathLimit, found.first);
  // once per run, and never in the middle of a collection or a queue
  if (m_LongPathsTold || m_InstallQueueRunning || m_UserInterface == nullptr ||
      qApp->property("mo2r.collectionInstall").toBool()) {
    return;
  }
  m_LongPathsTold = true;
  QMessageBox::information(
      qApp->activeWindow(), tr("Paths too long for Windows"),
      tr("Some files of this mod (%1) are in paths longer than Windows allows on this PC. "
         "The mod is installed, but some programs may not find them.\n\nGive the mod a "
         "shorter name, move the mods folder nearer to the drive's root, or turn on "
         "long paths in Windows (LongPathsEnabled).")
          .arg(found.count),
      QMessageBox::Ok);
}

void OrganizerCore::renameReservedInstall(GuessedValue<QString>& modName)
{
  const QDir mods(QDir::fromNativeSeparators(m_Settings.paths().mods()));
  const QString current = modName;
  QString suggested     = current + QStringLiteral(" (mod)");

  for (;;) {
    bool ok = false;
    QString typed = QInputDialog::getText(
        qApp->activeWindow(), tr("Choose another name"),
        tr("The mod was installed as \"%1\", a name Mod Organizer uses for the game's "
           "own files or for Overwrite, so its files wouldn't be used. Enter another "
           "name for it:")
            .arg(current),
        QLineEdit::Normal, suggested, &ok);
    if (!ok) {
      // kept as it is: the mod list says why its files aren't used
      log::warn("mod '{}' kept a reserved name", current);
      return;
    }

    QString fixed = typed.trimmed();
    suggested     = typed;
    if (!fixDirectoryName(fixed) || fixed.isEmpty() ||
        ModInfo::isReservedDeviceName(fixed)) {
      reportError(tr("Windows doesn't allow \"%1\" as a folder name. Choose another name.")
                      .arg(typed));
      continue;
    }
    if (ModInfo::isReservedModName(fixed)) {
      reportError(ModInfo::reservedModNameMessage(fixed));
      continue;
    }
    if (ModInfo::isBackupName(fixed) || ModInfo::isSeparatorName(fixed)) {
      reportError(tr("Names ending in \"_backup\" or \"_separator\" are for backups and "
                     "separators. Choose another name."));
      continue;
    }
    if (mods.exists(fixed)) {
      reportError(tr("A mod with this name already exists"));
      continue;
    }
    if (!QDir(mods).rename(current, fixed)) {
      reportError(tr("\"%1\" couldn't be renamed. Close programs using its files and try "
                     "again.")
                      .arg(current));
      continue;
    }

    modName.update(fixed, GUESS_USER);
    return;
  }
}

ModInfo::Ptr OrganizerCore::installDownload(int index, int priority)
{
  ScopedDisableDirWatcher scopedDirwatcher(&m_DownloadManager);

  try {
    QString fileName        = m_DownloadManager.getFilePath(index);
    QString gameName        = m_DownloadManager.getGameName(index);
    int modID               = m_DownloadManager.getModID(index);
    int fileID              = m_DownloadManager.getFileInfo(index)->fileID;
    ModInfo::Ptr currentMod = nullptr;
    GuessedValue<QString> modName;

    // A Nexus page can contain several independent mods. Only an exact file
    // match can safely reuse a custom name when the entry title is available.
    if (modID > 0) {
      auto entry = m_DownloadManager.getFileInfo(index)->name.trimmed();
      if (Qt::mightBeRichText(entry)) {
        entry = QTextDocumentFragment::fromHtml(entry).toPlainText().simplified();
      }
      if (!fixDirectoryName(entry) || ModInfo::isReservedModName(entry)) {
        entry.clear();
      }
      ModInfo::Ptr only;
      int candidates = 0;
      int matches    = 0;
      for (const auto& mod : ModInfo::getByModID(gameName, modID)) {
        const auto flags = mod->getFlags();
        if (std::find(flags.begin(), flags.end(), ModInfo::FLAG_BACKUP) != flags.end()) {
          continue;
        }
        ++candidates;
        only = mod;
        if (fileID > 0 && mod->installedFiles().count({modID, fileID})) {
          ++matches;
          currentMod = mod;
        }
      }
      if (matches > 1) {
        currentMod.reset();
      } else if (!matches && candidates == 1 && (fileID <= 0 || entry.isEmpty())) {
        currentMod = only;
      }
      if (currentMod) {
        modName.update(currentMod->name(), GUESS_PRESET);
        currentMod->saveMeta();
      } else if (candidates && !entry.isEmpty()) {
        modName.update(entry, GUESS_PRESET);
      }
    }

    const auto [modIndex, modInfo] =
        doInstall(fileName, modName, currentMod, priority, false);

    if (modInfo != nullptr) {
      modInfo->addInstalledFile(modID, fileID);
      // MO2 Revamped: the install ran events (progress, installer dialogs), and a
      // download canceled or looked up meanwhile left the list: the index may be
      // another download's now. This file's, found again
      const int now = m_DownloadManager.indexByArchive(fileName);
      if (now >= 0) {
        m_DownloadManager.markInstalled(now);
        if (settings().interface().hideDownloadsAfterInstallation()) {
          m_DownloadManager.removeDownload(now, false);
        }
      }
    }

    return modInfo;
  } catch (const std::exception& e) {
    reportError(QString(e.what()));
  }

  return nullptr;
}

ModInfo::Ptr OrganizerCore::installArchive(const QString& archivePath, int priority,
                                           bool reinstallation, ModInfo::Ptr currentMod,
                                           const QString& initModName,
                                           const QStringList& section)
{
  GuessedValue<QString> modName;
  if (!initModName.isEmpty()) {
    // MO2 Revamped: through the folder-name filter, as every other guess is (it
    // is attached later, and doesn't apply to a value already set): a plugin's
    // "Other mod/sub" installed into another mod's folder, ".." into the
    // instance's, and "Name." into a folder Windows named "Name"
    // An installed mod's own name is its folder already, and stays as it is: a
    // folder made outside MO2 ("A  B", with two spaces, in a list) was
    // filtered to "A B", and its reinstall made a second mod beside it
    QString name = initModName;
    if (ModInfo::getIndex(initModName) != UINT_MAX || fixDirectoryName(name)) {
      modName.update(name, GUESS_USER);
    } else {
      log::warn("install: the mod name '{}' can't be a folder name, not used", initModName);
    }
  }
  // not caught here: a collection's install catches it and shows the reason in
  // the mod's row, without a dialog in the middle of the run
  const auto [modIndex, modInfo] =
      doInstall(archivePath, modName, currentMod, priority, reinstallation, section);
  if (m_CurrentProfile == nullptr) {
    return nullptr;
  }

  if (modInfo != nullptr) {
    // MO2 Revamped: the download of this very file first; two can share a name
    // (foo.7z beside a paused foo.7z.unfinished, a read-only source's copy)
    auto dlIdx = m_DownloadManager.indexByArchive(archivePath);
    if (dlIdx == -1) {
      dlIdx = m_DownloadManager.indexByName(QFileInfo(archivePath).fileName());
    }
    if (dlIdx != -1) {
      int modId  = m_DownloadManager.getModID(dlIdx);
      int fileId = m_DownloadManager.getFileInfo(dlIdx)->fileID;
      modInfo->addInstalledFile(modId, fileId);
    }
    m_DownloadManager.markInstalled(archivePath);
  }
  return modInfo;
}

bool OrganizerCore::refuseUserInstall()
{
  if (m_InstallQueueRunning || m_InstallationManager.isRunning() ||
      qApp->property("mo2r.collectionQuiet").toBool()) {
    QMessageBox::information(qApp->activeWindow(), tr("Installation cancelled"),
                             tr("Another installation is currently in progress."),
                             QMessageBox::Ok);
    return true;
  }
  return false;
}

void OrganizerCore::installDownloads(const QStringList& downloadNames, int priority)
{
  QStringList names;
  for (const QString& name : downloadNames) {
    if (!name.isEmpty() && !names.contains(name, Qt::CaseInsensitive)) {
      names << name;
    }
  }
  runInstallQueue(names, true, priority);
}

void OrganizerCore::installArchives(const QStringList& archivePaths, int priority,
                                    const QStringList& section)
{
  QStringList paths;
  for (const QString& path : archivePaths) {
    const QString clean = QDir::cleanPath(QDir::fromNativeSeparators(path));
    if (!clean.isEmpty() && !paths.contains(clean, Qt::CaseInsensitive)) {
      paths << clean;
    }
  }
  runInstallQueue(paths, false, priority, section);
}

void OrganizerCore::runInstallQueue(const QStringList& files, bool downloads,
                                    int priority, const QStringList& section)
{
  if (files.isEmpty() || m_CurrentProfile == nullptr) {
    return;
  }

  const auto installOne = [&](const QString& file, int at) -> ModInfo::Ptr {
    // what the last one left must not count for one that never gets that far
    m_LastInstallResult = MOBase::IPluginInstaller::RESULT_FAILED;
    m_LastInstallNote.clear();
    if (downloads) {
      // the list changes as installs go (installed downloads can be hidden).
      // MO2 Revamped: by the archive's own file when the caller gave it, as
      // two downloads can share a name (foo.7z beside a paused
      // foo.7z.unfinished, a read-only source's copy); a name is the first
      // download of that name, as before
      const int index = QDir::isAbsolutePath(file)
                            ? m_DownloadManager.indexByArchive(file)
                            : m_DownloadManager.indexByName(file);
      if (index < 0) {
        log::warn("install queue: download '{}' is gone", file);
        return nullptr;
      }
      // a download still under way (dragged onto the mod list) isn't one yet
      if (m_DownloadManager.getState(index) < DownloadManager::STATE_READY) {
        log::warn("install queue: download '{}' isn't finished", file);
        return nullptr;
      }
      return installDownload(index, at);
    }
    try {
      return installArchive(file, at, false, nullptr, {}, section);
    } catch (const std::exception& e) {
      reportError(QString::fromUtf8(e.what()));
      return nullptr;
    }
  };

  // (a collection running installs between its own dialogs: the two would
  // take turns). Also for one file: dropped or picked during a collection,
  // it would install in the middle of it, its notice hidden by the
  // collection's quiet mode
  if (refuseUserInstall()) {
    return;
  }

  // one: as before, with its own "Installation successful"
  if (files.size() == 1) {
    installOne(files.first(), priority);
    return;
  }

  const int total = static_cast<int>(files.size());
  log::info("install queue: {} mods", total);
  m_InstallQueueRunning = true;
  MessageDialog::showStatus(
      tr("Installing %n mods, one after another. Each one's installer opens in turn.",
         "", total));

  // each mod's "Installation successful" stays in the log: one notice at the
  // end says what came of all of them (a collection's install does the same)
  // (its own switch, not the collections' one: that one also hides warnings
  // and skips the update check after each install)
  qApp->setProperty("mo2r.installQueueQuiet", true);
  qApp->setProperty("mo2r.installQueueQuietHidden", QVariant());
  // each mod is read on its own and the virtual file structure is rebuilt
  // once, at the end (as for a collection)
  const bool deferredBefore = m_DeferDirectoryRefresh;
  setDirectoryRefreshDeferred(true);

  int installed = 0, skipped = 0, failed = 0;
  int at = priority;
  for (int i = 0; i < total; ++i) {
    const QString& file = files[i];
    log::info("install queue: {} of {}, '{}'", i + 1, total, file);
    // A merge or replacement can return the mod already at the insertion
    // point. Remember its name, since rebuilding the list renumbers indexes.
    QString previous;
    if (at != -1 && m_CurrentProfile != nullptr) {
      const auto& byPriority = m_CurrentProfile->getAllIndexesByPriority();
      const auto old         = byPriority.find(at);
      if (old != byPriority.end() && old->second < ModInfo::getNumMods()) {
        previous = ModInfo::getByIndex(old->second)->name();
      }
    }
    const ModInfo::Ptr mod = installOne(file, at);
    if (mod != nullptr) {
      ++installed;
      // the next one goes right after it, so they keep their order (not when
      // it went into a mod that was there, which kept its place)
      if (at != -1 && previous.compare(mod->name(), Qt::CaseInsensitive) != 0) {
        const unsigned int index = ModInfo::getIndex(mod->name());
        if (index != UINT_MAX && m_CurrentProfile != nullptr &&
            m_CurrentProfile->getModPriority(index) == at) {
          ++at;
        }
      }
      continue;
    }

    if (m_LastInstallResult != MOBase::IPluginInstaller::RESULT_CANCELED) {
      ++failed;
      continue;
    }

    ++skipped;
    const int remaining = total - i - 1;
    if (remaining == 0) {
      break;
    }
    QString content = m_LastInstallNote;
    if (!content.isEmpty()) {
      content += QStringLiteral("\n\n");
    }
    content += tr("Mods still waiting to be installed: %n.", "", remaining);
    const auto answer =
        MOBase::TaskDialog(qApp->activeWindow(), tr("Installation cancelled"))
            .main(tr("\"%1\" wasn't installed.").arg(QFileInfo(file).fileName()))
            .content(content)
            .icon(QMessageBox::Question)
            .button({tr("Install the next one"), QMessageBox::Yes})
            .button({tr("Cancel remaining"), QMessageBox::Cancel})
            .exec();
    if (answer != QMessageBox::Yes) {
      log::info("install queue: the remaining {} were cancelled", remaining);
      skipped += remaining;
      break;
    }
  }

  const int hidden = qApp->property("mo2r.installQueueQuietHidden").toInt();
  qApp->setProperty("mo2r.installQueueQuietHidden", QVariant());
  qApp->setProperty("mo2r.installQueueQuiet", QVariant());
  m_InstallQueueRunning = false;
  log::info("install queue done: {} installed, {} skipped, {} failed ({} notices "
            "not shown)",
            installed, skipped, failed, hidden);

  // the mod list read again while still deferred, then one rebuild of the
  // virtual file structure as deferring ends
  if (installed > 0) {
    refresh();
  }
  setDirectoryRefreshDeferred(deferredBefore);

  MessageDialog::showStatus(
      tr("Installation of %1 mods finished: %2 installed, %3 skipped, %4 failed.")
          .arg(total)
          .arg(installed)
          .arg(skipped)
          .arg(failed));
}

QString OrganizerCore::resolvePath(const QString& fileName) const
{
  if (m_DirectoryStructure == nullptr) {
    return QString();  // cov-exclude: the structure is there from the constructor until the core is destroyed
  }
  const FileEntryPtr file =
      m_DirectoryStructure->searchFile(ToWString(fileName), nullptr);
  if (file.get() != nullptr) {
    return ToQString(file->getFullPath());
  } else {
    return QString();
  }
}

QStringList OrganizerCore::listDirectories(const QString& directoryName) const
{
  QStringList result;
  DirectoryEntry* dir = m_DirectoryStructure;
  if (!directoryName.isEmpty())
    dir = dir->findSubDirectoryRecursive(ToWString(directoryName));
  if (dir != nullptr) {
    for (const auto& d : dir->getSubDirectories()) {
      result.append(ToQString(d->getName()));
    }
  }
  return result;
}

QStringList
OrganizerCore::findFiles(const QString& path,
                         const std::function<bool(const QString&)>& filter) const
{
  QStringList result;
  DirectoryEntry* dir = m_DirectoryStructure;
  if (!path.isEmpty() && path != ".")
    dir = dir->findSubDirectoryRecursive(ToWString(path));
  if (dir != nullptr) {
    std::vector<FileEntryPtr> files = dir->getFiles();
    for (FileEntryPtr& file : files) {
      QString fullPath = ToQString(file->getFullPath());
      if (filter(ToQString(file->getName()))) {
        result.append(fullPath);
      }
    }
  }
  return result;
}

QStringList OrganizerCore::getFileOrigins(const QString& fileName) const
{
  QStringList result;
  const FileEntryPtr file =
      m_DirectoryStructure->searchFile(ToWString(fileName), nullptr);

  if (file.get() != nullptr) {
    result.append(
        ToQString(m_DirectoryStructure->getOriginByID(file->getOrigin()).getName()));
    foreach (const auto& i, file->getAlternatives()) {
      result.append(
          ToQString(m_DirectoryStructure->getOriginByID(i.originID()).getName()));
    }
  }
  return result;
}

QList<MOBase::IOrganizer::FileInfo> OrganizerCore::findFileInfos(
    const QString& path,
    const std::function<bool(const MOBase::IOrganizer::FileInfo&)>& filter) const
{
  QList<IOrganizer::FileInfo> result;
  DirectoryEntry* dir = m_DirectoryStructure;
  if (!path.isEmpty() && path != ".")
    dir = dir->findSubDirectoryRecursive(ToWString(path));
  if (dir != nullptr) {
    std::vector<FileEntryPtr> files = dir->getFiles();
    for (FileEntryPtr file : files) {
      IOrganizer::FileInfo info;
      info.filePath    = ToQString(file->getFullPath());
      bool fromArchive = false;
      info.origins.append(ToQString(
          m_DirectoryStructure->getOriginByID(file->getOrigin(fromArchive)).getName()));
      info.archive = fromArchive ? ToQString(file->getArchive().name()) : "";
      for (const auto& idx : file->getAlternatives()) {
        info.origins.append(
            ToQString(m_DirectoryStructure->getOriginByID(idx.originID()).getName()));
      }

      if (filter(info)) {
        result.append(info);
      }
    }
  }
  return result;
}

DownloadManager* OrganizerCore::downloadManager()
{
  return &m_DownloadManager;
}

PluginList* OrganizerCore::pluginList()
{
  return &m_PluginList;
}

ModList* OrganizerCore::modList()
{
  return &m_ModList;
}

bool OrganizerCore::previewFileWithAlternatives(QWidget* parent, QString fileName,
                                                int selectedOrigin)
{
  fileName = QDir::fromNativeSeparators(fileName);

  // what we have is an absolute path to the file in its actual location (for the
  // primary origin) what we want is the path relative to the virtual data directory

  // we need to look in the virtual directory for the file to make sure the info is up
  // to date.

  // check if the file comes from the actual data folder instead of a mod
  QDir gameDirectory   = managedGame()->dataDirectory().absolutePath();
  QString relativePath = gameDirectory.relativeFilePath(fileName);
  QDir dirRelativePath = gameDirectory.relativeFilePath(fileName);

  // if the file is on a different drive the dirRelativePath will actually be an
  // absolute path so we make sure that is not the case
  if (!dirRelativePath.isAbsolute() && !relativePath.startsWith("..")) {
    fileName = relativePath;
  } else {
    // crude: we search for the next slash after the base mod directory to skip
    // everything up to the data-relative directory
    int offset = settings().paths().mods().size() + 1;
    offset     = fileName.indexOf("/", offset);
    fileName   = fileName.mid(offset + 1);
  }

  const FileEntryPtr file =
      directoryStructure()->searchFile(ToWString(fileName), nullptr);

  if (file.get() == nullptr) {
    reportError(tr("file not found: %1").arg(qUtf8Printable(fileName)));
    return false;
  }

  // set up preview dialog
  PreviewDialog preview(fileName, parent);

  auto addFunc = [&](int originId, std::wstring archiveName = L"") {
    FilesOrigin& origin = directoryStructure()->getOriginByID(originId);
    QString filePath =
        QDir::fromNativeSeparators(ToQString(origin.getPath())) + "/" + fileName;
    if (QFile::exists(filePath)) {
      // it's very possible the file doesn't exist, because it's inside an archive. we
      // don't support that
      QWidget* wid = m_PluginContainer->previewGenerator().genPreview(filePath);
      if (wid == nullptr) {
        reportError(tr("failed to generate preview for %1").arg(filePath));
      } else {
        preview.addVariant(ToQString(origin.getName()), wid);
      }
    } else if (archiveName != L"") {
      auto archiveFile = directoryStructure()->searchFile(archiveName);
      if (archiveFile.get() != nullptr) {
        try {
          libbsarch::bs_archive archiveLoader;
          archiveLoader.load_from_disk(archiveFile->getFullPath());
          libbsarch::memory_blob fileData =
              archiveLoader.extract_to_memory(fileName.toStdWString());
          QByteArray convertedFileData((char*)(fileData.data), fileData.size);
          QWidget* wid = m_PluginContainer->previewGenerator().genArchivePreview(
              convertedFileData, filePath);
          if (wid == nullptr) {
            reportError(tr("failed to generate preview for %1").arg(filePath));
          } else {
            preview.addVariant(ToQString(origin.getName()), wid);
          }
        } catch (std::exception& e) {
        }
      }
    }
  };

  if (selectedOrigin == -1) {
    // don't bother with the vector of origins, just add them as they come
    addFunc(file->getOrigin(), file->isFromArchive() ? file->getArchive().name() : L"");
    for (const auto& alt : file->getAlternatives()) {
      addFunc(alt.originID(), alt.isFromArchive() ? alt.archive().name() : L"");
    }
  } else {
    std::vector<int> origins;

    // start with the primary origin
    origins.push_back(file->getOrigin());

    // add other origins, push to front if it's the selected one
    for (const auto& alt : file->getAlternatives()) {
      if (alt.originID() == selectedOrigin) {
        origins.insert(origins.begin(), alt.originID());
      } else {
        origins.push_back(alt.originID());
      }
    }

    // can't be empty; either the primary origin was the selected one, or it
    // was one of the alternatives, which got inserted in front

    if (origins[0] != selectedOrigin) {
      // sanity check, this shouldn't happen unless the caller passed an
      // incorrect id

      log::warn("selected preview origin {} not found in list of alternatives",
                selectedOrigin);
    }

    for (int id : origins) {
      addFunc(id);
    }
  }

  if (preview.numVariants() > 0) {
    preview.exec();
    return true;
  } else {
    QMessageBox::information(parent, tr("Sorry"),
                             tr("Sorry, can't preview anything. This function "
                                "currently does not support extracting from bsas."));

    return false;
  }
}

bool OrganizerCore::previewFile(QWidget* parent, const QString& originName,
                                const QString& path)
{
  if (!QFile::exists(path)) {
    reportError(tr("File '%1' not found.").arg(path));
    return false;
  }

  PreviewDialog preview(path, parent);

  QWidget* wid = m_PluginContainer->previewGenerator().genPreview(path);
  if (wid == nullptr) {
    reportError(tr("Failed to generate preview for %1").arg(path));
    return false;
  }

  preview.addVariant(originName, wid);
  preview.exec();

  return true;
}

boost::signals2::connection OrganizerCore::onAboutToRun(
    const std::function<bool(const QString&, const QDir&, const QString&)>& func)
{
  return m_AboutToRun.connect(func);
}

boost::signals2::connection OrganizerCore::onFinishedRun(
    const std::function<void(const QString&, unsigned int)>& func)
{
  return m_FinishedRun.connect(func);
}

boost::signals2::connection
OrganizerCore::onUserInterfaceInitialized(std::function<void(QMainWindow*)> const& func)
{
  return m_UserInterfaceInitialized.connect(func);
}

boost::signals2::connection
OrganizerCore::onProfileCreated(std::function<void(MOBase::IProfile*)> const& func)
{
  return m_ProfileCreated.connect(func);
}

boost::signals2::connection OrganizerCore::onProfileRenamed(
    std::function<void(MOBase::IProfile*, QString const&, QString const&)> const& func)
{
  return m_ProfileRenamed.connect(func);
}

boost::signals2::connection
OrganizerCore::onProfileRemoved(std::function<void(QString const&)> const& func)
{
  return m_ProfileRemoved.connect(func);
}

boost::signals2::connection
OrganizerCore::onProfileChanged(std::function<void(IProfile*, IProfile*)> const& func)
{
  return m_ProfileChanged.connect(func);
}

boost::signals2::connection OrganizerCore::onPluginSettingChanged(
    std::function<void(QString const&, const QString& key, const QVariant&,
                       const QVariant&)> const& func)
{
  return m_PluginSettingChanged.connect(func);
}

boost::signals2::connection
OrganizerCore::onPluginEnabled(std::function<void(const IPlugin*)> const& func)
{
  return m_PluginEnabled.connect(func);
}

boost::signals2::connection
OrganizerCore::onPluginDisabled(std::function<void(const IPlugin*)> const& func)
{
  return m_PluginDisabled.connect(func);
}

boost::signals2::connection
OrganizerCore::onNextRefresh(std::function<void()> const& func,
                             RefreshCallbackGroup group, RefreshCallbackMode mode)
{
  if (m_DirectoryUpdate || mode == RefreshCallbackMode::FORCE_WAIT_FOR_REFRESH) {
    return m_OnNextRefreshCallbacks.connect(static_cast<int>(group), func);
  } else {
    func();
    return {};
  }
}

void OrganizerCore::refresh(bool saveChanges)
{
  // don't lose changes!
  if (saveChanges && !m_CurrentProfile->writeModlistNow(true)) {
    return;  // Mod indices must still match the pending profile on retry.
  }

  updateModInfoFromDisc();
  m_CurrentProfile->refreshModStatus();

  m_ModList.notifyChange(-1);

  refreshDirectoryStructure();

  emit refreshTriggered();
}

void OrganizerCore::refreshInstalledMod(const QString& modName)
{
  // a collection installs hundreds of mods: reading every folder after each
  // one made the installs slower and slower. The collection's last step
  // reads them all again
  if (!m_DeferDirectoryRefresh || m_CurrentProfile == nullptr) {
    refresh();
    return;
  }

  if (!m_CurrentProfile->writeModlistNow(true)) {
    return;
  }
  if (!ModInfo::updateOneFromDisc(m_Settings.paths().mods(), modName, *this)) {
    updateModInfoFromDisc();
  }
  m_CurrentProfile->refreshModStatus();
  m_ModList.notifyChange(-1);
  refreshDirectoryStructure();
  emit refreshTriggered();
}

void OrganizerCore::refreshESPList(bool force)
{
  onNextRefresh(
      [this, force] {
        if (m_LastRefreshFailed) {
          log::warn("not refreshing the plugin list after a failed directory update");
          return;
        }

        TimeThis tt("OrganizerCore::refreshESPList()");

        m_CurrentProfile->writeModlist();

        // clear list
        try {
          m_PluginList.refresh(m_CurrentProfile->name(), *m_DirectoryStructure,
                               m_CurrentProfile->getLockedOrderFileName(), force);
          if (force) {
            ++m_ESPListRebuilds;
          } else {
            ++m_ESPListUpdates;
          }
        } catch (const std::exception& e) {
          reportError(tr("Failed to refresh list of esps: %1").arg(e.what()));
        }
      },
      RefreshCallbackGroup::CORE, RefreshCallbackMode::RUN_NOW_IF_POSSIBLE);
}

void OrganizerCore::refreshBSAList()
{
  TimeThis tt("OrganizerCore::refreshBSAList()");

  auto archives = gameFeatures().gameFeature<DataArchives>();

  if (archives != nullptr) {
    m_ArchivesInit = false;

    // default archives are the ones enabled outside MO. if the list can't be
    // found (which might
    // happen if ini files are missing) use hard-coded defaults (preferrably the
    // same the game would use)
    m_DefaultArchives = archives->archives(m_CurrentProfile.get());
    if (m_DefaultArchives.length() == 0) {
      m_DefaultArchives = archives->vanillaArchives();
    }

    m_ActiveArchives.clear();

    auto iter        = enabledArchives();
    m_ActiveArchives = toStringList(iter.begin(), iter.end());
    if (m_ActiveArchives.isEmpty()) {
      m_ActiveArchives = m_DefaultArchives;
    }

    // MO2 Revamped: a list that couldn't be read isn't saved over (saveArchiveList()
    // writes only once the list is initialised)
    const bool readable = !m_ArchivesUnreadable;
    if (m_UserInterface != nullptr) {
      m_UserInterface->updateBSAList(m_DefaultArchives, m_ActiveArchives);
      if (readable) {
        m_UserInterface->archivesWriter().write();
      }
    }

    m_ArchivesInit = readable;
  }
}

bool OrganizerCore::pluginOriginsCurrent(const std::vector<unsigned int>& mods)
{
  for (unsigned int index : mods) {
    const ModInfo::Ptr modInfo = ModInfo::getByIndex(index);
    for (const QString& plugin :
         QDir(modInfo->absolutePath())
             .entryList({QStringLiteral("*.esm"), QStringLiteral("*.esl"),
                         QStringLiteral("*.esp")},
                        QDir::Files)) {
      const FileEntryPtr file = m_DirectoryStructure->findFile(ToWString(plugin));
      if (file.get() == nullptr) {
        continue;
      }
      if (file->getOrigin() < 0) {
        return false;  // cov-exclude: a file leaves the structure with its last origin, none stays without one
      }
      // the name the plugin list gives a plugin's origin: its mod's, or the
      // structure's for the game folder and the like
      QString originName = ToQString(
          m_DirectoryStructure->getOriginByID(file->getOrigin()).getName());
      const unsigned int modIndex = ModInfo::getIndex(originName);
      if (modIndex != UINT_MAX) {
        originName = ModInfo::getByIndex(modIndex)->name();
      }
      if (m_PluginList.origin(plugin) != originName) {
        return false;
      }
    }
  }
  return true;
}

void OrganizerCore::refreshListsAfterToggle(bool pluginsRebuilt)
{
  if (!pluginsRebuilt) {
    refreshLists();
  } else if ((m_CurrentProfile != nullptr) && m_DirectoryStructure->isPopulated()) {
    // what the second rebuild told the view and the plugins: the plugins
    // enabled with the mod (their signals were blocked), masters and indexes
    m_PluginList.notifyStatesChanged();
    // the archives of the mods just added to the structure
    refreshBSAList();
  }
}

void OrganizerCore::refreshListsAfterDisable(const std::vector<unsigned int>& mods,
                                             bool moved)
{
  if ((m_CurrentProfile == nullptr) || !m_DirectoryStructure->isPopulated()) {
    return;
  }
  // MO2 Revamped: the structure no longer has the disabled mods' files, so
  // refreshing the list without a rebuild drops their plugins and keeps every
  // other row. A rebuild of all ~3,500 rows on each disable cost ~0.1-0.2 s on a
  // Nolvus list. It still rebuilds when the refresh had to wait for a directory
  // update, when the priorities moved, or when a plugin the mod had is now
  // another mod's (that row would keep the old mod's file)
  const unsigned int updatesBefore = m_ESPListUpdates;
  refreshESPList(false);
  if (moved || m_ESPListUpdates == updatesBefore || !pluginOriginsCurrent(mods) ||
      pluginsUseFilesOf(mods)) {
    refreshESPList(true);
  } else {
    m_PluginList.notifyStatesChanged();
  }
  refreshBSAList();
}

bool OrganizerCore::pluginsUseFilesOf(const std::vector<unsigned int>& mods) const
{
  // a row knows its INI (same name) and its archives (names starting with the
  // plugin's) only from when it was made, so these keep it from going stale
  QStringList files;
  for (unsigned int index : mods) {
    files += QDir(ModInfo::getByIndex(index)->absolutePath())
                 .entryList({QStringLiteral("*.ini"), QStringLiteral("*.bsa"),
                             QStringLiteral("*.ba2")},
                            QDir::Files);
  }
  if (files.isEmpty()) {
    return false;
  }
  std::vector<QString> baseNames;
  for (const QString& plugin : m_PluginList.pluginNames()) {
    baseNames.push_back(QFileInfo(plugin).completeBaseName().toLower());
  }
  for (const QString& file : files) {
    const QString lower = file.toLower();
    const bool ini      = lower.endsWith(QLatin1String(".ini"));
    for (const QString& base : baseNames) {
      if (ini ? lower == base + QLatin1String(".ini") : lower.startsWith(base)) {
        return true;
      }
    }
  }
  return false;
}

void OrganizerCore::refreshLists()
{
  if ((m_CurrentProfile != nullptr) && m_DirectoryStructure->isPopulated()) {
    refreshESPList(true);
    refreshBSAList();
  }  // no point in refreshing lists if no files have been added to the directory
     // tree
}

void OrganizerCore::updateModActiveState(int index, bool active)
{
  QList<unsigned int> modsToUpdate;
  modsToUpdate.append(index);
  updateModsActiveState(modsToUpdate, active);
}

void OrganizerCore::updateModsActiveState(const QList<unsigned int>& modIndices,
                                          bool active)
{
  QElapsedTimer stage;
  stage.start();
  int enabled = 0;
  // a plugin the list doesn't have yet: the list is rebuilt after the directory
  // refresh that is running, and reported each one as "Plugin not found"
  QStringList later;
  const auto known = [&](const QString& plugin) {
    if (m_PluginList.state(plugin) != IPluginList::STATE_MISSING) {
      return true;
    }
    later.append(plugin);
    return false;
  };
  for (auto index : modIndices) {
    ModInfo::Ptr modInfo = ModInfo::getByIndex(index);
    // MO2 Revamped: the folder is listed once for the three kinds, not three
    // times: turning thousands of mods on or off listed every folder thrice
    QStringList esms, esls, esps;
    for (const QString& file :
         QDir(modInfo->absolutePath())
             .entryList({QStringLiteral("*.esm"), QStringLiteral("*.esl"),
                         QStringLiteral("*.esp")},
                        QDir::Files)) {
      if (file.endsWith(QLatin1String(".esm"), Qt::CaseInsensitive)) {
        esms.append(file);
      } else if (file.endsWith(QLatin1String(".esl"), Qt::CaseInsensitive)) {
        esls.append(file);
      } else {
        esps.append(file);
      }
    }

    for (const QString& esm : esms) {
      const FileEntryPtr file = m_DirectoryStructure->findFile(ToWString(esm));
      if (file.get() == nullptr) {
        log::warn("failed to activate {}", esm);
        continue;
      }

      if (active != m_PluginList.isEnabled(esm) && file->getAlternatives().empty() &&
          known(esm)) {
        m_PluginList.blockSignals(true);
        m_PluginList.enableESP(esm, active);
        m_PluginList.blockSignals(false);
      }
    }

    for (const QString& esl : esls) {
      const FileEntryPtr file = m_DirectoryStructure->findFile(ToWString(esl));
      if (file.get() == nullptr) {
        log::warn("failed to activate {}", esl);
        continue;
      }

      if (active != m_PluginList.isEnabled(esl) && file->getAlternatives().empty() &&
          known(esl)) {
        m_PluginList.blockSignals(true);
        m_PluginList.enableESP(esl, active);
        m_PluginList.blockSignals(false);
        ++enabled;
      }
    }
    for (const QString& esp : esps) {
      const FileEntryPtr file = m_DirectoryStructure->findFile(ToWString(esp));
      if (file.get() == nullptr) {
        log::warn("failed to activate {}", esp);
        continue;
      }

      if (active != m_PluginList.isEnabled(esp) && file->getAlternatives().empty() &&
          known(esp)) {
        m_PluginList.blockSignals(true);
        m_PluginList.enableESP(esp, active);
        m_PluginList.blockSignals(false);
        ++enabled;
      }
    }
  }
  if (active && (enabled > 1)) {
    MessageDialog::showMessage(
        tr("Multiple esps/esls activated, please check that they don't conflict."),
        qApp->activeWindow());
  }
  if (!later.isEmpty()) {
    // queued after the plugin list's own rebuild: it knows them by then
    onNextRefresh(
        [this, later, active] {
          for (const QString& plugin : later) {
            if (m_PluginList.state(plugin) == IPluginList::STATE_MISSING) {
              log::warn("plugin {} is still not in the plugin list", plugin);
            } else if (active != m_PluginList.isEnabled(plugin)) {
              m_PluginList.enableESP(plugin, active);
            }
          }
          m_PluginList.refreshLoadOrder();
          m_PluginListsWriter.writeImmediately(false);
        },
        RefreshCallbackGroup::CORE, RefreshCallbackMode::RUN_NOW_IF_POSSIBLE);
  }
  const qint64 tStates = stage.restart();
  m_PluginList.refreshLoadOrder();
  const qint64 tLoadOrder = stage.restart();
  // immediately save affected lists
  m_PluginListsWriter.writeImmediately(false);
  log::debug("plugins {}: states {} ms, load order {} ms, saved {} ms",
             active ? "on" : "off", tStates, tLoadOrder, stage.elapsed());
}

void OrganizerCore::activateModsAfterRefresh(const QStringList& names)
{
  // MO2 Revamped: one callback for every mod enabled meanwhile, in the profile
  // they were enabled in. Each enable queued its own, and each rebuilt the
  // whole plugin list when the refresh ended (~0.3-0.7 s each with thousands
  // of plugins); and a profile switch in between turned the mods' plugins on
  // in the new profile, over what the user had there
  const QString profile =
      m_CurrentProfile != nullptr ? m_CurrentProfile->name() : QString();
  if (profile != m_ActivateProfile) {
    m_ActivateAfterRefresh.clear();
    m_ActivateProfile = profile;
  }
  // switched by hand in another profile
  if (profile != m_HandProfile) {
    clearHandToggles();
  }
  for (const QString& name : names) {
    m_ActivateAfterRefresh.insert(name);
  }
  if (m_ActivateQueued) {
    return;
  }
  m_ActivateQueued = true;
  onNextRefresh(
      [this] {
        m_ActivateQueued = false;
        // the refresh that just ended started before the mods were enabled;
        // the one queued after it has them
        if (m_RefreshPending) {
          activateModsAfterRefresh({});
          return;
        }
        if (m_LastRefreshFailed) {
          // the first refresh that works after a failed one: the plugin list
          // is rebuilt only once its tasks are done (refreshESPList() skips
          // while the flag is up), so the plugins go on right after that
          QMetaObject::invokeMethod(
              this,
              [this] {
                activatePendingMods();
              },
              Qt::QueuedConnection);
          return;
        }
        activatePendingMods();
      },
      RefreshCallbackGroup::CORE, RefreshCallbackMode::FORCE_WAIT_FOR_REFRESH);
}

bool OrganizerCore::reapplyHandToggles()
{
  if (m_HandDisabled.isEmpty() && m_HandEnabled.isEmpty()) {
    return false;
  }
  if (m_CurrentProfile == nullptr || m_CurrentProfile->name() != m_HandProfile) {
    clearHandToggles();
    return false;
  }
  bool changed = false;
  for (const QString& plugin : std::as_const(m_HandDisabled)) {
    if (m_PluginList.isEnabled(plugin)) {
      m_PluginList.enableESP(plugin, false);
      changed = true;
    }
  }
  for (const QString& plugin : std::as_const(m_HandEnabled)) {
    if (m_PluginList.state(plugin) == IPluginList::STATE_INACTIVE) {
      m_PluginList.enableESP(plugin, true);
      changed = true;
    }
  }
  return changed;
}

void OrganizerCore::clearHandToggles()
{
  m_HandDisabled.clear();
  m_HandEnabled.clear();
}

void OrganizerCore::activatePendingMods()
{
  // another refresh started meanwhile: its end does them
  if (m_DirectoryUpdate || m_RefreshPending) {
    activateModsAfterRefresh({});
    return;
  }
  if (m_CurrentProfile == nullptr || m_CurrentProfile->name() != m_ActivateProfile) {
    m_ActivateAfterRefresh.clear();
    clearHandToggles();
    return;
  }
  // by name: mods installed meanwhile moved the indices. A mod the
  // structure doesn't have yet (the refresh failed) waits for one that
  // has it: decided by the structure, not by the refresh's flags, so
  // the first refresh that works turns its plugins on, and not some
  // later one over what the user chose meanwhile
  QList<unsigned int> indices;
  QStringList waiting;
  for (const QString& name : std::as_const(m_ActivateAfterRefresh)) {
    const unsigned int index = ModInfo::getIndex(name);
    if (index == UINT_MAX || !m_CurrentProfile->modEnabled(index)) {
      continue;
    }
    const ModInfo::Ptr mod = ModInfo::getByIndex(index);
    if (!ownsOriginName(mod)) {
      continue;
    }
    if (!m_DirectoryStructure->originExists(ToWString(mod->internalName()))) {
      waiting.append(name);
      continue;
    }
    indices.append(index);
  }
  m_ActivateAfterRefresh.clear();
  if (!waiting.isEmpty()) {
    activateModsAfterRefresh(waiting);
  }
  if (indices.isEmpty()) {
    if (waiting.isEmpty()) {
      clearHandToggles();
    }
    return;
  }
  refreshESPList(true);
  m_PluginList.blockSignals(true);
  updateModsActiveState(indices, true);
  // the rebuild read the files, which may be older than what the user chose
  // while the mods waited (after a failed refresh nothing is saved)
  const bool kept = reapplyHandToggles();
  m_PluginList.blockSignals(false);
  if (kept) {
    m_PluginList.refreshLoadOrder();
    m_PluginListsWriter.writeImmediately(false);
  }
  if (waiting.isEmpty()) {
    clearHandToggles();
  }
  refreshBSAList();
  if (m_UserInterface != nullptr) {
    m_UserInterface->archivesWriter().writeImmediately(false);
  }
  // the archives of those mods, now enabled with their plugins: the
  // refresh read the archive list before they were (as when a mod is
  // enabled outside a refresh, see updateModsInDirectoryStructure)
  const std::vector<QString> archives = enabledArchives();
  const std::set<QString> archiveSet(archives.begin(), archives.end());
  const auto archiveContext = m_DirectoryRefresher->archiveContext(archiveSet);
  for (unsigned int index : indices) {
    const ModInfo::Ptr mod = ModInfo::getByIndex(index);
    m_DirectoryRefresher->addModBSAToStructure(
        m_DirectoryStructure, mod->internalName(),
        m_CurrentProfile->getModPriority(index), mod->absolutePath(),
        mod->archives(), archiveContext);
  }
}

void OrganizerCore::updateModInDirectoryStructure(unsigned int index,
                                                  ModInfo::Ptr modInfo)
{
  QMap<unsigned int, ModInfo::Ptr> allModInfo;
  allModInfo[index] = modInfo;
  updateModsInDirectoryStructure(allModInfo);
}

void OrganizerCore::updateModsInDirectoryStructure(
    QMap<unsigned int, ModInfo::Ptr> modInfo)
{
  std::vector<DirectoryRefresher::EntryInfo> entries;
  QElapsedTimer stage;
  stage.start();
  qint64 tFiles = 0, tPlugins = 0, tActivate = 0, tArchiveList = 0;

  for (auto idx : modInfo.keys()) {
    // MO2 Revamped: as in a full refresh, a mod named like the game's folders or
    // Overwrite stays out of the structure
    if (m_DirectoryRefresher->isReservedModEntry(modInfo[idx]->internalName(),
                                                 modInfo[idx]->absolutePath())) {
      continue;
    }
    entries.push_back({modInfo[idx]->internalName(),
                       modInfo[idx]->absolutePath(),
                       modInfo[idx]->stealFiles(),
                       {},
                       m_CurrentProfile->getModPriority(idx)});
  }

  m_DirectoryRefresher->addMultipleModsFilesToStructure(m_DirectoryStructure, entries);

  DirectoryRefresher::cleanStructure(m_DirectoryStructure);
  tFiles = stage.restart();
  // need to refresh plugin list now so we can activate esps
  refreshESPList(true);
  tPlugins = stage.restart();
  // activate all esps of the specified mod so the bsas get activated along with
  // it
  // not after a failed refresh: the plugin list wasn't rebuilt above, and each
  // plugin it doesn't know would be reported as an error
  if (m_DirectoryUpdate || m_LastRefreshFailed) {
    // MO2 Revamped: during a refresh the rebuild above only got queued, and the
    // list doesn't know the mod's plugins yet: each one was reported as "Plugin
    // not found" and plugins.txt was saved without them, so they stayed off.
    // They're switched on once a refresh that has the mod is done.
    // After a failed refresh they wait for the first one that works.
    QStringList names;
    for (const auto& info : modInfo) {
      names.append(info->internalName());
      // ticking the mod again asks for all its plugins again
      for (const QString& plugin :
           QDir(info->absolutePath())
               .entryList({QStringLiteral("*.esm"), QStringLiteral("*.esl"),
                           QStringLiteral("*.esp")},
                          QDir::Files)) {
        m_HandDisabled.remove(plugin.toLower());
      }
    }
    // the structure being built doesn't have the mods: one more refresh after it
    if (m_DirectoryUpdate) {
      m_RefreshPending = true;
    }
    activateModsAfterRefresh(names);
  } else {
    m_PluginList.blockSignals(true);
    updateModsActiveState(modInfo.keys(), true);
    m_PluginList.blockSignals(false);
  }
  tActivate = stage.restart();
  // now we need to refresh the bsa list and save it so there is no confusion
  // about what archives are available and active
  refreshBSAList();
  if (m_UserInterface != nullptr) {
    m_UserInterface->archivesWriter().writeImmediately(false);
  }
  tArchiveList = stage.restart();

  // MO2 Revamped: the archives handed over, not through setMods(), which waited
  // for a running refresh to end (the window froze when a mod was enabled then)
  const std::vector<QString> archives = enabledArchives();
  const std::set<QString> archiveSet(archives.begin(), archives.end());
  // the load order and the archives converted once, not for every mod
  const auto archiveContext = m_DirectoryRefresher->archiveContext(archiveSet);

  // finally also add files from bsas to the directory structure
  for (auto idx : modInfo.keys()) {
    if (m_DirectoryRefresher->isReservedModEntry(modInfo[idx]->internalName(),
                                                 modInfo[idx]->absolutePath())) {
      continue;
    }
    m_DirectoryRefresher->addModBSAToStructure(
        m_DirectoryStructure, modInfo[idx]->internalName(),
        m_CurrentProfile->getModPriority(idx), modInfo[idx]->absolutePath(),
        modInfo[idx]->archives(), archiveContext);
  }
  log::debug("mods added: files {} ms, plugin list {} ms, plugins on {} ms, archive "
             "list {} ms, archive contents {} ms",
             tFiles, tPlugins, tActivate, tArchiveList, stage.elapsed());
}

void OrganizerCore::loggedInAction(QWidget* parent, std::function<void()> f)
{
  if (NexusInterface::instance().getAccessManager()->validated()) {
    f();
  } else if (!m_Settings.network().offlineMode()) {
    // MO2 Revamped: the Nexus sign-in (OAuth) or the API key
    if (GlobalSettings::hasNexusCredentials()) {
      doAfterLogin([f] {
        f();
      });
      NexusInterface::instance().getAccessManager()->startStoredCheck();
    } else {
      MessageDialog::showMessage(tr("You need to be logged in with Nexus"), parent, true);
    }
  }
}

PluginContainer& OrganizerCore::pluginContainer() const
{
  return *m_PluginContainer;
}

GameFeatures& OrganizerCore::gameFeatures() const
{
  return pluginContainer().gameFeatures();
}

IPluginGame const* OrganizerCore::managedGame() const
{
  return m_GamePlugin;
}

IOrganizer const* OrganizerCore::managedGameOrganizer() const
{
  return m_PluginContainer->requirements(m_GamePlugin).m_Organizer;
}

std::vector<QString> OrganizerCore::enabledArchives()
{
  std::vector<QString> result;
  m_ArchivesUnreadable = false;
  if (settings().archiveParsing()) {
    QFile archiveFile(m_CurrentProfile->getArchivesFileName());
    if (archiveFile.open(QIODevice::ReadOnly)) {
      // MO2 Revamped: read whole; line by line, a read that failed (part of the file
      // held by another program) gave empty lines for ever and MO2 hung. Nothing is
      // taken from a part of it
      QByteArray content = archiveFile.readAll();
      if (archiveFile.error() != QFileDevice::NoError) {
        log::error("the archive list '{}' can't be read: {}",
                   QDir::toNativeSeparators(archiveFile.fileName()),
                   archiveFile.errorString());
        m_ArchivesUnreadable = true;
        return result;
      }
      QBuffer list(&content);
      list.open(QIODevice::ReadOnly);
      while (!list.atEnd()) {
        result.push_back(QString::fromUtf8(list.readLine()).trimmed());
      }
    } else if (archiveFile.exists()) {
      // there, and another program holds all of it
      log::error("the archive list '{}' can't be read: {}",
                 QDir::toNativeSeparators(archiveFile.fileName()),
                 archiveFile.errorString());
      m_ArchivesUnreadable = true;
    }
  }
  return result;
}

void OrganizerCore::setDirectoryRefreshDeferred(bool deferred)
{
  if (m_DeferDirectoryRefresh == deferred) {
    return;
  }
  m_DeferDirectoryRefresh = deferred;
  log::debug("directory refreshes {}", deferred ? "deferred" : "no longer deferred");
  if (!deferred && m_DirectoryRefreshWaiting) {
    m_DirectoryRefreshWaiting = false;
    if (m_DirectoryUpdate) {
      m_RefreshPending = true;
    } else {
      refreshDirectoryStructure();
    }
  }
}

void OrganizerCore::refreshDirectoryStructure()
{
  if (m_DeferDirectoryRefresh) {
    m_DirectoryRefreshWaiting = true;
    return;
  }

  if (m_DirectoryUpdate) {
    log::debug("can't refresh, already in progress");
    return;
  }

  log::debug("refreshing structure");
  m_DirectoryUpdate = true;
  TesterEvents::begin("vfs.refresh");

  try {
    m_CurrentProfile->writeModlistNow(true);
    const auto activeModList = m_CurrentProfile->getActiveMods();
    const auto archives      = enabledArchives();

    m_DirectoryRefresher->setMods(activeModList,
                                  std::set<QString>(archives.begin(), archives.end()));
  } catch (...) {
    // no refresh starts: left set, every later refresh would be refused and
    // waitForDirectoryRefresh() (before each launch) would never return
    m_DirectoryUpdate = false;
    throw;
  }  // cov-exclude: never reached, the line before always throws

  // runs refresh() in a thread
  QTimer::singleShot(0, m_DirectoryRefresher.get(), &DirectoryRefresher::refresh);
}

void OrganizerCore::waitForDirectoryRefresh()
{
  // a deferred rebuild runs now, and none is deferred until the wait ends:
  // what waits needs the current structure
  const bool deferred     = m_DeferDirectoryRefresh;
  m_DeferDirectoryRefresh = false;
  const auto keepDeferral = qScopeGuard([this, deferred] {
    m_DeferDirectoryRefresh = deferred;
  });
  if (m_DirectoryRefreshWaiting) {
    m_DirectoryRefreshWaiting = false;
    if (m_DirectoryUpdate) {
      m_RefreshPending = true;
    } else {
      refreshDirectoryStructure();
    }
  }
  // a loop: another refresh can follow the one that just ended
  while (m_DirectoryUpdate) {
    log::debug("waiting until the directory refresh finishes");
    QEventLoop loop;
    connect(this, &OrganizerCore::directoryStructureReady, &loop, &QEventLoop::quit,
            Qt::ConnectionType::QueuedConnection);

    // negative when MO2 is exiting: no event runs any more, so the refresh
    // can't be seen to end and this would spin
    // Once exit has been confirmed, prevent edits and new installs during
    // this nested wait. Ordinary refreshes remain interactive.
    const auto flags = ModOrganizerExiting() ? QEventLoop::ExcludeUserInputEvents
                                            : QEventLoop::AllEvents;
    if (loop.exec(flags) < 0) {
      break;
    }
  }
}

void OrganizerCore::onDirectoryRefreshFailed()
{
  // the previous structure stays; without this MO2 would believe the refresh
  // never ended, and every launch would wait for it
  log::debug("the directory refresh failed, keeping the previous structure");
  TesterEvents::record(QStringLiteral("vfs.refresh"), TesterEvents::Result::Failed,
                       QStringLiteral("the refresh failed, the previous files stay"),
                       TesterEvents::elapsed("vfs.refresh"));
  m_LastRefreshFailed = true;
  m_DirectoryUpdate   = false;
  m_RefreshPending    = false;
  emit directoryStructureReady();
}

void OrganizerCore::deleteStructures(std::vector<DirectoryEntry*> structures)
{
  if (m_StructureDeleter.joinable()) {
    m_StructureDeleter.join();
  }

  m_StructureDeleter = MOShared::startSafeThread([structures = std::move(structures)] {
    log::debug("structure deleter thread start");
    for (DirectoryEntry* structure : structures) {
      delete structure;
    }
    log::debug("structure deleter thread done");
  });
}

void OrganizerCore::releaseStructureHold()
{
  if (--m_StructureHolds > 0) {
    return;
  }
  if (!m_HeldStructures.empty()) {
    deleteStructures(std::exchange(m_HeldStructures, {}));
  }
  if (std::exchange(m_RefreshWhenReleased, false)) {
    refreshAfterGiveBack();
  }
}

void OrganizerCore::onDirectoryRefreshed()
{
  log::debug("directory refreshed, finishing up");
  TimeThis tt("OrganizerCore::onDirectoryRefreshed()");

  DirectoryEntry* newStructure = m_DirectoryRefresher->stealDirectoryStructure();
  Q_ASSERT(newStructure != m_DirectoryStructure);

  if (newStructure == nullptr) {
    // TODO: don't know why this happens, this slot seems to get called twice
    // with only one emit
    return;
  }

  std::swap(m_DirectoryStructure, newStructure);

  // trees plugins still hold point into the old structure, deleted below
  m_VirtualFileTreeValid->store(false);
  m_VirtualFileTreeValid = std::make_shared<std::atomic<bool>>(true);
  m_VirtualFileTree.invalidate();

  // MO2 Revamped: the mod information and Sync Overwrite windows keep pointers into
  // it; a refresh that came while one was open freed them under it
  if (m_StructureHolds > 0) {
    m_HeldStructures.push_back(newStructure);
  } else {
    deleteStructures({newStructure});
  }

  log::debug("clearing caches");
  for (int i = 0; i < m_ModList.rowCount(); ++i) {
    ModInfo::Ptr modInfo = ModInfo::getByIndex(i);
    modInfo->clearCaches();
  }

  // needs to be done before post refresh tasks
  m_DirectoryUpdate = false;

  log::debug("running post refresh tasks");
  // run from a copy: one registered by these callbacks waits for the next
  // refresh, where clearing the list afterwards would have dropped it
  boost::signals2::signal<void()> callbacks;
  callbacks.swap(m_OnNextRefreshCallbacks);
  const unsigned int rebuildsBefore = m_ESPListRebuilds;
  callbacks();

  // only now: a save queued while the last refresh had failed would write a
  // plugin list that may be another profile's. refreshLists() rebuilds it
  m_LastRefreshFailed = false;

  if (m_CurrentProfile != nullptr) {
    if (m_ESPListRebuilds != rebuildsBefore) {
      // MO2 Revamped: a task above (after a program ran, a mod was enabled)
      // already rebuilt the plugin list from this structure; a second rebuild
      // reset the list again and cost as long as the first
      log::debug("refreshing lists (plugins already rebuilt)");
      if (m_DirectoryStructure->isPopulated()) {
        refreshBSAList();
      }
    } else {
      log::debug("refreshing lists");
      refreshLists();
    }
    // MO2 Revamped: the plugins switched by hand after a failed refresh, which the
    // rebuild read back from the files as they were; saved now that it works
    m_PluginList.blockSignals(true);
    const bool kept = reapplyHandToggles();
    m_PluginList.blockSignals(false);
    if (kept) {
      m_PluginList.refreshLoadOrder();
      m_PluginListsWriter.writeImmediately(false);
    }
    // mods still waiting for their plugins keep them until they are done
    if (m_ActivateAfterRefresh.isEmpty()) {
      clearHandToggles();
    }
  }

  emit directoryStructureReady();

  // MO2 Revamped: Tester mode: the mods' files and their conflicts were
  // worked out again
  if (TesterEvents::active()) {
    TesterEvents::record(QStringLiteral("vfs.refresh"), TesterEvents::Result::Ok,
                         QStringLiteral("%1 mods, %2 files")
                             .arg(m_CurrentProfile != nullptr
                                      ? m_CurrentProfile->getActiveMods().size()
                                      : 0)
                             .arg(m_DirectoryStructure->getFileRegister()->highestCount()),
                         TesterEvents::elapsed("vfs.refresh"));
  }

  log::debug("refresh done");
  if (m_ProfileSwitch.isValid() && !m_RefreshPending) {
    log::debug("profile switch: ready after {} ms", m_ProfileSwitch.elapsed());
    m_ProfileSwitch.invalidate();
  }

  // not when something above already started one: it may not include the change
  // that set this, and its own end looks at this again
  if (m_RefreshPending && !m_DirectoryUpdate) {
    m_RefreshPending = false;
    log::debug("mods changed during the refresh, refreshing again");
    refreshDirectoryStructure();
  }
}

void OrganizerCore::modFilesRenamed(const std::vector<unsigned int>& mods)
{
  for (const unsigned int index : mods) {
    ModInfo::getByIndex(index)->diskContentModified();
  }
  clearCaches(mods);
  m_ModList.notifyChange(-1);
}

void OrganizerCore::clearCaches(std::vector<unsigned int> const& indices) const
{
  const auto insert = [](auto& dest, const auto& from) {
    dest.insert(from.begin(), from.end());
  };
  std::set<unsigned int> allIndices;
  for (const auto index : indices) {
    ModInfo::Ptr modInfo = ModInfo::getByIndex(index);

    if (m_CurrentProfile->modEnabled(index)) {
      // if the mod is enabled, we need to first clear its cache so that
      // getModOverwrite(), ..., returns the newly conflicting mods (in case
      // the mod just got enabled)
      modInfo->clearCaches();
      insert(allIndices, modInfo->getModOverwrite());
      insert(allIndices, modInfo->getModOverwritten());
      insert(allIndices, modInfo->getModArchiveOverwrite());
      insert(allIndices, modInfo->getModArchiveOverwritten());
      insert(allIndices, modInfo->getModArchiveLooseOverwrite());
      insert(allIndices, modInfo->getModArchiveLooseOverwritten());
    } else {
      // if the mod is disabled, we need to first fetch the conflicting
      // mods, and then clear the cache
      insert(allIndices, modInfo->getModOverwrite());
      insert(allIndices, modInfo->getModOverwritten());
      insert(allIndices, modInfo->getModArchiveOverwrite());
      insert(allIndices, modInfo->getModArchiveOverwritten());
      insert(allIndices, modInfo->getModArchiveLooseOverwrite());
      insert(allIndices, modInfo->getModArchiveLooseOverwritten());
      modInfo->clearCaches();
    }
  }

  for (auto& index : allIndices) {
    ModInfo::getByIndex(index)->clearCaches();
  }
}

void OrganizerCore::modPrioritiesChanged(const QModelIndexList& indices)
{
  // the structure in use now is replaced when the refresh ends
  if (m_DirectoryUpdate) {
    m_RefreshPending = true;
  }

  for (unsigned int i = 0; i < currentProfile()->numMods(); ++i) {
    int priority = currentProfile()->getModPriority(i);
    if (currentProfile()->modEnabled(i)) {
      ModInfo::Ptr modInfo = ModInfo::getByIndex(i);
      const std::wstring origin = MOBase::ToWString(modInfo->internalName());
      // not there yet when it was enabled while a refresh was running: the
      // lookup would throw and skip the rest
      if (!ownsOriginName(modInfo) || !directoryStructure()->originExists(origin)) {
        continue;
      }
      // priorities in the directory structure are one higher because data is 0
      directoryStructure()->getOriginByName(origin).setPriority(priority + 1);
    }
  }
  refreshBSAList();
  currentProfile()->writeModlist();
  directoryStructure()->getFileRegister()->sortOrigins();

  std::vector<unsigned int> vindices;

  for (auto& idx : indices) {
    vindices.push_back(idx.data(ModList::IndexRole).toInt());
  }

  clearCaches(vindices);
  refreshForGameArchives();
}

// MO2 Revamped: a game whose plugin lists its own archives' files
// (gamearchives.h) gives them an order of its own, from the mods' priorities
// and what they need: a mod moved, turned on or off makes a full refresh, which
// asks the plugin again (the quick update of the structure in use would keep
// the old order, and leave out the archives of a mod turned on)
bool OrganizerCore::refreshForGameArchives()
{
  const IPluginGame* game = managedGame();
  if (game == nullptr || !settings().archiveParsing() ||
      !GameArchives::declares(static_cast<const QObject*>(game))) {
    return false;
  }
  refreshDirectoryStructure();
  return true;
}

// MO2 Revamped: the origins take the profile's priorities, and the files'
// origins are sorted again. Every file of the list was sorted at each toggle
// (~100 ms with 3666 mods), but turning mods on or off moves no priority: the
// files of a mod turned on were added to the sorted lists by addOrigin, and a
// mod turned off was only taken out of them. So all files are sorted only when
// a priority moved, and otherwise just those of the mods that changed.
bool OrganizerCore::syncOriginPriorities(const std::vector<unsigned int>& changedMods)
{
  bool moved = false;
  for (unsigned int i = 0; i < m_CurrentProfile->numMods(); ++i) {
    ModInfo::Ptr modInfo    = ModInfo::getByIndex(i);
    const std::wstring name = ToWString(modInfo->internalName());
    if (ownsOriginName(modInfo) && m_DirectoryStructure->originExists(name)) {
      // priorities in the directory structure are one higher because data is
      // 0
      FilesOrigin& origin = m_DirectoryStructure->getOriginByName(name);
      const int priority  = m_CurrentProfile->getModPriority(i) + 1;
      if (origin.getPriority() != priority) {
        origin.setPriority(priority);
        moved = true;
      }
    }
  }

  if (moved) {
    m_DirectoryStructure->getFileRegister()->sortOrigins();
    return true;
  }

  for (unsigned int i : changedMods) {
    ModInfo::Ptr modInfo    = ModInfo::getByIndex(i);
    const std::wstring name = ToWString(modInfo->internalName());
    if (ownsOriginName(modInfo) && m_DirectoryStructure->originExists(name)) {
      for (const FileEntryPtr& file :
           m_DirectoryStructure->getOriginByName(name).getFiles()) {
        file->sortOrigins();
      }
    }
  }
  return false;
}

void OrganizerCore::modStatusChanged(unsigned int index)
{
  TimeThis tt("OrganizerCore::modStatusChanged()");
  QElapsedTimer stage;
  stage.start();
  // the structure in use now is replaced when the refresh ends
  if (m_DirectoryUpdate) {
    m_RefreshPending = true;
  }

  try {
    ModInfo::Ptr modInfo = ModInfo::getByIndex(index);
    const unsigned int rebuildsBefore = m_ESPListRebuilds;
    const bool enabled                = m_CurrentProfile->modEnabled(index);
    if (enabled) {
      updateModInDirectoryStructure(index, modInfo);
    } else {
      updateModActiveState(index, false);
      const qint64 tPlugins = stage.elapsed();
      if (ownsOriginName(modInfo) &&
          m_DirectoryStructure->originExists(ToWString(modInfo->internalName()))) {
        FilesOrigin& origin =
            m_DirectoryStructure->getOriginByName(ToWString(modInfo->internalName()));
        origin.enable(false);
      }
      if (m_UserInterface != nullptr) {
        m_UserInterface->archivesWriter().write();
      }
      log::debug("mod disabled: plugins off {} ms, origin off {} ms", tPlugins,
                 stage.elapsed() - tPlugins);
    }

    const qint64 tStructure = stage.restart();
    const bool moved         = syncOriginPriorities({index});
    const qint64 tPriorities = stage.restart();

    // MO2 Revamped: enabling already rebuilt the plugin list from the updated
    // structure (and activated the mod's plugins); a second rebuild cost as
    // much as the first, ~0.3-0.7 s with a list of thousands of plugins. Not
    // when the priorities synced after it changed which mod a plugin comes from
    if (enabled) {
      refreshListsAfterToggle(m_ESPListRebuilds != rebuildsBefore && !moved &&
                              pluginOriginsCurrent({index}));
    } else {
      refreshListsAfterDisable({index}, moved);
    }
    const qint64 tLists = stage.restart();
    clearCaches({index});
    m_ModList.notifyModStateChanged({index});
    log::debug("mod toggle: structure {} ms, priorities {} ms, lists {} ms, caches and "
               "view {} ms",
               tStructure, tPriorities, tLists, stage.elapsed());
    refreshForGameArchives();

  } catch (const std::exception& e) {
    reportError(tr("failed to update mod list: %1").arg(e.what()));
  }
}

void OrganizerCore::modStatusChanged(QList<unsigned int> index)
{
  TimeThis tt("OrganizerCore::modStatusChanged(list)");
  // the structure in use now is replaced when the refresh ends
  if (m_DirectoryUpdate) {
    m_RefreshPending = true;
  }

  try {
    const unsigned int rebuildsBefore = m_ESPListRebuilds;
    QMap<unsigned int, ModInfo::Ptr> modsToEnable;
    QMap<unsigned int, ModInfo::Ptr> modsToDisable;
    std::vector<unsigned int> vindices;
    for (auto idx : index) {
      if (m_CurrentProfile->modEnabled(idx)) {
        modsToEnable[idx] = ModInfo::getByIndex(idx);
      } else {
        modsToDisable[idx] = ModInfo::getByIndex(idx);
      }
      vindices.push_back(idx);
    }
    if (!modsToEnable.isEmpty()) {
      updateModsInDirectoryStructure(modsToEnable);
    }
    if (!modsToDisable.isEmpty()) {
      updateModsActiveState(modsToDisable.keys(), false);
      for (auto idx : modsToDisable.keys()) {
        if (ownsOriginName(modsToDisable[idx]) &&
            m_DirectoryStructure->originExists(ToWString(modsToDisable[idx]->internalName()))) {
          FilesOrigin& origin = m_DirectoryStructure->getOriginByName(
              ToWString(modsToDisable[idx]->internalName()));
          origin.enable(false);
        }
      }
      if (m_UserInterface != nullptr) {
        m_UserInterface->archivesWriter().write();
      }
    }

    const bool moved = syncOriginPriorities(vindices);

    // only enabled ones: a mod disabled after the rebuild above still has to
    // leave the plugin list
    if (modsToEnable.isEmpty()) {
      refreshListsAfterDisable(vindices, moved);
    } else {
      refreshListsAfterToggle(modsToDisable.isEmpty() &&
                              m_ESPListRebuilds != rebuildsBefore && !moved &&
                              pluginOriginsCurrent(vindices));
    }
    clearCaches(vindices);
    m_ModList.notifyModStateChanged(index);
    refreshForGameArchives();

  } catch (const std::exception& e) {
    reportError(tr("failed to update mod list: %1").arg(e.what()));
  }
}

void OrganizerCore::loginSuccessful(bool necessary)
{
  // MO2 Revamped: only when something was waiting for it (a download, an
  // update check the user asked for). Signing in with the saved key at every
  // start needs no notice: the status bar shows the connection, and the
  // notice came up over the first start's theme question
  // A queued NXM download already announces its own start or failure.
  const bool downloadOnly = !m_PendingDownloads.isEmpty() && m_PostLoginTasks.empty();
  if (necessary && (!m_PendingDownloads.isEmpty() || !m_PostLoginTasks.empty()) &&
      !(downloadOnly && mo2r::wine::nativeWine())) {
    MessageDialog::showMessage(tr("Signed in to Nexus Mods"), qApp->activeWindow());
  }
  for (QString url : m_PendingDownloads) {
    downloadRequestedNXM(url);
  }
  m_PendingDownloads.clear();
  for (auto task : m_PostLoginTasks) {
    task();
  }

  m_PostLoginTasks.clear();
  NexusInterface::instance().loginCompleted();
}

void OrganizerCore::loginFailed(const QString& message)
{
  qCritical().nospace().noquote() << "Nexus API validation failed: " << message;

  // a refused key: asking to try the same key again would only loop
  const bool refused = message.startsWith(nexusKeyRefusedMessage());
  if (refused) {
    QMessageBox::warning(qApp->activeWindow(), tr("Nexus sign-in"), message + ".");
    for (QString url : m_PendingDownloads) {
      downloadRequestedNXM(url);
    }
    m_PendingDownloads.clear();
    m_PostLoginTasks.clear();
    NexusInterface::instance().loginCompleted();
    return;
  }

  if (QMessageBox::question(qApp->activeWindow(), tr("Login failed"),
                            tr("Login failed, try again?")) == QMessageBox::Yes) {
    if (nexusApi(true)) {
      return;
    }
  }

  if (!m_PendingDownloads.isEmpty()) {
    MessageDialog::showMessage(
        tr("login failed: %1. Download will not be associated with an account")
            .arg(message),
        qApp->activeWindow(), true);
    for (QString url : m_PendingDownloads) {
      downloadRequestedNXM(url);
    }
    m_PendingDownloads.clear();
  } else {
    MessageDialog::showMessage(tr("login failed: %1").arg(message),
                               qApp->activeWindow(), true);
    m_PostLoginTasks.clear();
  }
  NexusInterface::instance().loginCompleted();
}

void OrganizerCore::syncOverwrite()
{
  // the dialog keeps the structure it is given: one a refresh in progress
  // replaces (and frees) right after would be read when it applies
  waitForDirectoryRefresh();
  const StructureHold hold(*this);

  ModInfo::Ptr modInfo = ModInfo::getOverwrite();
  const QString mods   = QDir::fromNativeSeparators(m_Settings.paths().mods());
  SyncOverwriteDialog syncDialog(modInfo->absolutePath(), m_DirectoryStructure, mods,
                                 qApp->activeWindow());
  if (syncDialog.exec() == QDialog::Accepted) {
    syncDialog.apply(mods);
    modInfo->diskContentModified();
    if (m_DirectoryUpdate) {
      m_RefreshPending = true;
    }
    refreshDirectoryStructure();
  }
}

QString OrganizerCore::oldMO1HookDll() const
{
  if (auto extender = gameFeatures().gameFeature<ScriptExtender>()) {
    QString hookdll =
        QDir::toNativeSeparators(managedGame()->dataDirectory().absoluteFilePath(
            extender->PluginPath() + "/hook.dll"));
    if (QFile(hookdll).exists())
      return hookdll;
  }
  return QString();
}

std::vector<unsigned int> OrganizerCore::activeProblems() const
{
  std::vector<unsigned int> problems;
  const auto& hookdll = oldMO1HookDll();
  if (!hookdll.isEmpty()) {
    // This warning will now be shown every time the problems are checked, which is a
    // bit of a "log spam". But since this is a sever error which will most likely make
    // the game crash/freeze/etc. and is very hard to diagnose,  this "log spam" will
    // make it easier for the user to notice the warning.
    log::warn("hook.dll found in game folder: {}", hookdll);
    problems.push_back(PROBLEM_MO1SCRIPTEXTENDERWORKAROUND);
  }
  // MO2 Revamped: files of a Wabbajack list's manual steps not in the game's
  // folder (read on the interface thread, where the notifications ask)
  if (QThread::currentThread() == thread() &&
      Wabbajack::manualFilesReminder(const_cast<OrganizerCore&>(*this)) > 0) {
    problems.push_back(PROBLEM_WABBAJACKMANUALFILES);
  }
  // only a drive that can't make hard links; a game on another drive than the
  // instance is copied to by design
  if (m_DeployCopiesForLinks > 0 && !m_DeployCopiesAcrossDrives) {
    problems.push_back(PROBLEM_DEPLOYCOPIES);
  }
  return problems;
}

QString OrganizerCore::shortDescription(unsigned int key) const
{
  switch (key) {
  case PROBLEM_MO1SCRIPTEXTENDERWORKAROUND: {
    return tr(
        "MO1 \"Script Extender\" load mechanism has left hook.dll in your game folder");
  } break;
  case PROBLEM_WABBAJACKMANUALFILES: {
    return tr("Files of the Wabbajack list's manual steps aren't in the game folder");
  } break;
  case PROBLEM_DEPLOYCOPIES: {
    return tr("The game's files are copied, not linked, on each start");
  } break;
  default: {
    return tr("Description missing");
  } break;
  }
}

QString OrganizerCore::fullDescription(unsigned int key) const
{
  switch (key) {
  case PROBLEM_MO1SCRIPTEXTENDERWORKAROUND: {
    return tr("<a href=\"%1\">hook.dll</a> has been found in your game folder (right "
              "click to copy the full path). "
              "This is most likely a leftover of setting the ModOrganizer 1 load "
              "mechanism to \"Script Extender\", "
              "in which case you must remove this file either by changing the load "
              "mechanism in ModOrganizer 1 or by manually removing the file. "
              "Otherwise, the game may fail to start or crash.")
        .arg(oldMO1HookDll());
    break;
  }
  case PROBLEM_WABBAJACKMANUALFILES: {
    return Wabbajack::manualFilesDescription(const_cast<OrganizerCore&>(*this));
  }
  case PROBLEM_DEPLOYCOPIES: {
    return tr("When the game starts, MO2 puts the profile's files in the game's folders "
              "as hard links: no copies, nothing written. The last start copied %1 files "
              "instead, because the drive of MO2's instance (%2) can't make hard links "
              "(FAT32, exFAT, a network drive). It works, but each start takes longer "
              "and uses more space.<br><br>To fix it, keep the instance and its mods on "
              "an NTFS drive (Settings &gt; Paths).")
        .arg(m_DeployCopiesForLinks.load())
        .arg(m_DeployCopiesVolume.toHtmlEscaped());
  }
  default: {
    return tr("Description missing");
  } break;
  }
}

bool OrganizerCore::hasGuidedFix(unsigned int key) const
{
  return key == PROBLEM_WABBAJACKMANUALFILES;
}

void OrganizerCore::startGuidedFix(unsigned int key) const
{
  if (key == PROBLEM_WABBAJACKMANUALFILES) {
    QWidget* parent = QApplication::activeModalWidget();
    if (parent == nullptr) {
      parent = QApplication::activeWindow();
    }
    Wabbajack::showManualSteps(parent, const_cast<OrganizerCore&>(*this));
  }
}

bool OrganizerCore::saveCurrentLists()
{
  if (m_DirectoryUpdate) {
    log::warn("not saving lists during directory update");
    return false;
  }

  if (m_LastRefreshFailed) {
    log::warn("not saving lists after a failed directory update");
    return false;
  }

  try {
    // Consume a pending timer when performing the same write explicitly.
    m_PluginListsWriter.writeImmediately(false);
    if (m_UserInterface != nullptr) {
      m_UserInterface->archivesWriter().write();
    }
  } catch (const std::exception& e) {
    reportError(tr("failed to save load order: %1").arg(e.what()));
  }

  return true;
}

void OrganizerCore::savePluginList()
{
  // MO2 Revamped: a save that waits for a refresh is for the profile that was
  // current then; after a switch, the list it would write is that profile's
  // and the files are the new one's
  const QString profile =
      m_CurrentProfile != nullptr ? m_CurrentProfile->absolutePath() : QString();
  const auto save = [this, profile]() {
        if (m_LastRefreshFailed) {
          log::warn("not saving the plugin list after a failed directory update");
          return;
        }
        if (m_CurrentProfile == nullptr ||
            m_CurrentProfile->absolutePath().compare(profile, Qt::CaseInsensitive) != 0) {
          log::warn("not saving the plugin list of profile '{}' into another one",
                    profile);
          return;
        }

        QElapsedTimer stage;
        stage.start();
        m_PluginListSaveFailed =
            !m_PluginList.saveTo(m_CurrentProfile->getLockedOrderFileName());
        const qint64 tLists = stage.restart();

        // MO2 Revamped: the plugins whose file time (their load order, for the
        // games using it) couldn't be set are named, once per change
        QStringList locked;
        m_PluginList.saveLoadOrder(*m_DirectoryStructure, &locked);
        log::debug("plugin lists saved: lists {} ms, file dates {} ms", tLists,
                   stage.elapsed());
        if (locked != m_UndatedPlugins) {
          m_UndatedPlugins = locked;
          if (!locked.isEmpty()) {
            MessageDialog::showMessage(
                tr("These plugins are open in another program, so their load order "
                   "couldn't be set: %1. Close the program (the game, xEdit) and "
                   "refresh.")
                    .arg(locked.join(", ")),
                qApp->activeWindow(), true);
          }
        }
  };
  if (m_SavePluginListNow) {
    save();
  } else {
    onNextRefresh(save, RefreshCallbackGroup::CORE,
                  RefreshCallbackMode::RUN_NOW_IF_POSSIBLE);
  }
}

void OrganizerCore::saveCurrentProfile()
{
  if (m_CurrentProfile == nullptr) {
    return;
  }

  m_CurrentProfile->writeModlist();
  m_CurrentProfile->fillEmptyGamePrefs();
  m_CurrentProfile->createTweakedIniFile();
  saveCurrentLists();
  storeSettings();
}

ProcessRunner OrganizerCore::processRunner()
{
  return ProcessRunner(*this, m_UserInterface);
}

bool OrganizerCore::beforeRun(
    const QFileInfo& binary, const QDir& cwd, const QString& arguments,
    const QString& profileName, const QString& customOverwrite,
    const QList<MOBase::ExecutableForcedLoadSetting>& forcedLibraries)
{
  if (turnAwayWhilePreparing(binary.fileName())) {
    return false;
  }

  // MO2 Revamped: a start with the VFS while a real deployment of this
  // instance is still in place (the setting switched back to vfs, or a start
  // in the seconds after the game): what was placed goes back first, so the
  // program isn't taken for one running on it and the game's folders hold
  // only the user's files under the VFS
  if (!giveBackDeploymentForVfs()) {
    log::warn("deploy: {} isn't started: the profile's files are still in the game's "
              "folders for a program that runs on them",
              binary.fileName());
    if (m_UserInterface != nullptr) {
      MessageDialog::showMessage(
          tr("%1 can't start with the virtual file system while the profile's files are "
             "still in the game's folders for a program that runs on them. Close that "
             "program and try again.")
              .arg(binary.fileName()),
          m_UserInterface->mainWindow(), true);
    }
    return false;
  }

  saveCurrentProfile();

  waitForDirectoryRefresh();

  // need to make sure all data is saved before we start the application
  if (m_CurrentProfile != nullptr) {
    m_CurrentProfile->writeModlistNow(true);
  }

  if (!m_AboutToRun(binary.absoluteFilePath(), cwd, arguments)) {
    log::debug("start of \"{}\" cancelled by plugin", binary.absoluteFilePath());
    return false;
  }

  try {
    m_USVFS.updateMapping(fileMapping(profileName, customOverwrite));
    m_USVFS.updateForcedLibraries(forcedLibraries);
  } catch (const UsvfsConnectorException& e) {
    log::debug("{}", e.what());
    return false;
  } catch (const std::exception& e) {
    QWidget* w = nullptr;
    if (m_UserInterface) {
      w = m_UserInterface->mainWindow();
    }
    QMessageBox::warning(w, tr("Error"), e.what());
    return false;
  }

  return true;
}

void OrganizerCore::afterRun(const QFileInfo& binary, DWORD exitCode)
{
  // need to remove our stored load order because it may be outdated if a
  // foreign tool changed the file time. After removing that file,
  // refreshESPList will use the file time as the order.
  // MO2 Revamped: not while a plugin couldn't be dated: the file times aren't the
  // user's order then, and they would replace it
  if (managedGame()->loadOrderMechanism() ==
          IPluginGame::LoadOrderMechanism::FileTime &&
      m_UndatedPlugins.isEmpty()) {
    log::debug("removing loadorder.txt");
    QFile::remove(m_CurrentProfile->getLoadOrderFileName());
  }

  // MO2 Revamped: the copy fallback's files out of the game folder, once the
  // last program in the VFS has ended (a changed one goes to Overwrite/Root)
  restoreRootCopies();


  // what the program wrote isn't in a refresh that is already running
  if (m_DirectoryUpdate) {
    m_RefreshPending = true;
  }
  refreshDirectoryStructure();

  refreshESPList(true);
  savePluginList();
  cycleDiagnostics();

  // These callbacks should not fiddle with directory structure and ESPs.
  m_FinishedRun(binary.absoluteFilePath(), exitCode);
}

ProcessRunner::Results OrganizerCore::waitForAllUSVFSProcesses(UILocker::Reasons reason)
{
  return processRunner().waitForAllUSVFSProcessesWithLock(reason);
}

// MO2 Revamped: Root Builder's plugin name is "RootBuilder"; "Root Builder" is
// its display name, kept in case a version names itself so
static bool rootBuilderEnabled(const PluginContainer& plugins)
{
  return plugins.isEnabled(QStringLiteral("RootBuilder")) ||
         plugins.isEnabled(QStringLiteral("Root Builder"));
}

// MO2 Revamped: whether a mod's Root/ folder is Root Builder's layout (files for
// the game's own folder): only where the data folder is the game folder itself
// (Baldur's Gate 3, Cyberpunk 2077) or the game's one data folder (Data in the
// Bethesda games, Data Files in Morrowind). Where it holds one folder per mod
// (Stardew Valley's Mods, Bannerlord's Modules, ...), root/ is mod content.
// A game plugin can also ask for it with its setting root_folder_to_game_folder
// (The Witcher 3: mods go to Mods, their DLC and menu files to the game folder).
static bool modsUseRootFolder(const IPluginGame* game, const Settings& settings)
{
  if (settings.plugins()
          .setting(game->name(), QStringLiteral("root_folder_to_game_folder"))
          .toBool()) {
    return true;
  }
  const QString relative = QDir::cleanPath(
      game->gameDirectory().relativeFilePath(game->dataDirectory().absolutePath()));
  static const QStringList dataFolders = {QStringLiteral("."), QStringLiteral("Data"),
                                          QStringLiteral("Data Files")};
  return dataFolders.contains(relative, Qt::CaseInsensitive);
}

// MO2 Revamped: where the copy fallback keeps a Root file a program changed:
// Overwrite/Root, or Overwrite itself where the data folder is the game folder
// (fileMapping() maps them so)
static QString overwriteGameRoot(const Settings& settings, const IPluginGame* game)
{
  const bool dataIsRoot =
      QDir::cleanPath(game->dataDirectory().absolutePath())
          .compare(QDir::cleanPath(game->gameDirectory().absolutePath()),
                   Qt::CaseInsensitive) == 0;
  return dataIsRoot ? settings.paths().overwrite()
                    : settings.paths().overwrite() + QStringLiteral("/Root");
}

RootLaunch::Plan OrganizerCore::planRootLaunch(
    const QString& profileName, const QFileInfo& binary, const QString& arguments,
    const QList<MOBase::ExecutableForcedLoadSetting>& forcedLibraries)
{
  const IPluginGame* game = managedGame();
  if (game == nullptr || m_PluginContainer == nullptr ||
      rootBuilderEnabled(*m_PluginContainer) || !modsUseRootFolder(game, m_Settings)) {
    return {};
  }

  // only a program in the game folder, or one in a mod (a Root-only one): a
  // tool in its own folder (LOOT, xEdit) needs nothing from Root
  const QString gameDir = game->gameDirectory().absolutePath();
  if (!RootLaunch::concerns(binary.absoluteFilePath(), gameDir, m_Settings.paths().mods(),
                            m_Settings.paths().overwrite())) {
    return {};
  }

  // the run's profile's Root folders in fileMapping()'s order, lowest first,
  // and Overwrite/Root last. The current profile's list as it is now (a mod
  // switched just before Run included), another profile's read only
  std::vector<std::tuple<QString, QString, int>> activeMods;
  if (m_CurrentProfile != nullptr && m_CurrentProfile->name() == profileName) {
    m_CurrentProfile->writeModlistNow(true);
    activeMods = m_CurrentProfile->getActiveMods();
  } else {
    Profile other(QDir(m_Settings.paths().profiles() + "/" + profileName), game,
                        gameFeatures(), Profile::ReadOnly{});
    activeMods = other.getActiveMods();
  }

  RootLaunch::Input in;
  for (const auto& mod : activeMods) {
    if (std::get<0>(mod).compare("overwrite", Qt::CaseInsensitive) == 0) {
      continue;
    }
    const unsigned int index = ModInfo::getIndex(std::get<0>(mod));
    if (index == UINT_MAX) {
      continue;  // cov-exclude: getActiveMods() gives the internal names the mods are indexed by, so each is found
    }
    ModInfo::Ptr modPtr = ModInfo::getByIndex(index);
    const QString root  = std::get<1>(mod) + QStringLiteral("/Root");
    if (modPtr->isRegular() && QFileInfo(root).isDir()) {
      in.rootFolders.append(QDir::cleanPath(root));
    }
  }
  const QString overwriteRoot = overwriteGameRoot(m_Settings, game);
  if (QFileInfo(overwriteRoot).isDir() &&
      !QDir(overwriteRoot).isEmpty(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden)) {
    in.rootFolders.append(QDir::cleanPath(overwriteRoot));
  }
  if (in.rootFolders.isEmpty()) {
    return {};
  }

  in.gameDir      = gameDir;
  in.gameBinary   = game->binaryName();
  in.gameVersion  = game->gameVersion();
  in.runBinary    = binary.absoluteFilePath();
  // MO2 Revamped: the DLLs usvfs loads from the game folder in this run
  // (Cyberpunk's CET and RED4ext loaders): the VFS serves them there from
  // Root, under the path they check for themselves. Only those this run
  // really forces into the program started: with forced loads off for it, or
  // the entry unticked, the import patch is what loads them
  for (const auto& load : forcedLibraries) {
    if (!load.enabled() ||
        load.process().compare(binary.fileName(), Qt::CaseInsensitive) != 0) {
      continue;
    }
    // a relative library is next to the program (BG3's DWrite.dll in bin)
    const QString rel =
        RootLaunch::forcedLoadInGame(load.library(), binary.absoluteFilePath(), gameDir);
    if (!rel.isEmpty()) {
      in.forcedByGame.append(rel);
    }
  }
  in.runArguments = arguments;
  return RootLaunch::plan(in);
}
QString OrganizerCore::deployBase() const
{
  return m_Settings.paths().base() + QStringLiteral("/deploy");
}

bool OrganizerCore::restoreDeployments()
{
  bool done        = true;
  m_DeployConflicts = 0;
  QStringList modified;
  for (const QString& state : Deploy::pendingStates(deployBase())) {
    log::info("deploy: files of {} are deployed, giving them back",
              QDir::toNativeSeparators(state));
    const auto r = Deploy::restore(state);
    if (r.ok) {
      log::info("deploy: given back: {} of the user's restored, {} deployed files "
                "removed, {} moved to Overwrite, {} collected, {} conflicts",
                r.returned, r.removed, r.captured, r.collected, r.conflicts.size());
      m_DeployConflicts += int(r.conflicts.size());
      for (const QString& c : r.conflicts) {
        log::warn("deploy: kept both, check it: {}", QDir::toNativeSeparators(c));
      }
      for (const QString& m : r.modified) {
        log::warn("deploy: a mod's file was changed while deployed: {}",
                  QDir::toNativeSeparators(m));
      }
      modified += r.modified;
    } else {
      done = false;
      log::warn("deploy: {} stays deployed: {}", QDir::toNativeSeparators(state),
                r.error.isEmpty() ? QStringLiteral("files still in use") : r.error);
    }
  }
  if (!modified.isEmpty() && m_UserInterface != nullptr) {
    // the game's folder held hard links to the mods' own files: something
    // wrote into one there (a pak replaced in place, a tool's save), and the
    // mod's file is that one now
    QStringList shown;
    for (const QString& m : modified.mid(0, 10)) {
      shown.append(QDir::toNativeSeparators(m));
    }
    MessageDialog::showMessage(
        tr("%n file(s) of your mods were changed through the game's folder while the "
           "profile's files were in place (they are the same files there). Reinstall "
           "those mods if that wasn't meant:\n%1",
           "", int(modified.size()))
            .arg(shown.join("\n")),
        m_UserInterface->mainWindow(), true);
  }
  notifyDeploymentState();
  return done;
}

bool OrganizerCore::deploymentInPlace() const
{
  return !Deploy::pendingStates(deployBase()).isEmpty();
}

bool OrganizerCore::modFilesInGameFolder() const
{
  return deploymentInPlace() || RootCopy::anyManifest(rootCopyBase());
}

void OrganizerCore::notifyDeploymentState()
{
  emit deploymentStateChanged(deploymentInPlace());
}

bool OrganizerCore::giveBackDeploymentNow(QString* why)
{
  // a game Steam started in the last moments isn't recorded yet
  if (!m_DeployState.isEmpty() && Deploy::hasJournal(m_DeployState)) {
    registerDeployedPrograms();
  }
  for (const QString& state : Deploy::pendingStates(deployBase())) {
    if (Deploy::programsRunning(state)) {
      if (why != nullptr) {
        *why = tr("A program started on the deployment still runs. Its files go back "
                  "when it closes.");
      }
      return false;
    }
  }
  if (!giveBackDeploymentForVfs()) {
    if (why != nullptr) {
      *why = tr("Some of its files are still in use. They go back as soon as they are "
                "free; the reason is in MO2's log.");
    }
    return false;
  }
  refreshAfterGiveBack();
  return true;
}

QString OrganizerCore::deployStateDir() const
{
  QString name = m_GamePlugin ? m_GamePlugin->gameShortName() : QString();
  if (name.isEmpty() || !MOBase::validFileName(name)) {
    name = QStringLiteral("game");
  }
  return deployBase() + "/" + name;
}

// MO2 Revamped: what the game plugin declares for a real deployment, when the
// instance uses one: deployment=real in [Settings] (or nothing there, when the
// plugin has it on by default), Root Builder off (it keeps the VFS and its own
// copies)
static DeploymentApi::Declaration deploymentDeclaration(const IPluginGame* game,
                                                        const PluginContainer* plugins,
                                                        const Settings& settings,
                                                        const QString& profileDir)
{
  if (game == nullptr || plugins == nullptr || rootBuilderEnabled(*plugins)) {
    return {};
  }
  auto* object = const_cast<QObject*>(static_cast<const QObject*>(game));
  if (!settings.game().realDeployment(DeploymentApi::onByDefault(object))) {
    return {};
  }
  const auto d = DeploymentApi::parse(DeploymentApi::query(object, profileDir));
  for (const QString& p : d.problems) {
    log::warn("deploy: {} declares a deployment MO2 can't use: {}", game->gameName(), p);
  }
  return d;
}

bool OrganizerCore::deploymentMarks(const QString& profileName, const QFileInfo& binary)
{
  const IPluginGame* game = managedGame();
  const auto d =
      deploymentDeclaration(game, m_PluginContainer, m_Settings,
                            QDir(m_Settings.paths().profiles()).filePath(profileName));
  if (!d.valid()) {
    return false;
  }
  const QString path = QDir::cleanPath(binary.absoluteFilePath());
  if (DeploymentApi::marks(d, path, game->gameDirectory().absolutePath())) {
    return true;
  }
  if (DeploymentApi::keepsVfs(d, path, game->gameDirectory().absolutePath())) {
    log::debug("deploy: {} keeps the VFS, as the game's plugin asks",
               QDir::toNativeSeparators(path));
    return false;
  }
  // MO2's own programs (Explorer++ shows the virtual folder) keep the VFS
  const QString own = QDir::cleanPath(QCoreApplication::applicationDirPath()) + "/";
  if (path.startsWith(own, Qt::CaseInsensitive)) {
    return false;
  }
  for (const Executable& e : m_ExecutablesList) {
    if (QDir::cleanPath(e.binaryInfo().absoluteFilePath()).compare(path, Qt::CaseInsensitive) ==
            0 &&
        e.flags().testFlag(Executable::UseVfsWhenDeployed)) {
      log::info("deploy: {} keeps the VFS (its executable's setting)",
                QDir::toNativeSeparators(path));
      return false;
    }
  }
  return true;
}

bool OrganizerCore::deploymentSupported(const QString& profileName)
{
  const IPluginGame* game = managedGame();
  if (game == nullptr) {
    return false;
  }
  auto* object = const_cast<QObject*>(static_cast<const QObject*>(game));
  if (!m_Settings.game().realDeployment(DeploymentApi::onByDefault(object))) {
    return false;
  }
  return DeploymentApi::parse(
             DeploymentApi::query(object, QDir(m_Settings.paths().profiles()).filePath(profileName)))
      .valid();
}

bool OrganizerCore::beforeDeployedRun(const QFileInfo& binary, const QDir& cwd,
                                      const QString& arguments)
{
  if (turnAwayWhilePreparing(binary.fileName())) {
    return false;
  }
  saveCurrentProfile();
  waitForDirectoryRefresh();
  if (m_CurrentProfile != nullptr) {
    m_CurrentProfile->writeModlistNow(true);
  }
  if (!m_AboutToRun(binary.absoluteFilePath(), cwd, arguments)) {
    log::debug("start of \"{}\" cancelled by plugin", binary.absoluteFilePath());
    return false;
  }
  return true;
}

bool OrganizerCore::deployForRun(QWidget* parent, const QString& profileName,
                                 const QFileInfo& binary)
{
  const IPluginGame* game  = managedGame();
  const QString profileDir = QDir(m_Settings.paths().profiles()).filePath(profileName);
  const auto d = deploymentDeclaration(game, m_PluginContainer, m_Settings, profileDir);
  const QString state = deployStateDir();

  auto fail = [&](const QString& reason) {
    log::error("deploy: {} isn't started: {}", binary.fileName(), reason);
    // some of what it placed may be in use still (an antivirus scanning a
    // new file): then it stays, watched, and goes back once it is free
    const bool left = Deploy::hasJournal(state);
    if (left) {
      m_DeployState = state;
      m_DeployIdle.invalidate();
      if (m_DeployTimer != nullptr) {
        m_DeployTimer->start();
      }
      notifyDeploymentState();
    }
    QMessageBox::warning(
        parent, tr("Can't start %1").arg(binary.fileName()),
        (left ? tr("MO2 couldn't put the profile's files where %1 looks for them, so it "
                   "isn't started. Some of what it placed is still in use; it goes back "
                   "as soon as it is free (\"Deployed\" in the status bar until then).")
              : tr("MO2 couldn't put the profile's files where %1 looks for them, so it "
                   "isn't started. Everything it had placed was given back; none of your "
                   "files changed."))
                .arg(binary.fileName()) +
            QStringLiteral("\n\n") + reason);
    return false;
  };
  if (!d.valid()) {
    return fail(tr("The game plugin's deployment can't be used; the reason is in MO2's log."));
  }

  // the run's profile's mods, lowest priority first, and Overwrite last
  std::vector<std::tuple<QString, QString, int>> activeMods;
  if (m_CurrentProfile != nullptr && m_CurrentProfile->name() == profileName) {
    activeMods = m_CurrentProfile->getActiveMods();
  } else {
    Profile other(QDir(profileDir), game, gameFeatures(), Profile::ReadOnly{});
    activeMods = other.getActiveMods();
  }
  QStringList folders;
  for (const auto& mod : activeMods) {
    if (std::get<0>(mod).compare("overwrite", Qt::CaseInsensitive) == 0) {
      continue;
    }
    const unsigned int index = ModInfo::getIndex(std::get<0>(mod));
    if (index != UINT_MAX && ModInfo::getByIndex(index)->isRegular()) {
      folders.append(std::get<1>(mod));
    }
  }
  folders.append(m_Settings.paths().overwrite());

  QElapsedTimer timer;
  timer.start();
  const auto plan = DeploymentApi::plan(d, folders, m_Settings.paths().mods(),
                                        m_Settings.paths().overwrite(), profileDir,
                                        QDir::toNativeSeparators(m_Settings.paths().base()));
  auto markedPlan = plan;
  markedPlan.updateMarkers =
      DeploymentApi::executablePaths(d, game->gameDirectory().absolutePath());
  const auto r = Deploy::deploy(markedPlan, state);
  for (const QString& f : r.failed) {
    log::warn("deploy: not placed: {}", f);
  }
  if (!r.ok) {
    if (r.busy) {
      QString heldBy;
      const QString owner = Deploy::lockOwner(plan.lockFile, &heldBy);
      if (!owner.isEmpty() &&
          QDir::cleanPath(heldBy).compare(QDir::cleanPath(state), Qt::CaseInsensitive) != 0) {
        return fail(tr("Another MO2 instance (%1) has its files in place for this game. "
                       "Close what it started, or start it once so it gives them back.")
                        .arg(owner));
      }
    }
    return fail(r.error.isEmpty() ? tr("The reason is in MO2's log.") : r.error);
  }
  log::info("deploy: {} for {}: {} linked, {} copied, {} kept from the last run, {} "
            "junctions, {} of the user's set aside{} ({} ms)",
            QDir::toNativeSeparators(state), binary.fileName(), r.linked, r.copied, r.reused,
            r.junctions, r.setAside, r.unchanged ? ", already in place" : "",
            timer.elapsed());
  // a start that placed nothing new (all kept from the last run) says nothing
  // about hard links either way
  if (r.copiedForLinks > 0) {
    // Windows links a file only within one drive: with the game on another
    // drive than the instance, copies are how it works, not a problem
    const QString instanceDrive = QStorageInfo(state).rootPath();
    const QString gameDrive = QStorageInfo(game->gameDirectory().absolutePath()).rootPath();
    m_DeployCopiesAcrossDrives =
        !instanceDrive.isEmpty() && !gameDrive.isEmpty() &&
        instanceDrive.compare(gameDrive, Qt::CaseInsensitive) != 0;
    if (m_DeployCopiesAcrossDrives) {
      log::info("deploy: {} files were copied, not linked, because the game is on {} "
                "and the instance on {}: Windows links files only within one drive. "
                "This works; only the start takes a little longer.",
                r.copiedForLinks, QDir::toNativeSeparators(gameDrive),
                QDir::toNativeSeparators(instanceDrive));
    } else {
      log::warn("deploy: {} files were copied instead of hard linked: the drive of {} "
                "can't make hard links (FAT32, exFAT, a network drive)",
                r.copiedForLinks, QDir::toNativeSeparators(state));
    }
    m_DeployCopiesVolume   = QDir::toNativeSeparators(state);
    m_DeployCopiesForLinks = r.copiedForLinks;
  } else if (r.linked > 0) {
    m_DeployCopiesForLinks = 0;
  }

  m_DeployState = state;
  m_DeployExes  = DeploymentApi::executablePaths(d, game->gameDirectory().absolutePath());
  m_DeployIdle.invalidate();
  m_DeployGameSeen.invalidate();
  notifyDeploymentState();

  // an earlier start's watch saw nothing running while the question below waits for
  // its answer, and gave these files back before the program started
  if (m_DeployTimer != nullptr) {
    m_DeployTimer->stop();
  }

  if (!r.failed.isEmpty()) {
    QStringList shown = r.failed.mid(0, 10);
    if (r.failed.size() > shown.size()) {
      shown.append(tr("and %n more (the list is in MO2's log)", "",
                      int(r.failed.size() - shown.size())));
    }
    const auto answer = QMessageBox::warning(
        parent, tr("Some files aren't in place"),
        tr("%n file(s) of the profile couldn't be put where %1 looks for them, so the "
           "mods they belong to may not work:\n\n%2\n\nStart %1 anyway?",
           "", int(r.failed.size()))
            .arg(binary.fileName(), shown.join("\n")),
        QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
    if (answer != QMessageBox::Yes) {
      log::info("deploy: {} isn't started: files not placed", binary.fileName());
      restoreDeployments();
      if (!Deploy::hasJournal(state)) {
        m_DeployState.clear();
        m_DeployExes.clear();
      } else if (m_DeployTimer != nullptr) {
        m_DeployTimer->start();
      }
      notifyDeploymentState();
      return false;
    }
  }
  return true;
}

void OrganizerCore::deployedProcessStarted(HANDLE process)
{
  if (m_DeployState.isEmpty()) {
    return;
  }
  if (process != nullptr && process != INVALID_HANDLE_VALUE) {
    const DWORD pid = ::GetProcessId(process);
    const qint64 start = Deploy::processCreated(process);
    if (pid != 0 && start > 0 && m_DeployPids.value(pid) != start) {
      wchar_t path[MAX_PATH * 2];
      DWORD size = DWORD(std::size(path));
      if (::QueryFullProcessImageNameW(process, 0, path, &size)) {
        noteDeployedProgram(QFileInfo(QString::fromWCharArray(path, int(size))).fileName());
      }
      if (Deploy::addProcess(m_DeployState, pid, start)) {
        m_DeployPids.insert(pid, start);
      }
    }
  } else if (m_DeployPids.isEmpty()) {
    // it didn't start, and nothing else runs on the deployment: given back now
    restoreDeployments();
    if (!Deploy::hasJournal(m_DeployState)) {
      m_DeployState.clear();
      return;
    }
  }
  m_DeployIdle.invalidate();
  if (m_DeployTimer != nullptr && !m_DeployTimer->isActive()) {
    m_DeployTimer->start();
  }
}

bool OrganizerCore::giveBackDeploymentForVfs()
{
  if (m_DeployState.isEmpty() && Deploy::pendingStates(deployBase()).isEmpty()) {
    return true;
  }
  if (!restoreDeployments()) {
    return false;
  }
  if (m_DeployTimer != nullptr) {
    m_DeployTimer->stop();
  }
  m_DeployState.clear();
  m_DeployExes.clear();
  m_DeployPids.clear();
  return true;
}

void OrganizerCore::watchDeployment()
{
  if (m_DeployState.isEmpty() || !Deploy::hasJournal(m_DeployState)) {
    m_DeployTimer->stop();
    m_DeployState.clear();
    m_DeployPids.clear();
    return;
  }
  registerDeployedPrograms();
  finishDeploymentWatch();
}

void OrganizerCore::registerDeployedPrograms()
{
  // Steam's helpers aren't the game's: Steam stays for hours
  static const QStringList ignored = {
      "steam.exe",          "steamwebhelper.exe",  "steamservice.exe",
      "gameoverlayui.exe",  "gameoverlayui64.exe", "steamerrorreporter.exe",
      "steamerrorreporter64.exe"};
  QStringList names;
  for (const QString& e : m_DeployExes) {
    names.append(QFileInfo(e).fileName());
  }

  // the declared programs that run now (the game Steam or the launcher
  // started), and the children of those already recorded
  HANDLE snap = ::CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
  if (snap == INVALID_HANDLE_VALUE) {
    return;
  }
  const auto closeSnapshot = qScopeGuard([snap] { ::CloseHandle(snap); });

  // A number in the snapshot is not enough: check the parent's identity
  // against the one we recorded, including for previously discovered helpers.
  QHash<DWORD, qint64> live;
  PROCESSENTRY32W e{};
  e.dwSize = sizeof(e);
  for (BOOL more = ::Process32FirstW(snap, &e); more; more = ::Process32NextW(snap, &e)) {
    const auto start = m_DeployPids.value(e.th32ProcessID);
    if (start == 0) {
      continue;
    }
    if (HANDLE h = ::OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, e.th32ProcessID)) {
      if (Deploy::processCreated(h) == start) {
        live.insert(e.th32ProcessID, start);
      }
      ::CloseHandle(h);
    }
  }

  for (BOOL more = ::Process32FirstW(snap, &e); more; more = ::Process32NextW(snap, &e)) {
    if (live.contains(e.th32ProcessID)) {
      continue;
    }
    const QString name = QString::fromWCharArray(e.szExeFile).toLower();
    if (!ignored.contains(name)) {
      registerDeploymentCandidate(e.th32ProcessID, name,
                                  live.value(e.th32ParentProcessID), names.contains(name));
    }
  }
}

void OrganizerCore::registerDeploymentCandidate(unsigned long pid, const QString& name,
                                                 qint64 parentCreated, bool declaredName)
{
  if (!parentCreated && !declaredName) {
    return;
  }
  HANDLE h = ::OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
  if (!h) {
    return;
  }
  const auto close = qScopeGuard([h] { ::CloseHandle(h); });
  const qint64 start = Deploy::processCreated(h);
  if (!start || m_DeployPids.value(pid) == start) {
    return;
  }

  // A surviving child keeps its original PPID even after Windows assigns
  // that number to the game. It cannot be the game's child if it predates it.
  bool ours = parentCreated > 0 && start >= parentCreated;
  if (!ours && declaredName) {
    wchar_t path[MAX_PATH * 2];
    DWORD size = DWORD(std::size(path));
    if (::QueryFullProcessImageNameW(h, 0, path, &size)) {
      ours = m_DeployExes.contains(
          QDir::cleanPath(QDir::fromNativeSeparators(QString::fromWCharArray(path, int(size))))
              .toLower());
    }
  }
  if (!ours || !Deploy::addProcess(m_DeployState, pid, start)) {
    return;
  }
  m_DeployPids.insert(pid, start);
  if (declaredName) {
    noteDeployedProgram(name);
    log::info("deploy: {} ({}) runs on the deployment", name, pid);
  } else {
    log::debug("deploy: {} ({}) runs on the deployment", name, pid);
  }
}

void OrganizerCore::noteDeployedProgram(const QString& fileName)
{
  const QString name = fileName.toLower();
  if (m_DeployGameSeen.isValid() || name.contains(QStringLiteral("launcher"))) {
    return;
  }
  for (const QString& e : m_DeployExes) {
    if (QFileInfo(e).fileName().toLower() == name) {
      m_DeployGameSeen.start();
      return;
    }
  }
}

void OrganizerCore::finishDeploymentWatch()
{
  if (Deploy::programsRunning(m_DeployState)) {
    m_DeployIdle.invalidate();
    return;
  }
  // a launcher that ends before Steam starts the game: a while with nothing
  // running before it all goes back. The game itself, closed after a real
  // run, needs no such wait (a game that starts again through Steam does it
  // within its first seconds)
  if (!m_DeployIdle.isValid()) {
    m_DeployIdle.start();
    return;
  }
  const bool gameRan = m_DeployGameSeen.isValid() && m_DeployGameSeen.elapsed() > 30000;
  if (m_DeployIdle.elapsed() < (gameRan ? 1500 : 15000)) {
    return;
  }
  restoreDeployments();
  if (!Deploy::hasJournal(m_DeployState)) {
    m_DeployTimer->stop();
    m_DeployState.clear();
    m_DeployPids.clear();
    refreshAfterGiveBack();
  }
}

void OrganizerCore::refreshAfterGiveBack()
{
  // the refresh at the end of the run came while the files were in place: it
  // saw the mods' files in the game folder, and not yet what went to Overwrite
  if (m_StructureHolds > 0) {
    m_RefreshWhenReleased = true;
    return;
  }
  if (m_UserInterface != nullptr && m_CurrentProfile != nullptr) {
    // the one at the end of the run may still be going, and it would drop this one
    if (m_DirectoryUpdate) {
      m_RefreshPending = true;
    }
    refreshDirectoryStructure();
  }
}

QString OrganizerCore::rootCopyBase() const
{
  return m_Settings.paths().base() + QStringLiteral("/rootcopy-backup");
}

QString OrganizerCore::rootCopyStateDir() const
{
  QString name = m_GamePlugin ? m_GamePlugin->gameShortName() : QString();
  if (name.isEmpty() || !MOBase::validFileName(name)) {
    name = QStringLiteral("game");
  }
  return rootCopyBase() + "/" + name;
}

// MO2 Revamped: the other instances' copy state folders (global and portable
// ones), so a file one of them copied into a shared game folder isn't taken
// for the game's own
static QStringList otherRootCopyStates(const QString& ownBase)
{
  const auto& instances = InstanceManager::singleton();
  std::vector<QString> paths = instances.globalInstancePaths();
  const auto portable        = instances.portableInstancePaths();
  paths.insert(paths.end(), portable.begin(), portable.end());
  return RootCopy::instanceStateDirs(paths, ownBase);
}

RootCopy::Result OrganizerCore::deployRootCopies(const std::vector<RootCopy::File>& files)
{
  const IPluginGame* game = managedGame();
  if (files.empty() || game == nullptr) {
    return {};
  }

  // an earlier run's copies go first once nothing runs any more; while a
  // program still runs, these are added to them
  restoreRootCopies();

  for (const auto& f : files) {
    log::info("root copy: {} from {} ({})", f.relativePath,
              QDir::toNativeSeparators(f.source), f.reason);
  }

  RootCopy::DeployOptions options;
  options.othersRunning  = rootProgramsRunning();
  options.otherStateDirs = otherRootCopyStates(rootCopyBase());
  options.hashCache = m_Settings.paths().base() + QStringLiteral("/rootcopy-hashes.json");

  const QString gameDir = game->gameDirectory().absolutePath();
  const auto result     = RootCopy::deploy(files, gameDir, rootCopyStateDir(),
                                           overwriteGameRoot(m_Settings, game), options);

  if (result.notWritable) {
    if (!m_RootCopyNoticeShown) {
      m_RootCopyNoticeShown = true;
      MessageDialog::showMessage(
          tr("MO2 can't write to the game folder (%1), so the files from the mods' "
             "Root folders that must be real files there (script extender, ENB, "
             "ReShade, DXVK and similar) weren't copied. The game starts without "
             "them. Move the game out of Program Files, or give your account write "
             "access to its folder.")
              .arg(QDir::toNativeSeparators(gameDir)),
          qApp->activeWindow(), true);
    }
  }

  // the restore timer starts once the program is up (endRootRun())
  return result;
}

void OrganizerCore::beginRootRun()
{
  ++m_RootRunsActive;
}

void OrganizerCore::endRootRun(HANDLE process)
{
  if (m_RootRunsActive > 0) {
    --m_RootRunsActive;
  }

  // the ended ones closed
  RootCopy::closeEnded(m_RootRunHandles);

  // with copies out, the started program counts as running while its handle
  // is alive, and for a while after (a loader that exits once it has started
  // the game, before usvfs lists the game); without, nothing is kept
  const bool copiesOut = RootCopy::anyManifest(rootCopyBase());
  if (copiesOut && process != nullptr && process != INVALID_HANDLE_VALUE) {
    HANDLE copy = nullptr;
    if (::DuplicateHandle(::GetCurrentProcess(), process, ::GetCurrentProcess(), &copy,
                          SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, 0)) {
      m_RootRunHandles.push_back(copy);
    }
    // the last one, kept to tell on exit how long it ran
    if (m_RootLastRun != nullptr) {
      ::CloseHandle(m_RootLastRun);
      m_RootLastRun = nullptr;
    }
    ::DuplicateHandle(::GetCurrentProcess(), process, ::GetCurrentProcess(), &m_RootLastRun,
                      SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, 0);
    m_RootRunGrace.start();
  }

  if (copiesOut && m_RootCopyTimer && !m_RootCopyTimer->isActive()) {
    m_RootCopyTimer->setInterval(5000);
    m_RootCopyTimer->start();
  }
}
// MO2 Revamped: whether a program still runs in the VFS; Steam and its
// helpers, started hooked by a game, can stay for hours and don't count. A
// failed query counts as running: the copies are never taken out because of
// an error
static std::optional<bool> vfsProgramsRunning()
{
  static const QStringList ignored = {
      "Steam.exe",          "steamwebhelper.exe",       "SteamService.exe",
      "GameOverlayUI.exe",  "GameOverlayUI64.exe",      "steamerrorreporter.exe",
      "steamerrorreporter64.exe"};

  // polled every few seconds while copies are out: only the rights to read a
  // process' state, and nothing logged per process
  size_t count  = 0;
  DWORD* buffer = nullptr;
  if (!::usvfsGetVFSProcessList2(&count, &buffer)) {
    log::debug("root copy: the VFS process list can't be read, taken as running");
    return std::nullopt;
  }
  const std::vector<DWORD> pids(buffer, buffer + count);
  std::free(buffer);

  const DWORD self = ::GetCurrentProcessId();
  for (const DWORD pid : pids) {
    if (pid == self) {
      continue;
    }
    HANDLE h = ::OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (h == nullptr) {
      // there, but not ours to open (elevated): it counts
      if (::GetLastError() == ERROR_ACCESS_DENIED) {
        return true;
      }
      continue;
    }
    DWORD code = 0;
    wchar_t path[MAX_PATH * 2];
    DWORD size       = DWORD(std::size(path));
    const bool alive = ::GetExitCodeProcess(h, &code) && code == STILL_ACTIVE;
    QString name;
    if (alive && ::QueryFullProcessImageNameW(h, 0, path, &size)) {
      name = QFileInfo(QString::fromWCharArray(path, int(size))).fileName();
    }
    ::CloseHandle(h);
    if (alive && !ignored.contains(name, Qt::CaseInsensitive)) {
      return true;
    }
  }
  return false;
}

bool OrganizerCore::rootProgramsRunning(bool ignoreGrace)
{
  return RootCopy::programsRunning(
      m_RootRunsActive, m_RootRunHandles,
      (m_RootRunGrace.isValid() && !ignoreGrace) ? m_RootRunGrace.elapsed() : -1, 15000,
      [] {
        return vfsProgramsRunning();
      });
}
void OrganizerCore::showDeployNotice()
{
  if (m_DeployNotice == DeployNotice::None || m_UserInterface == nullptr) {
    return;
  }
  const bool waiting = m_DeployNotice == DeployNotice::Waiting;
  m_DeployNotice     = DeployNotice::None;
  QString text =
      waiting ? tr("MO2 closed last time while the profile's files were in the game's "
                   "folders, and a program that used them still runs. MO2 takes them out "
                   "as soon as it closes. Nothing of yours was changed.")
              : tr("MO2 closed last time while the profile's files were in the game's "
                   "folders. They were taken out again and your own files are back as "
                   "they were.");
  if (!waiting && m_DeployConflicts > 0) {
    text += QStringLiteral(" ") +
            tr("%n file(s) couldn't go back to where they were: both are kept, yours "
               "with .mo2r-original at the end of its name. The list is in MO2's log.",
               "", m_DeployConflicts);
  } else if (!waiting) {
    text += QStringLiteral(" ") + tr("Nothing of yours was changed.");
  }
  MessageDialog::showMessage(text, m_UserInterface->mainWindow(), true);
}

void OrganizerCore::showRootConflictNotice()
{
  if (!m_RootConflictNoticePending || m_UserInterface == nullptr) {
    return;
  }
  m_RootConflictNoticePending = false;
  MessageDialog::showMessage(
      tr("Some files MO2 copied into the game folder (%1) were changed by something "
         "else while they were there, perhaps a game update. MO2 left them as they "
         "are and kept its backups of the game's own files in %2. The files are named "
         "in MO2's log; check them, or let Steam verify the game's files.")
          .arg(m_RootConflictFiles.join(", "),
               QDir::toNativeSeparators(rootCopyBase())),
      m_UserInterface->mainWindow(), true);
}

bool OrganizerCore::restoreRootCopies(bool exiting)
{
  const QString base = rootCopyBase();
  QStringList states;
  for (const QString& dir : QDir(base).entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
    if (RootCopy::hasManifest(base + "/" + dir)) {
      states.append(base + "/" + dir);
    }
  }

  if (states.isEmpty()) {
    if (m_RootCopyTimer) {
      m_RootCopyTimer->stop();
    }
    QDir().rmdir(base);
    return true;
  }

  // not while a program in the VFS can still use them; tried again
  if (rootProgramsRunning(exiting)) {
    if (m_RootCopyTimer && !m_RootCopyTimer->isActive()) {
      m_RootCopyTimer->setInterval(5000);
      m_RootCopyTimer->start();
    }
    return false;
  }

  if (m_RootCopyTimer) {
    m_RootCopyTimer->stop();
  }

  bool done    = true;
  bool pending = false;
  for (const QString& state : states) {
    const auto result = RootCopy::restore(state);
    if (TesterEvents::active()) {
      const bool problem = result.conflicts > 0 || !result.error.isEmpty();
      TesterEvents::record(
          QStringLiteral("root.restore"),
          problem ? TesterEvents::Result::Warning : TesterEvents::Result::Ok,
          QStringLiteral("%1 restored, %2 removed, %3 kept in Overwrite, %4 pending, "
                         "%5 conflicts%6")
              .arg(result.restored)
              .arg(result.removed)
              .arg(result.kept)
              .arg(result.pending)
              .arg(result.conflicts)
              .arg(result.error.isEmpty() ? QString() : ": " + result.error));
    }
    if (result.pending > 0 || result.conflicts > 0 || !result.error.isEmpty()) {
      done = false;
    }
    if (result.pending > 0) {
      pending = true;
    }
    // told once per session; the files stay in the manifest, untouched
    if (result.conflicts > 0 && !m_RootConflictNoticeShown) {
      m_RootConflictNoticeShown   = true;
      m_RootConflictNoticePending = true;
      m_RootConflictFiles         = result.conflictFiles;
    }
  }
  showRootConflictNotice();

  if (done) {
    QDir().rmdir(base);
  } else if (pending && m_RootCopyTimer) {
    // a file still in use (by a program outside the VFS): tried again later
    m_RootCopyTimer->setInterval(30000);
    m_RootCopyTimer->start();
  }
  return done;
}

std::vector<Mapping> OrganizerCore::fileMapping(const QString& profileName,
                                                const QString& customOverwrite)
{
  waitForDirectoryRefresh();

  IPluginGame* game = qApp->property("managed_game").value<IPluginGame*>();
  Profile profile(QDir(m_Settings.paths().profiles() + "/" + profileName), game,
                  gameFeatures());

  MappingType result;

  QStringList dataPaths;
  dataPaths.append(QDir::toNativeSeparators(game->dataDirectory().absolutePath()));

  for (auto directory : game->secondaryDataDirectories()) {
    dataPaths.append(directory.absolutePath());
  }

  // MO2 Revamped: a mod's Root/ folder (Root Builder's layout, which Wabbajack
  // lists use) goes to the game's own folder, not the data folder; Root
  // Builder, when it's there and on, deploys it itself
  const bool mapRoot = !rootBuilderEnabled(*m_PluginContainer) && modsUseRootFolder(game, m_Settings);
  const QString gameRoot =
      QDir::toNativeSeparators(game->gameDirectory().absolutePath());

  bool overwriteActive = false;

  for (const auto& mod : profile.getActiveMods()) {
    if (std::get<0>(mod).compare("overwrite", Qt::CaseInsensitive) == 0) {
      continue;
    }

    unsigned int modIndex = ModInfo::getIndex(std::get<0>(mod));
    ModInfo::Ptr modPtr   = ModInfo::getByIndex(modIndex);

    bool createTarget = customOverwrite == std::get<0>(mod);

    overwriteActive |= createTarget;

    if (modPtr->isRegular()) {
      for (auto dataPath : dataPaths) {
        result.insert(result.end(), {QDir::toNativeSeparators(std::get<1>(mod)),
                                     dataPath, true, createTarget});
      }

      // in the mods' order, so a higher mod's Root/ wins a conflict as its
      // data files do; QFileInfo finds root/ and ROOT/ too
      if (mapRoot) {
        const QString rootPath = std::get<1>(mod) + QStringLiteral("/Root");
        if (QFileInfo(rootPath).isDir()) {
          // never a target for new files: what a program makes in the game
          // folder (script extender logs, ENB and ReShade caches) stays there,
          // as without Root folders
          result.push_back({QDir::toNativeSeparators(rootPath), gameRoot, true, false});
        }
      }
    }
  }

  if (!overwriteActive && !customOverwrite.isEmpty()) {
    if (ModInfo::getIndex(customOverwrite) == UINT_MAX) {
      throw MyException(tr("The mod \"%1\" assigned to this program no longer exists. "
                           "Choose another one in Edit programs.")
                            .arg(customOverwrite));
    }
    throw MyException(tr("The mod \"%1\", set in Edit programs to receive new files, "
                         "is disabled in this profile. Turn it on or choose another "
                         "mod.")
                          .arg(customOverwrite));
  }

  // MO2 Revamped: the saves of the profile the program runs with, which can be
  // another one than the current profile (a profile override)
  if (profile.localSavesEnabled()) {
    auto localSaves = gameFeatures().gameFeature<LocalSavegames>();
    if (localSaves != nullptr) {
      MappingType saveMap = localSaves->mappings(profile.absolutePath() + "/saves");
      result.reserve(result.size() + saveMap.size());
      result.insert(result.end(), saveMap.begin(), saveMap.end());
    } else {
      log::warn("local save games not supported by this game plugin");
    }
  }

  // what a game writes needs somewhere to go, even if something removed it
  QDir().mkpath(m_Settings.paths().overwrite());

  for (auto dataPath : dataPaths) {
    result.insert(result.end(),
                  {QDir::toNativeSeparators(m_Settings.paths().overwrite()), dataPath,
                   true, customOverwrite.isEmpty()});
  }

  // MO2 Revamped: files the copy fallback kept in Overwrite/Root (an ini a
  // program changed) reach the game folder as the mods' Root files do; the
  // folder isn't made here, so a plain run leaves no empty Overwrite/Root
  if (mapRoot) {
    const QString overwriteRoot = overwriteGameRoot(m_Settings, game);
    if (QDir::cleanPath(overwriteRoot)
                .compare(QDir::cleanPath(m_Settings.paths().overwrite()),
                         Qt::CaseInsensitive) != 0 &&
        QFileInfo(overwriteRoot).isDir()) {
      result.push_back({QDir::toNativeSeparators(overwriteRoot), gameRoot, true, false});
    }
  }

  for (MOBase::IPluginFileMapper* mapper :
       m_PluginContainer->plugins<MOBase::IPluginFileMapper>()) {
    IPlugin* plugin = dynamic_cast<IPlugin*>(mapper);
    if (m_PluginContainer->isEnabled(plugin)) {
      MappingType pluginMap = mapper->mappings();
      result.reserve(result.size() + pluginMap.size());
      result.insert(result.end(), pluginMap.begin(), pluginMap.end());
    }
  }

  return result;
}
