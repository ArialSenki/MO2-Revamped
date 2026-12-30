#include "organizercollectionhost.h"

#include "categories.h"
#include "collectionsession.h"
#include "createinstancedialog.h"
#include "fluentdialogs.h"
#include "game_features.h"
#include "installationmanager.h"
#include "instancemanager.h"
#include "messagedialog.h"
#include "modinfo.h"
#include "modlist.h"
#include "nexusinterface.h"
#include "nxmaccessmanager.h"
#include "organizercore.h"
#include "plugincontainer.h"
#include "pluginlist.h"
#include "profile.h"
#include "settings.h"
#include "shared/util.h"

#include <gameplugins.h>
#include <guessedvalue.h>
#include <iplugingame.h>
#include <scriptextender.h>
#include <utility.h>

#include <QApplication>
#include <QLabel>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QScopeGuard>
#include <QVBoxLayout>

#include <climits>

using namespace MOBase;

namespace
{
// the settings of the running program
class SettingsStore : public ICollectionStore
{
public:
  QString basePath() const override { return Settings::instance().paths().base(); }
  QString downloadsPath() const override
  {
    return Settings::instance().paths().downloads();
  }
  QString modsPath() const override { return Settings::instance().paths().mods(); }
  QString profilesPath() const override
  {
    return Settings::instance().paths().profiles();
  }

  QVariant instanceValue(const QString& iniKey, const QString& globalKey) override
  {
    return Settings::instance().instanceValue(iniKey, globalKey);
  }
  void setInstanceValue(const QString& iniKey, const QVariant& value) override
  {
    Settings::instance().setInstanceValue(iniKey, value);
  }
  QVariant globalValue(const QString& key, const QVariant& fallback) override
  {
    return GlobalSettings::value(key, fallback);
  }
  void setGlobalValue(const QString& key, const QVariant& value) override
  {
    GlobalSettings::setValue(key, value);
  }
};
}  // namespace

ICollectionStore& defaultCollectionStore()
{
  static SettingsStore store;
  return store;
}

OrganizerCollectionHost::OrganizerCollectionHost(OrganizerCore& core) : m_Core(core) {}

// a session for the running program, with the host that goes with it
CollectionSession::CollectionSession(OrganizerCore& core,
                                     const Collections::CollectionLink& link,
                                     QObject* parent)
    : CollectionSession(std::make_unique<OrganizerCollectionHost>(core), link, parent)
{}

CollectionSession::CollectionSession(std::unique_ptr<ICollectionHost> host,
                                     const Collections::CollectionLink& link,
                                     QObject* parent)
    : CollectionSession(*host, link, parent)
{
  m_ownedHost = std::move(host);
}

OrganizerCollectionHost::~OrganizerCollectionHost()
{
  detach();
}

void OrganizerCollectionHost::attach(CollectionSession* session)
{
  detach();
  auto& nexus = NexusInterface::instance();
  m_Connections.push_back(QObject::connect(&nexus, &NexusInterface::nxmApiV2Available,
                                           session, &CollectionSession::onApiResult));
  // once the account is known: page by page needs its first page opened
  m_Connections.push_back(QObject::connect(nexus.getAccessManager(),
                                           &NXMAccessManager::credentialsReceived, session,
                                           &CollectionSession::onCredentialsReceived));
  m_Connections.push_back(QObject::connect(&nexus, &NexusInterface::nxmRequestFailed,
                                           session, &CollectionSession::onApiFailed));
  // the extraction of the mod being installed, shown on its row
  m_Connections.push_back(QObject::connect(m_Core.installationManager(),
                                           &InstallationManager::extractionProgress,
                                           session,
                                           &CollectionSession::onExtractionProgress));

  DownloadManager* dm = m_Core.downloadManager();
  m_Connections.push_back(QObject::connect(dm, &DownloadManager::update, session,
                                           &CollectionSession::onDownloadUpdate));
  m_Connections.push_back(QObject::connect(dm, &DownloadManager::stateChanged, session,
                                           &CollectionSession::scheduleScan));
  m_Connections.push_back(QObject::connect(dm, &DownloadManager::downloadAdded, session,
                                           &CollectionSession::scheduleScan));
  const auto scan = [session](int) {
    session->scheduleScan();
  };
  m_BoostConnections.push_back(dm->onDownloadComplete(scan));
  m_BoostConnections.push_back(dm->onDownloadFailed(scan));
  m_BoostConnections.push_back(dm->onDownloadRemoved(scan));
}

void OrganizerCollectionHost::detach()
{
  for (const auto& c : m_Connections) {
    QObject::disconnect(c);
  }
  m_Connections.clear();
  for (auto& c : m_BoostConnections) {
    c.disconnect();
  }
  m_BoostConnections.clear();
}

// ---------------------------------------------------------------------------
// the game

IPluginGame* OrganizerCollectionHost::managedGame() const
{
  return const_cast<IPluginGame*>(m_Core.managedGame());
}

IPluginGame* OrganizerCollectionHost::game(const QString& name) const
{
  return m_Core.getGame(name);
}

std::vector<IPluginGame*> OrganizerCollectionHost::allGames() const
{
  std::vector<IPluginGame*> all;
  for (IPluginGame* g : m_Core.pluginContainer().plugins<IPluginGame>()) {
    all.push_back(g);
  }
  return all;
}

bool OrganizerCollectionHost::isBethesda() const
{
  return m_Core.gameFeatures().gameFeature<GamePlugins>() != nullptr;
}

std::shared_ptr<const ScriptExtender> OrganizerCollectionHost::scriptExtender() const
{
  return m_Core.gameFeatures().gameFeature<ScriptExtender>();
}

QString OrganizerCollectionHost::version() const
{
  return m_Core.getVersion().asQVersionNumber().toString();
}

// ---------------------------------------------------------------------------
// Nexus

int OrganizerCollectionHost::requestGraphQL(const QString& query,
                                            const QJsonObject& variables)
{
  return NexusInterface::instance().requestGraphQL(query, variables, QVariant(),
                                                   QStringLiteral("collections"));
}

int OrganizerCollectionHost::requestApiPath(const QString& path)
{
  return NexusInterface::instance().requestApiPath(path, QVariant(),
                                                   QStringLiteral("collections"));
}

bool OrganizerCollectionHost::accountKnown() const
{
  return NexusInterface::instance().getAPIUserAccount().isValid();
}

bool OrganizerCollectionHost::offlineMode() const
{
  return m_Core.settings().network().offlineMode();
}

bool OrganizerCollectionHost::accountPremium() const
{
  return NexusInterface::instance().getAPIUserAccount().type() ==
         APIUserAccountTypes::Premium;
}

QString OrganizerCollectionHost::userAgent()
{
  return NexusInterface::instance().getAccessManager()->userAgent("collections");
}

QNetworkReply* OrganizerCollectionHost::get(const QNetworkRequest& request)
{
  return NexusInterface::instance().getAccessManager()->get(request);
}

// ---------------------------------------------------------------------------
// downloads

QString OrganizerCollectionHost::downloadOutputDirectory() const
{
  return m_Core.downloadManager()->getOutputDirectory();
}

int OrganizerCollectionHost::downloadCount() const
{
  return m_Core.downloadManager()->numTotalDownloads();
}

ICollectionHost::DownloadInfo OrganizerCollectionHost::download(int index) const
{
  DownloadManager* dm = m_Core.downloadManager();
  DownloadInfo d;
  if (const ModRepositoryFileInfo* info = dm->getFileInfo(index)) {
    d.known  = true;
    d.fileId = info->fileID;
    d.modId  = info->modID;
  }
  d.state     = dm->getState(index);
  d.fileName  = dm->getFileName(index);
  d.size      = dm->getFileSize(index);
  d.path      = dm->getFilePath(index);
  d.lastError = dm->getLastError(index);
  d.progress  = dm->getProgress(index).first;
  return d;
}

std::vector<std::pair<int, int>> OrganizerCollectionHost::pendingDownloads() const
{
  DownloadManager* dm = m_Core.downloadManager();
  std::vector<std::pair<int, int>> pending;
  for (int i = 0; i < dm->numPendingDownloads(); ++i) {
    const auto p = dm->getPendingDownload(i);
    pending.emplace_back(std::get<1>(p), std::get<2>(p));
  }
  return pending;
}

void OrganizerCollectionHost::queueNxmDownload(const QString& url)
{
  m_Core.downloadManager()->addNXMDownload(url, false);
}

// ---------------------------------------------------------------------------
// installs

bool OrganizerCollectionHost::installRunning() const
{
  return m_Core.installationManager()->isRunning();
}

QString OrganizerCollectionHost::installArchive(const QString& archive,
                                                const QString& modName,
                                                const QStringList& approvedReplacements)
{
  InstallationManager* im = m_Core.installationManager();
  im->setApprovedReplacements(approvedReplacements);
  const auto reset = qScopeGuard([im] {
    im->setApprovedReplacements({});
  });
  ModInfo::Ptr installed = m_Core.installArchive(archive, -1, false, nullptr, modName);
  return installed != nullptr ? installed->name() : QString();
}

bool OrganizerCollectionHost::cancelInstall()
{
  return m_Core.installationManager()->cancelExtraction();
}

std::optional<ICollectionHost::CreatedMod>
OrganizerCollectionHost::createMod(const QString& name,
                                   const QStringList& approvedReplacements,
                                   bool finishReplace)
{
  GuessedValue<QString> guessed(name, GUESS_USER);
  IModInterface* created = nullptr;
  {
    InstallationManager* im = m_Core.installationManager();
    im->setApprovedReplacements(approvedReplacements);
    const auto reset = qScopeGuard([im] {
      im->setApprovedReplacements({});
    });
    created = finishReplace ? m_Core.createMod(guessed) : m_Core.createMod(guessed, false);
  }
  if (created == nullptr) {
    return std::nullopt;
  }
  CreatedMod mod;
  mod.name  = static_cast<const QString&>(guessed);
  mod.path  = created->absolutePath();
  mod.isNew = m_Core.createdModIsNew();
  return mod;
}

void OrganizerCollectionHost::finishCreatedMod(bool filled)
{
  m_Core.finishCreatedMod(filled);
}

void OrganizerCollectionHost::refresh()
{
  m_Core.refresh();
}

void OrganizerCollectionHost::refreshInstalledMod(const QString& name)
{
  m_Core.refreshInstalledMod(name);
}

void OrganizerCollectionHost::setDirectoryRefreshDeferred(bool deferred)
{
  m_Core.setDirectoryRefreshDeferred(deferred);
}

void OrganizerCollectionHost::onNextRefresh(std::function<void()> func)
{
  m_Core.onNextRefresh(func, OrganizerCore::RefreshCallbackGroup::EXTERNAL,
                       OrganizerCore::RefreshCallbackMode::RUN_NOW_IF_POSSIBLE);
}

// ---------------------------------------------------------------------------
// mods

std::vector<ICollectionHost::ModRow> OrganizerCollectionHost::modRows() const
{
  const Profile* profile = m_Core.currentProfile();
  std::vector<ModRow> rows;
  for (unsigned int i = 0; i < ModInfo::getNumMods(); ++i) {
    const ModInfo::Ptr info = ModInfo::getByIndex(i);
    ModRow row;
    row.name              = info->name();
    row.regular           = info->isRegular();
    row.separator         = info->isSeparator();
    row.automaticPriority = info->hasAutomaticPriority();
    if (profile != nullptr) {
      row.enabled  = profile->modEnabled(i);
      row.priority = profile->getModPriority(i);
    }
    rows.push_back(row);
  }
  return rows;
}

bool OrganizerCollectionHost::modExists(const QString& name) const
{
  return ModInfo::getIndex(name) != UINT_MAX;
}

QString OrganizerCollectionHost::modPath(const QString& name) const
{
  const unsigned int index = ModInfo::getIndex(name);
  return index != UINT_MAX ? ModInfo::getByIndex(index)->absolutePath() : QString();
}

int OrganizerCollectionHost::modPriority(const QString& name) const
{
  return m_Core.modList()->priority(name);
}

void OrganizerCollectionHost::setModVersion(const QString& name, const QString& version)
{
  const unsigned int index = ModInfo::getIndex(name);
  if (index != UINT_MAX) {
    ModInfo::getByIndex(index)->setVersion(VersionInfo(version));
  }
}

void OrganizerCollectionHost::setModCategory(const QString& name, int category)
{
  const unsigned int index = ModInfo::getIndex(name);
  if (index != UINT_MAX) {
    const ModInfo::Ptr info = ModInfo::getByIndex(index);
    info->setCategory(category, true);
    info->setPrimaryCategory(category);
    info->saveMeta();
  }
}

int OrganizerCollectionHost::modPrimaryCategory(const QString& name) const
{
  const unsigned int index = ModInfo::getIndex(name);
  return index != UINT_MAX ? ModInfo::getByIndex(index)->primaryCategory() : 0;
}

void OrganizerCollectionHost::setModActive(const QString& name, bool active)
{
  m_Core.modList()->setActive(name, active);
}

void OrganizerCollectionHost::setModsActive(const QStringList& names, bool active)
{
  m_Core.modList()->setActive(names, active);
}

void OrganizerCollectionHost::removeMods(const QStringList& names)
{
  m_Core.modList()->removeModsForce(names);
}

void OrganizerCollectionHost::moveModsToEnd(const QStringList& names)
{
  std::vector<unsigned int> moving;
  for (const QString& name : names) {
    const unsigned int index = ModInfo::getIndex(name);
    if (index != UINT_MAX) {
      moving.push_back(index);
    }
  }
  if (Profile* profile = m_Core.currentProfile(); profile != nullptr && !moving.empty()) {
    // one change for the view, not one per mod
    ModList* list = m_Core.modList();
    emit list->layoutAboutToBeChanged();
    profile->moveModsToEnd(moving);
    emit list->layoutChanged();
  }
}

void OrganizerCollectionHost::writeModlistNow()
{
  if (Profile* profile = m_Core.currentProfile()) {
    profile->writeModlistNow();
  }
}

// ---------------------------------------------------------------------------
// profiles

QString OrganizerCollectionHost::currentProfileName() const
{
  const Profile* profile = m_Core.currentProfile();
  return profile != nullptr ? profile->name() : QString();
}

bool OrganizerCollectionHost::createProfile(const QString& name, QString* problem)
{
  try {
    Profile profile(name, m_Core.managedGame(), m_Core.gameFeatures(), false);
    m_Core.profileCreated(&profile);
  } catch (const std::exception& e) {
    *problem = QString::fromUtf8(e.what());
    return false;
  }
  return true;
}

bool OrganizerCollectionHost::profileLocalSettings() const
{
  const Profile* profile = m_Core.currentProfile();
  return profile != nullptr && profile->localSettingsEnabled();
}

void OrganizerCollectionHost::enableProfileLocalSettings()
{
  if (Profile* profile = m_Core.currentProfile()) {
    profile->enableLocalSettings(true);
  }
}

QString OrganizerCollectionHost::profilePath() const
{
  const Profile* profile = m_Core.currentProfile();
  return profile != nullptr ? profile->absolutePath() : QString();
}

QString OrganizerCollectionHost::profileIniPath(const QString& iniName) const
{
  const Profile* profile = m_Core.currentProfile();
  return profile != nullptr ? profile->absoluteIniFilePath(iniName) : QString();
}

// ---------------------------------------------------------------------------
// plugins

bool OrganizerCollectionHost::pluginMissing(const QString& name) const
{
  return m_Core.pluginList()->state(name) == IPluginList::STATE_MISSING;
}

void OrganizerCollectionHost::setPluginEnabled(const QString& name, bool enabled)
{
  m_Core.pluginList()->setState(
      name, enabled ? IPluginList::STATE_ACTIVE : IPluginList::STATE_INACTIVE);
}

QStringList OrganizerCollectionHost::pluginNames() const
{
  return m_Core.pluginList()->pluginNames();
}

int OrganizerCollectionHost::pluginPriority(const QString& name) const
{
  return m_Core.pluginList()->priority(name);
}

bool OrganizerCollectionHost::pluginIsMaster(const QString& name) const
{
  return m_Core.pluginList()->isMasterFlagged(name);
}

void OrganizerCollectionHost::setPluginOrder(const QStringList& order)
{
  PluginList* plugins = m_Core.pluginList();
  plugins->setLoadOrder(order);
  plugins->refreshLoadOrder();
}

void OrganizerCollectionHost::savePluginList()
{
  m_Core.savePluginList();
}

// ---------------------------------------------------------------------------
// categories

int OrganizerCollectionHost::categoryOfNexus(int nexusId) const
{
  auto& factory            = CategoryFactory::instance();
  const unsigned int index = factory.resolveNexusID(nexusId);
  if (index > 0 && index < factory.numCategories()) {
    return factory.getCategoryID(index);
  }
  return 0;
}

int OrganizerCollectionHost::categoryByName(const QString& name) const
{
  const auto key = name.trimmed().toCaseFolded();
  if (key.isEmpty()) {
    return 0;
  }
  auto& factory = CategoryFactory::instance();
  int found     = 0;
  for (unsigned int i = 1; i < factory.numCategories(); ++i) {
    if (factory.getCategoryName(i).trimmed().toCaseFolded() == key) {
      if (found != 0) {
        return -1;
      }
      found = factory.getCategoryID(i);
    }
  }
  return found;
}

int OrganizerCollectionHost::addCategory(const QString& name, const QString& nexusName,
                                         int nexusId)
{
  std::vector<CategoryFactory::NexusCategory> nexus;
  if (nexusId > 0) {
    nexus.emplace_back(nexusName, nexusId);
  }
  const int id = CategoryFactory::instance().addCategory(name, nexus, 0);
  return id > 0 ? id : 0;
}

QString OrganizerCollectionHost::categoryName(int id) const
{
  return CategoryFactory::instance().getCategoryNameByID(id);
}

// ---------------------------------------------------------------------------
// instances

bool OrganizerCollectionHost::canChangeInstance() const
{
  return InstanceManager::singleton().allowedToChangeInstance();
}

QString OrganizerCollectionHost::instancePath(const QString& name) const
{
  return InstanceManager::singleton().instancePath(name);
}

QStringList OrganizerCollectionHost::globalInstancePaths() const
{
  QStringList paths;
  for (const QString& path : InstanceManager::singleton().globalInstancePaths()) {
    paths.append(path);
  }
  return paths;
}

QString OrganizerCollectionHost::globalInstancesRootPath() const
{
  return InstanceManager::singleton().globalInstancesRootPath();
}

ICollectionHost::InstanceResult
OrganizerCollectionHost::createInstance(const QString& name, NewInstance& created,
                                        QStringList& log)
{
  // the same game, folder and edition as this instance
  const IPluginGame* managed = m_Core.managedGame();
  IPluginGame* game =
      managed != nullptr ? m_Core.getGame(managed->gameShortName()) : nullptr;
  if (game == nullptr) {
    return InstanceResult::NoGame;
  }
  const Settings& settings = m_Core.settings();
  CreateInstanceDialog::ProfileSettings profiles;
  profiles.localInis           = settings.profileLocalInis();
  profiles.localSaves          = settings.profileLocalSaves();
  profiles.archiveInvalidation = settings.profileArchiveInvalidation();
  profiles.eldenRingSaveMode   = settings.eldenRingDefaultSaveMode();

  const auto ci = CreateInstanceDialog::globalCreationInfo(
      name, game, QDir::toNativeSeparators(game->gameDirectory().absolutePath()),
      settings.game().edition().value_or(QString()), profiles);

  if (!CreateInstanceDialog::createInstance(ci, [&log](QString line) {
        log.append(line);
      })) {
    return InstanceResult::Failed;
  }
  created.dataPath = ci.dataPath;
  created.iniPath  = ci.iniPath;
  return InstanceResult::Created;
}

QDir OrganizerCollectionHost::instanceDir() const
{
  return QFileInfo(m_Core.settings().filename()).absoluteDir();
}

bool OrganizerCollectionHost::themeChoiceCompleted() const
{
  return m_Core.settings().interface().themeChoicePromptCompleted();
}

std::optional<QString> OrganizerCollectionHost::styleName() const
{
  return m_Core.settings().interface().styleName();
}

bool OrganizerCollectionHost::restartInto(const NewInstance& created)
{
  if (ExitModOrganizer(Exit::Restart)) {
    // only once closing is certain, as the instance manager does
    InstanceManager::singleton().setCurrentInstance(Instance(created.dataPath, false));
    return true;
  }
  return false;
}

// ---------------------------------------------------------------------------
// the user

void OrganizerCollectionHost::warn(const QString& title, const QString& text)
{
  QMessageBox::warning(qApp->activeWindow(), title, text);
}

void OrganizerCollectionHost::inform(const QString& title, const QString& text)
{
  QMessageBox::information(qApp->activeWindow(), title, text);
}

bool OrganizerCollectionHost::confirm(const QString& title, const QString& text)
{
  return QMessageBox::question(qApp->activeWindow(), title, text) == QMessageBox::Yes;
}

ICollectionHost::Answer OrganizerCollectionHost::askYesNoCancel(const QString& title,
                                                                const QString& text)
{
  const auto answer = QMessageBox::question(
      qApp->activeWindow(), title, text,
      QMessageBox::Yes | QMessageBox::No | QMessageBox::Cancel);
  return answer == QMessageBox::Cancel ? Answer::Cancel
         : answer == QMessageBox::Yes  ? Answer::Yes
                                       : Answer::No;
}

bool OrganizerCollectionHost::confirmRestart(const QString& title, const QString& text)
{
  return QMessageBox::information(qApp->activeWindow(), title, text,
                                  QMessageBox::Ok | QMessageBox::Cancel) ==
         QMessageBox::Ok;
}

ICollectionHost::ExistingChoice
OrganizerCollectionHost::askExisting(const QStringList& names, int count)
{
  FluentContentDialog dlg(
      qApp->activeWindow(), QStringLiteral("CollectionExistingDialog"),
      QCoreApplication::translate("CollectionSession", "Mods already installed"),
      QCoreApplication::translate(
          "CollectionSession",
          "%n mod(s) of this collection are already installed under the same name. "
          "What should happen to them?",
          "", count));
  auto* list = new QListWidget(&dlg);
  list->addItems(names);
  list->setSelectionMode(QAbstractItemView::NoSelection);
  list->setMaximumHeight(180);
  dlg.body()->addWidget(list);
  auto* replace        = dlg.addButton(QCoreApplication::translate("CollectionSession", "Replace them"), true);
  auto* keep           = dlg.addButton(QCoreApplication::translate("CollectionSession", "Keep the installed ones"));
  auto* cancel         = dlg.addButton(QCoreApplication::translate("CollectionSession", "Cancel"));
  QPushButton* clicked = nullptr;
  for (auto* b : {replace, keep, cancel}) {
    QObject::connect(b, &QPushButton::clicked, &dlg, [&dlg, &clicked, b] {
      clicked = b;
      dlg.accept();
    });
  }
  dlg.askFirst(cancel);
  dlg.exec();

  return clicked == replace ? ExistingChoice::Replace
         : clicked == keep  ? ExistingChoice::Keep
                            : ExistingChoice::Cancel;
}

ICollectionHost::DeletedChoice
OrganizerCollectionHost::askDeleted(const QStringList& names, int count)
{
  FluentContentDialog dlg(
      qApp->activeWindow(), QStringLiteral("CollectionDeletedDialog"),
      QCoreApplication::translate("CollectionSession", "Mods you deleted"),
      QCoreApplication::translate(
          "CollectionSession",
          "%n mod(s) that this collection installed were deleted since. Install them "
          "again, or leave them out of the collection? Left-out mods can be installed "
          "later with Try again in their row's right-click menu.",
          "", count));
  auto* list = new QListWidget(&dlg);
  list->addItems(names);
  list->setSelectionMode(QAbstractItemView::NoSelection);
  list->setMaximumHeight(180);
  dlg.body()->addWidget(list);
  auto* reinstall = dlg.addButton(QCoreApplication::translate("CollectionSession", "Install them again"), true);
  auto* leaveOut  = dlg.addButton(QCoreApplication::translate("CollectionSession", "Leave them out"));
  auto* cancel    = dlg.addButton(QCoreApplication::translate("CollectionSession", "Cancel"));
  QPushButton* clicked = nullptr;
  for (auto* b : {reinstall, leaveOut, cancel}) {
    QObject::connect(b, &QPushButton::clicked, &dlg, [&dlg, &clicked, b] {
      clicked = b;
      dlg.accept();
    });
  }
  dlg.askFirst(cancel);
  dlg.exec();

  return clicked == reinstall  ? DeletedChoice::Reinstall
         : clicked == leaveOut ? DeletedChoice::LeaveOut
                               : DeletedChoice::Cancel;
}

bool OrganizerCollectionHost::confirmLowSpace(const QStringList& lines)
{
  FluentContentDialog dialog(
      qApp->activeWindow(), QStringLiteral("CollectionSpaceDialog"),
      QCoreApplication::translate("CollectionSession", "Not enough free space"),
      QCoreApplication::translate("CollectionSession", "This collection may not fit:\n%1\n\nThe sizes are estimates. If the space "
         "runs out midway, downloads and installs fail and have to be retried. Free "
         "some space, or change the downloads or mods folder in Settings > Paths.")
          .arg(lines.join(QStringLiteral("\n"))));
  auto* go     = dialog.addButton(QCoreApplication::translate("CollectionSession", "Start anyway"), true);
  auto* cancel = dialog.addButton(QCoreApplication::translate("CollectionSession", "Cancel"));
  QObject::connect(go, &QPushButton::clicked, &dialog, &QDialog::accept);
  QObject::connect(cancel, &QPushButton::clicked, &dialog, &QDialog::reject);
  dialog.askFirst(cancel);
  return dialog.exec() == QDialog::Accepted;
}

bool OrganizerCollectionHost::confirmIssues(const QStringList& issues)
{
  FluentContentDialog dialog(
      qApp->activeWindow(), QStringLiteral("CollectionPreflightDialog"),
      QCoreApplication::translate("CollectionSession", "Before installing"),
      QCoreApplication::translate("CollectionSession", "A few things may get in the way of this collection here. You can start "
         "anyway and fix them later."));
  for (const QString& i : issues) {
    auto* label = new QLabel(QStringLiteral("• ") + i, &dialog);
    label->setWordWrap(true);
    label->setTextFormat(Qt::PlainText);
    label->setTextInteractionFlags(Qt::TextSelectableByMouse);
    dialog.body()->addWidget(label);
  }
  auto* go     = dialog.addButton(QCoreApplication::translate("CollectionSession", "Start anyway"), true);
  auto* cancel = dialog.addButton(QCoreApplication::translate("CollectionSession", "Cancel"));
  QObject::connect(go, &QPushButton::clicked, &dialog, &QDialog::accept);
  QObject::connect(cancel, &QPushButton::clicked, &dialog, &QDialog::reject);
  dialog.askFirst(cancel);
  return dialog.exec() == QDialog::Accepted;
}

void OrganizerCollectionHost::status(const QString& text)
{
  MessageDialog::showStatus(text);
}

void OrganizerCollectionHost::beep()
{
  QApplication::beep();
}

void OrganizerCollectionHost::openUrl(const QUrl& url)
{
  shell::Open(url);
}
