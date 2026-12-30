#include "collectionsession.h"
#include "archivebudget.h"
#include "testerevents.h"
#include "collectionnames.h"
#include "nexuscategorygame.h"

#include "shared/appconfig.h"
#include "shared/util.h"

#include <archive.h>
#include <filesystemutilities.h>
#include <iplugingame.h>
#include <log.h>
#include <scriptextender.h>
#include <utility.h>
#include <versioninfo.h>

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QRegularExpression>
#include <QCryptographicHash>
#include <QEventLoop>
#include <QSet>
#include <QThread>
#include <QDirIterator>
#include <QSaveFile>
#include <QSettings>
#include <QStorageInfo>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QUrl>

#include <algorithm>
#include <climits>
#include <filesystem>
#include <system_error>

using namespace MOBase;
using namespace Collections;

namespace
{

// the settings and folders of the program, which the static functions use as well
ICollectionStore& store()
{
  return defaultCollectionStore();
}

// runs job on a worker thread while events (not the user's) go on; below
void runOnWorker(int& waiting, std::function<void()> job);

// the waits and limits below, divided by this in the tests (1 in the program), so a test
// doesn't wait a minute for a retry or write gigabytes for an archive that is too large
int g_scale = 1;

qint64 scaled(qint64 value)
{
  return std::max<qint64>(1, value / g_scale);
}

// how many Premium downloads run at once
constexpr int PremiumParallel = 3;

// a queued Premium download that hasn't shown up after this long failed
constexpr qint64 QueueTimeoutMs = 120000;

// a collection's archive holds collection.json and its bundled mods
constexpr qint64 MaxArchiveSize = qint64(2) << 30;

ManifestLimits manifestLimits()
{
  ManifestLimits limits;
  limits.bytes        = scaled(limits.bytes);
  limits.mods         = scaled(limits.mods);
  limits.gameVersions = scaled(limits.gameVersions);
  limits.stringBytes  = scaled(limits.stringBytes);
  return limits;
}

// an INI tweak's file (a few lines)
constexpr qint64 MaxIniTweakSize = qint64(4) << 20;

const char* TargetSetting       = "Collections/installTarget";
// the instance's own (TargetSetting kept it for every instance)
const char* TargetInstanceSetting = "Settings/collections_install_target";
const char* AutoDownloadSetting = "Collections/autoDownload";
const char* CategorySeparatorsSetting = "Collections/categorySeparators";

QString targetToString(CollectionSession::Target t)
{
  switch (t) {
  case CollectionSession::Target::NewInstance:
    return QStringLiteral("instance");
  case CollectionSession::Target::NewProfile:
    return QStringLiteral("profile");
  case CollectionSession::Target::CurrentProfile:
    break;
  }
  return QStringLiteral("current");
}

std::optional<CollectionSession::Target> targetFromString(const QString& s)
{
  if (s == "instance") {
    return CollectionSession::Target::NewInstance;
  } else if (s == "profile") {
    return CollectionSession::Target::NewProfile;
  } else if (s == "current") {
    return CollectionSession::Target::CurrentProfile;
  }
  return {};
}

QString pendingPath()
{
  return QDir(store().basePath()).filePath("collections/pending.json");
}

const char* QuietProperty = "mo2r.collectionQuiet";

constexpr int MaxRetries = 3;

const char* PresetProperty       = "mo2r.fomodPreset";
const char* PresetResultProperty = "mo2r.fomodPresetResult";

QString statusToString(CollectionSession::Status s)
{
  switch (s) {
  case CollectionSession::Status::Pending:
    return QStringLiteral("pending");
  case CollectionSession::Status::WaitingForClick:
    return QStringLiteral("waiting");
  case CollectionSession::Status::Downloading:
    return QStringLiteral("downloading");
  case CollectionSession::Status::Downloaded:
    return QStringLiteral("downloaded");
  case CollectionSession::Status::Installed:
    return QStringLiteral("installed");
  case CollectionSession::Status::Skipped:
    return QStringLiteral("skipped");
  case CollectionSession::Status::Failed:
    return QStringLiteral("failed");
  }
  return QStringLiteral("pending");  // cov-exclude: every status is handled above; the compiler wants a return
}

CollectionSession::Status statusFromString(const QString& s)
{
  // a download or a click in progress when MO2 closed is looked for again
  if (s == "downloaded") {
    return CollectionSession::Status::Downloaded;
  } else if (s == "installed") {
    return CollectionSession::Status::Installed;
  } else if (s == "skipped") {
    return CollectionSession::Status::Skipped;
  } else if (s == "failed") {
    return CollectionSession::Status::Failed;
  }
  return CollectionSession::Status::Pending;
}

bool sameName(const QString& a, const QString& b)
{
  return !a.isEmpty() && a.compare(b, Qt::CaseInsensitive) == 0;
}

bool isDownloadComplete(DownloadManager::DownloadState s)
{
  return s == DownloadManager::STATE_READY || s == DownloadManager::STATE_INSTALLED ||
         s == DownloadManager::STATE_UNINSTALLED || s == DownloadManager::STATE_NOFETCH;
}

bool isDownloadRunning(DownloadManager::DownloadState s)
{
  return s == DownloadManager::STATE_STARTED || s == DownloadManager::STATE_DOWNLOADING ||
         s == DownloadManager::STATE_PAUSING || s == DownloadManager::STATE_PAUSED ||
         s == DownloadManager::STATE_FETCHINGMODINFO ||
         s == DownloadManager::STATE_FETCHINGFILEINFO ||
         s == DownloadManager::STATE_FETCHINGMODINFO_MD5;
}

// GraphQL numbers that may come as strings (BigInt)
qint64 toInt64(const QVariant& v)
{
  return v.toString().toLongLong();
}

QString graphQLError(const QVariantMap& result)
{
  const QVariantList errors = result.value("errors").toList();
  if (errors.isEmpty()) {
    return {};
  }
  return errors.first().toMap().value("message").toString();
}

const char* MetaQuery = R"(query ($slug: String!) {
  collection(slug: $slug, viewAdultContent: true) {
    name
    user { name }
    game { domainName }
    latestPublishedRevision { revisionNumber }
  }
})";

const char* FilesQuery = R"(query ($slug: String!, $revision: Int) {
  collectionRevision(slug: $slug, revision: $revision, viewAdultContent: true) {
    revisionNumber
    downloadLink
    gameVersions { reference }
    collection {
      name user { name } game { domainName }
      latestPublishedRevision { revisionNumber }
    }
    modFiles {
      optional
      fileId
      file { modId name version sizeInBytes uri category mod { name status modCategory { categoryId name } } }
    }
  }
})";

}  // namespace

CollectionSession::CollectionSession(ICollectionHost& host, const CollectionLink& link,
                                     QObject* parent)
    : QObject(parent), m_host(host), m_link(link), m_revision(link.revision)
{
  m_target       = lastTarget();
  m_autoDownload = lastAutoDownload();
  m_categorySeparators = lastCategorySeparators();
  if (m_target == Target::NewInstance && !canMakeInstance()) {
    m_target = Target::NewProfile;
  }

  m_saveTimer.setSingleShot(true);
  m_saveTimer.setInterval(static_cast<int>(scaled(3000)));
  connect(&m_saveTimer, &QTimer::timeout, this, [this] {
    flushState();
  });

  m_scanTimer.setSingleShot(true);
  m_scanTimer.setInterval(static_cast<int>(scaled(250)));
  connect(&m_scanTimer, &QTimer::timeout, this, &CollectionSession::scanDownloads);

  m_watchdog.setInterval(static_cast<int>(scaled(5000)));
  connect(&m_watchdog, &QTimer::timeout, this, &CollectionSession::scheduleScan);

  m_host.attach(this);
}

CollectionSession::~CollectionSession()
{
  // the folders' reading stops at its next files, and is waited for: it
  // isn't left walking folders while MO2 ends
  if (m_conflictWorker) {
    QThread* worker = m_conflictWorker;
    worker->disconnect(this);
    worker->requestInterruption();
    worker->wait();
  }
  if (m_stage == Stage::Running) {
    QCoreApplication::instance()->setProperty(QuietProperty, QVariant());
    QCoreApplication::instance()->setProperty("mo2r.collectionQuietHidden", QVariant());
    m_host.setDirectoryRefreshDeferred(false);
  }
  m_host.detach();
  if (m_archiveReply) {
    m_archiveReply->disconnect(this);
    m_archiveReply->abort();
    m_archiveReply->deleteLater();
    m_archiveFile.close();
    m_archiveFile.remove();
  }
  if (m_started) {
    saveState();
  }
  flushState();
}

// ---------------------------------------------------------------------------
// notices of the host

void CollectionSession::onCredentialsReceived()
{
  QTimer::singleShot(0, this, [this] {
    emit changed();
    if (m_stage != Stage::Running || downloadsAutomatically() || !m_autoOpen) {
      return;
    }
    for (const auto& e : m_entries) {
      if (e.status == Status::WaitingForClick) {
        return;
      }
    }
    openNext();
  });
}

void CollectionSession::onExtractionProgress(int percent)
{
  if (m_installRow < 0 || percent == m_installPercent) {
    return;
  }
  m_installPercent = percent;
  emit entryChanged(m_installRow);
  // paused before this extraction began (an archive can need more than one): cut
  // here, unless the user has pressed Continue since
  if (m_unpackStopped && m_stage != Stage::Running) {
    m_unpackCut = m_host.cancelInstall() || m_unpackCut;
  }
}

void CollectionSession::setScaleForTest(int divisor)
{
  g_scale = std::max(1, divisor);
}

void CollectionSession::setExtractionSpaceLimitForTest(std::function<qint64()> limit)
{
  m_extractionSpaceLimit = std::move(limit);
}

void CollectionSession::setSwitchProfile(std::function<bool(const QString&)> f)
{
  m_switchProfile = std::move(f);
}

QString CollectionSession::statePath(const QString& slug, int revision)
{
  // the slug names files: nothing else than letters, digits, "_" and "-"
  if (!isValidSlug(slug) || revision < 0) {
    return {};
  }
  return QDir(store().basePath())
      .filePath(QStringLiteral("collections/%1-%2.json").arg(slug).arg(revision));
}

// ---------------------------------------------------------------------------
// what the collection is

QString CollectionSession::displayName() const
{
  if (!m_name.isEmpty()) {
    return m_name;
  }
  if (!m_manifest.name.isEmpty()) {
    return m_manifest.name;
  }
  return m_link.slug;
}

QString CollectionSession::author() const
{
  return !m_author.isEmpty() ? m_author : m_manifest.author;
}

QString CollectionSession::gameName() const
{
  const QString domain = !m_domain.isEmpty() ? m_domain : m_link.game;
  for (IPluginGame* game : m_host.allGames()) {
    if (game != nullptr && sameName(game->gameNexusName(), domain)) {
      return game->displayGameName();
    }
  }
  return domain;
}

bool CollectionSession::isPremium() const
{
  return m_host.accountPremium();
}

bool CollectionSession::isBethesda() const
{
  return m_host.isBethesda();
}

const CollectionMod& CollectionSession::modOf(const Entry& e) const
{
  return m_manifest.mods[e.mod];
}

qint64 CollectionSession::totalSize() const
{
  qint64 total = 0;
  for (const auto& e : m_entries) {
    if (e.selected) {
      total += e.size;
    }
  }
  return total;
}

qint64 CollectionSession::remainingSize() const
{
  qint64 total = 0;
  for (const auto& e : m_entries) {
    if (e.selected && modOf(e).type != SourceType::Bundle &&
        (e.status == Status::Pending || e.status == Status::WaitingForClick ||
         e.status == Status::Downloading)) {
      total += e.size;
    }
  }
  return total;
}

int CollectionSession::count(Status s) const
{
  return static_cast<int>(std::count_if(m_entries.begin(), m_entries.end(),
                                        [s](const Entry& e) {
                                          return e.status == s;
                                        }));
}

bool CollectionSession::isFinished(const Entry& e) const
{
  return !e.selected || e.status == Status::Installed || e.status == Status::Skipped ||
         e.status == Status::Failed;
}

QString CollectionSession::domainOf(const Entry& e) const
{
  const QString d = modOf(e).domainName;
  return !d.isEmpty() ? d : m_domain;
}

QString CollectionSession::nexusPage(const Entry& e) const
{
  // another game's file is downloaded by hand: no "mod manager" link, which
  // this instance would refuse
  const auto& m = modOf(e);
  return QStringLiteral("https://www.nexusmods.com/%1/mods/%2?tab=files&file_id=%3%4")
      .arg(QString::fromUtf8(QUrl::toPercentEncoding(domainOf(e))))
      .arg(m.modId)
      .arg(m.fileId)
      .arg(e.byHand ? QString() : QStringLiteral("&nmm=1"));
}

// ---------------------------------------------------------------------------
// options

void CollectionSession::setTarget(Target t)
{
  if (placeFixed() || (t == Target::NewInstance && !canMakeInstance())) {
    return;
  }
  m_target = t;
  store().setInstanceValue(TargetInstanceSetting, targetToString(t));
  saveState();
}

CollectionSession::Target CollectionSession::lastTarget()
{
  return targetFromString(store().instanceValue(TargetInstanceSetting, TargetSetting).toString())
      .value_or(Target::NewInstance);
}

void CollectionSession::setAutoDownload(bool b)
{
  m_autoDownload = b;
  store().setGlobalValue(AutoDownloadSetting, b);
  saveState();
  emit changed();
  scheduleScan();
}

void CollectionSession::setCategorySeparators(bool b)
{
  m_categorySeparators = b;
  store().setGlobalValue(CategorySeparatorsSetting, b);
  saveState();
}

bool CollectionSession::lastCategorySeparators()
{
  return store().globalValue(CategorySeparatorsSetting, true).toBool();
}

bool CollectionSession::lastAutoDownload()
{
  return store().globalValue(AutoDownloadSetting, true).toBool();
}

bool CollectionSession::downloadsAutomatically() const
{
  if (!m_autoDownload) {
    return false;
  }
  return !m_host.accountKnown() || m_host.accountPremium();
}

bool CollectionSession::canMakeInstance() const
{
  return m_host.canChangeInstance();
}

void CollectionSession::setInstanceName(const QString& name)
{
  m_instanceName = name;
}

QString CollectionSession::instanceNameProblem(const QString& name) const
{
  const QString trimmed = name.trimmed();
  if (trimmed.isEmpty()) {
    return tr("Enter a name for the instance.");
  }
  QString fixed = trimmed;
  if (!fixDirectoryName(fixed) || fixed != trimmed) {
    return tr("Windows doesn't allow this name for a folder.");
  }

  // a folder with that name, in any case
  if (QFileInfo::exists(m_host.instancePath(trimmed))) {
    return tr("An instance with this name already exists.");
  }
  for (const QString& path : m_host.globalInstancePaths()) {
    if (QFileInfo(path).fileName().compare(trimmed, Qt::CaseInsensitive) == 0) {
      return tr("An instance with this name already exists.");
    }
  }
  return {};
}

bool CollectionSession::claims(const QString& nxmUrl) const
{
  static const QRegularExpression exp(
      QStringLiteral("^nxm://[^/]+/mods/(\\d+)/files/(\\d+)"),
      QRegularExpression::CaseInsensitiveOption);
  const auto m = exp.match(nxmUrl.trimmed());
  if (!m.hasMatch() || m_entries.empty() ||
      (m_stage != Stage::Running && m_stage != Stage::Paused)) {
    return false;
  }
  const int modId  = m.captured(1).toInt();
  const int fileId = m.captured(2).toInt();
  for (const auto& e : m_entries) {
    const auto& mod = modOf(e);
    if (e.selected && !e.byHand && mod.type == SourceType::Nexus &&
        mod.modId == modId && mod.fileId == fileId &&
        (e.status == Status::Pending || e.status == Status::WaitingForClick ||
         e.status == Status::Downloading)) {
      return true;
    }
  }
  return false;
}

QString CollectionSession::takePendingCollection()
{
  QFile f(pendingPath());
  if (!f.open(QIODevice::ReadOnly)) {
    return {};
  }
  const QString link =
      QJsonDocument::fromJson(f.readAll()).object().value("link").toString();
  f.close();
  // once: a collection that fails to open doesn't come back at every start
  if (!QFile::remove(f.fileName())) {
    log::warn("the pending collection note couldn't be removed: {}", f.fileName());
  }
  return isCollectionNxmLink(link) ? link : QString();
}

std::optional<CollectionSession::Unfinished> CollectionSession::findUnfinished()
{
  const QDir dir(QDir(store().basePath()).filePath("collections"));
  if (!dir.exists()) {
    return {};
  }
  // newest first
  for (const QFileInfo& fi : dir.entryInfoList({QStringLiteral("*.json")}, QDir::Files,
                                               QDir::Time)) {
    if (fi.fileName().compare(QStringLiteral("pending.json"), Qt::CaseInsensitive) == 0) {
      continue;
    }
    QFile f(fi.absoluteFilePath());
    if (!f.open(QIODevice::ReadOnly)) {
      continue;
    }
    const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
    if (!o.value("started").toBool() || o.value("finished").toBool() ||
        o.value("noResumeOffer").toBool()) {
      continue;
    }
    const QString slug   = o.value("slug").toString();
    const QString game   = o.value("game").toString();
    const int revision   = o.value("revision").toInt(-1);
    const QString link   = QStringLiteral("nxm://%1/collections/%2/revisions/%3")
                             .arg(game, slug)
                             .arg(revision);
    if (game.isEmpty() || !isValidSlug(slug) || revision <= 0 ||
        !isCollectionNxmLink(link)) {
      continue;
    }
    Unfinished u;
    u.link      = link;
    u.name      = o.value("name").toString(slug);
    u.statePath = fi.absoluteFilePath();
    for (const auto& v : o.value("entries").toArray()) {
      const QJsonObject e = v.toObject();
      const auto status   = statusFromString(e.value("status").toString());
      if (!e.value("selected").toBool(true) && status != Status::Installed) {
        continue;
      }
      ++u.total;
      if (status == Status::Installed || status == Status::Skipped) {
        ++u.done;
      }
    }
    return u;
  }
  return {};
}

void CollectionSession::stopOfferingResume(const QString& path)
{
  QFile f(path);
  if (!f.open(QIODevice::ReadOnly)) {
    return;
  }
  QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
  f.close();
  if (o.isEmpty()) {
    return;
  }
  o.insert("noResumeOffer", true);
  QSaveFile out(path);
  if (!out.open(QIODevice::WriteOnly) ||
      out.write(QJsonDocument(o).toJson(QJsonDocument::Compact)) < 0 || !out.commit()) {
    log::warn("collection state couldn't be saved to {}", path);
  }
}

void CollectionSession::setProfileName(const QString& name)
{
  if (m_profileMade) {
    return;
  }
  m_profileName = name;
  saveState();
}

void CollectionSession::setSeparatorName(const QString& name)
{
  m_separatorName = name;
  saveState();
}

void CollectionSession::setAutoOpenNext(bool b)
{
  m_autoOpen = b;
  saveState();
}

void CollectionSession::setSelected(int row, bool selected)
{
  if (row < 0 || row >= static_cast<int>(m_entries.size())) {
    return;
  }
  Entry& e = m_entries[row];
  if (!modOf(e).optional || e.selected == selected) {
    return;
  }
  if (selected && e.status != Status::Installed) {
    // Re-check the archive and bring back Continue after a completed install.
    retry(row);
    return;
  }
  e.selected = selected;
  if (!selected && e.status != Status::Installed) {
    setStatus(row, Status::Skipped, tr("Not selected"));
  }
  saveState();
  emit changed();
  scheduleScan();
}

// ---------------------------------------------------------------------------
// loading

void CollectionSession::setStage(Stage s)
{
  const bool wasRunning = m_stage == Stage::Running;
  m_stage = s;
  // the per-file notices (and their sound) stay quiet while it runs: the
  // window shows the progress
  QCoreApplication::instance()->setProperty(QuietProperty,
                                            s == Stage::Running ? QVariant(true) : QVariant());

  // MO2 Revamped: one notice when it starts or goes on (a resume at start,
  // Continue, Retry failed) and one when it stops, with what came of it;
  // nothing for each mod in between (the window and the log have them)
  int mods = 0, installed = 0, failed = 0, skipped = 0;
  for (const auto& e : m_entries) {
    if (!e.selected) {
      continue;
    }
    ++mods;
    installed += e.status == Status::Installed ? 1 : 0;
    failed += e.status == Status::Failed ? 1 : 0;
    skipped += e.status == Status::Skipped ? 1 : 0;
  }
  if (!wasRunning && s == Stage::Running) {
    QCoreApplication::instance()->setProperty("mo2r.collectionQuietHidden", QVariant());
    m_host.status(
        installed > 0
            ? tr("Continuing the collection \"%1\": %2 of %3 mods are done. Its "
                 "window shows the progress.")
                  .arg(displayName())
                  .arg(installed)
                  .arg(mods)
            : tr("Installing the collection \"%1\" (%2 mods). Its window shows the "
                 "progress.")
                  .arg(displayName())
                  .arg(mods));
  } else if (wasRunning && s != Stage::Running) {
    const int hidden =
        QCoreApplication::instance()->property("mo2r.collectionQuietHidden").toInt();
    QCoreApplication::instance()->setProperty("mo2r.collectionQuietHidden", QVariant());
    log::info("collection {}: {} notices weren't shown while it ran", m_link.slug,
              hidden);
    // MO2 Revamped: Tester mode: how the collection's install ended
    if (s == Stage::Done || s == Stage::Error) {
      TesterEvents::record(
          QStringLiteral("collection.install"),
          s == Stage::Error ? TesterEvents::Result::Failed
          : failed > 0      ? TesterEvents::Result::Warning
                            : TesterEvents::Result::Ok,
          QStringLiteral("%1 mods: %2 installed, %3 failed, %4 skipped%5")
              .arg(mods)
              .arg(installed)
              .arg(failed)
              .arg(skipped)
              .arg(s == Stage::Error ? ": " + m_error : QString()));
    }
    if (s == Stage::Done) {
      m_host.status(
          tr("The collection \"%1\" is finished: %2 installed, %3 failed, %4 "
             "skipped.")
              .arg(displayName())
              .arg(installed)
              .arg(failed)
              .arg(skipped));
    } else if (s == Stage::Paused) {
      m_host.status(tr("The collection \"%1\" is paused: %2 of %3 mods "
                                   "are done.")
                                    .arg(displayName())
                                    .arg(installed)
                                    .arg(mods));
    }
  }
  if (s == Stage::Running) {
    m_watchdog.start();
  } else {
    m_watchdog.stop();
  }
  // each installed mod's refresh would rebuild every mod's files into the
  // virtual structure again: while it runs, that happens once, when it pauses,
  // finishes or before a program starts (see finalize() for the end)
  m_host.setDirectoryRefreshDeferred(s == Stage::Running && !m_finalizing);
  emit changed();
}

void CollectionSession::fail(const QString& message)
{
  log::warn("collection {}: {}", m_link.slug, message);
  m_error = message;
  setStage(Stage::Error);
}

void CollectionSession::setLoading(const QString& text)
{
  m_loadingText = text;
  emit changed();
}

void CollectionSession::load()
{
  // the slug names the state file and the archive
  if (!isValidSlug(m_link.slug)) {
    fail(tr("This isn't the address of a collection."));
    return;
  }

  if (!m_link.game.isEmpty() && !checkGame(m_link.game)) {
    return;
  }

  // MO2 Revamped: the requests would wait for a sign-in that offline mode never checks
  if (m_host.offlineMode()) {
    fail(tr("Offline mode: Nexus isn't asked for collections. Turn offline mode off in "
            "Settings, then open the collection again."));
    return;
  }

  if (m_revision >= 0) {
    loadState();
    requestFiles();
  } else {
    requestMetadata();
  }

  // requests wait for the Nexus sign-in; without one they wait for good
  QPointer<CollectionSession> self(this);
  QTimer::singleShot(static_cast<int>(scaled(15000)), this, [self] {
    if (self && self->m_stage == Stage::Loading &&
        (self->m_metaRequest >= 0 || self->m_filesRequest >= 0) &&
        !self->m_host.accountKnown()) {
      self->setLoading(tr("Waiting for the Nexus sign-in. If Mod Organizer isn't "
                          "signed in, sign in under Settings > Nexus."));
    }
  });
}

bool CollectionSession::gameMatches(const QString& domain) const
{
  const IPluginGame* game = m_host.managedGame();
  if (game == nullptr) {
    return false;
  }

  // the games the download manager takes links for
  if (sameName(domain, game->gameNexusName()) ||
      sameName(domain, game->gameShortName())) {
    return true;
  }
  for (const QString& name : game->validShortNames()) {
    if (const IPluginGame* other = m_host.game(name)) {
      if (sameName(domain, other->gameNexusName()) ||
          sameName(domain, other->gameShortName())) {
        return true;
      }
    }
  }
  return false;
}

bool CollectionSession::checkGame(const QString& domain)
{
  const IPluginGame* game = m_host.managedGame();
  if (game == nullptr || domain.isEmpty() || gameMatches(domain)) {
    return true;
  }

  QString linkGame = domain;
  for (IPluginGame* g : m_host.allGames()) {
    if (g != nullptr && sameName(domain, g->gameNexusName())) {
      linkGame = g->displayGameName();
      break;
    }
  }
  fail(tr("This collection is for %1, but this instance manages %2. Open it from an "
          "instance for %1.")
           .arg(linkGame)
           .arg(game->displayGameName()));
  return false;
}

void CollectionSession::requestMetadata()
{
  setLoading(tr("Asking Nexus about the collection…"));
  QJsonObject vars;
  vars.insert("slug", m_link.slug);
  m_metaRequest = m_host.requestGraphQL(QString::fromUtf8(MetaQuery), vars);
  if (m_metaRequest < 0) {
    fail(tr("Nexus can't be reached right now: the request limit was reached. "
            "Try again later."));
  }
}

void CollectionSession::requestFiles()
{
  setLoading(tr("Reading the collection's mod list…"));
  QJsonObject vars;
  vars.insert("slug", m_link.slug);
  vars.insert("revision", m_revision);
  m_filesRequest = m_host.requestGraphQL(QString::fromUtf8(FilesQuery), vars);
  if (m_filesRequest < 0) {
    fail(tr("Nexus can't be reached right now: the request limit was reached. "
            "Try again later."));
  }
}

void CollectionSession::onApiFailed(QString, int, int, QVariant, int id, int code,
                                    const QString& error)
{
  if (id < 0 || (id != m_metaRequest && id != m_filesRequest && id != m_linkRequest)) {
    return;
  }
  m_metaRequest = m_filesRequest = m_linkRequest = -1;

  if (code == 401 || code == 403 ||
      !m_host.accountKnown()) {
    fail(tr("Nexus refused the request (%1). Sign in to Nexus in Settings, then open "
            "the collection again.")
             .arg(error));
  } else {
    fail(tr("Nexus didn't answer: %1").arg(error));
  }
}

void CollectionSession::onApiResult(QVariant, QVariant result, int id)
{
  if (id < 0) {
    return;
  }

  const QVariantMap map = result.toMap();

  if (id == m_metaRequest) {
    m_metaRequest = -1;
    const QVariantMap c = map.value("data").toMap().value("collection").toMap();
    if (c.isEmpty()) {
      const QString e = graphQLError(map);
      fail(e.isEmpty() ? tr("This collection wasn't found on Nexus.")
                       : tr("This collection wasn't found on Nexus: %1").arg(e));
      return;
    }
    m_name   = c.value("name").toString();
    m_author = c.value("user").toMap().value("name").toString();
    m_domain = c.value("game").toMap().value("domainName").toString();
    if (!checkGame(m_domain)) {
      return;
    }
    m_revision =
        c.value("latestPublishedRevision").toMap().value("revisionNumber").toInt();
    if (m_revision <= 0) {
      fail(tr("This collection has no published revision."));
      return;
    }
    loadState();
    requestFiles();
  } else if (id == m_filesRequest) {
    m_filesRequest = -1;
    const QVariantMap r = map.value("data").toMap().value("collectionRevision").toMap();
    if (r.isEmpty()) {
      const QString e = graphQLError(map);
      fail(e.isEmpty() ? tr("Revision %1 of this collection wasn't found on Nexus.")
                             .arg(m_revision)
                       : tr("Revision %1 of this collection wasn't found on Nexus: %2")
                             .arg(m_revision)
                             .arg(e));
      return;
    }
    const QVariantMap c = r.value("collection").toMap();
    if (m_name.isEmpty()) {
      m_name = c.value("name").toString();
    }
    if (m_author.isEmpty()) {
      m_author = c.value("user").toMap().value("name").toString();
    }
    m_domain = c.value("game").toMap().value("domainName").toString();
    if (!checkGame(m_domain)) {
      return;
    }
    m_downloadLink = r.value("downloadLink").toString();
    m_latestRevision =
        c.value("latestPublishedRevision").toMap().value("revisionNumber").toInt();

    // Nexus can also supply the whole mod list in reduced mode. Check the
    // number of rows before building the map, even if file IDs repeat.
    const auto limits = manifestLimits();
    const auto files = r.value("modFiles").toList();
    const auto versions = r.value("gameVersions").toList();
    if (files.size() > limits.mods || versions.size() > limits.gameVersions) {
      fail(tr("The collection's mod list is too large."));
      return;
    }
    qsizetype textLeft = limits.textBytes / sizeof(QChar);
    auto fits = [&](const QString& text) {
      if (text.size() > limits.stringBytes / qsizetype(sizeof(QChar)) ||
          text.size() > textLeft) {
        return false;
      }
      textLeft -= text.size();
      return true;
    };
    m_files.clear();
    for (const QVariant& v : files) {
      const QVariantMap mf   = v.toMap();
      const QVariantMap file = mf.value("file").toMap();
      NexusFile f;
      f.modId    = file.value("modId").toInt();
      f.name     = file.value("name").toString();
      f.version  = file.value("version").toString();
      f.uri      = file.value("uri").toString();
      f.size     = toInt64(file.value("sizeInBytes"));
      f.modName  = file.value("mod").toMap().value("name").toString();
      const QVariantMap category =
          file.value("mod").toMap().value("modCategory").toMap();
      f.categoryId = category.value("categoryId").toInt();
      f.category   = category.value("name").toString();
      f.optional = mf.value("optional").toBool();
      f.fileCategory = file.value("category").toString();
      f.modStatus    = file.value("mod").toMap().value("status").toString();
      if (!fits(f.name) || !fits(f.version) || !fits(f.uri) || !fits(f.modName) ||
          !fits(f.category) || !fits(f.fileCategory) || !fits(f.modStatus)) {
        fail(tr("The collection's mod list is too large."));
        return;
      }
      m_files[mf.value("fileId").toInt()] = f;
    }
    m_gameVersions.clear();
    for (const QVariant& v : versions) {
      const QString reference = v.toMap().value("reference").toString();
      if (!fits(reference)) {
        fail(tr("The collection's mod list is too large."));
        return;
      }
      const QString version = reference.trimmed();
      if (!version.isEmpty() && !m_gameVersions.contains(version)) {
        m_gameVersions.append(version);
      }
    }
    findOrFetchArchive();
  } else if (id == m_linkRequest) {
    m_linkRequest      = -1;
    // {"download_links": [{"URI": ..., "name": ..., "short_name": ...}]}, the
    // first being Nexus's preferred server
    QString link;
    for (const QVariant& v : map.value("download_links").toList()) {
      const QVariantMap m = v.toMap();
      link = m.value("URI", m.value("uri")).toString();
      if (!link.isEmpty()) {
        break;
      }
    }
    if (link.isEmpty()) {
      fail(tr("Nexus gave no link to download the collection."));
      return;
    }
    downloadArchive(link);
  }
}

void CollectionSession::findOrFetchArchive()
{
  const QString base =
      QStringLiteral("%1-%2").arg(m_link.slug).arg(m_revision);
  QDir dir(QDir(m_host.downloadOutputDirectory()).filePath("collections"));

  // an archive fetched before
  if (dir.exists()) {
    for (const QFileInfo& fi :
         dir.entryInfoList({base + ".*"}, QDir::Files, QDir::Name)) {
      if (fi.suffix().compare("part", Qt::CaseInsensitive) != 0 && fi.size() > 0) {
        m_archivePath = fi.absoluteFilePath();
        readManifest();
        return;
      }
    }
  }

  if (m_downloadLink.isEmpty()) {
    fail(tr("Nexus gave no link to download the collection."));
    return;
  }

  setLoading(tr("Asking Nexus for the collection's archive…"));
  m_linkRequest = m_host.requestApiPath(m_downloadLink);
  if (m_linkRequest < 0) {
    fail(tr("Nexus can't be reached right now: the request limit was reached. "
            "Try again later."));
  }
}

void CollectionSession::downloadArchive(const QString& link)
{
  const QUrl url(link);
  if (!url.isValid() || url.scheme().compare("https", Qt::CaseInsensitive) != 0) {
    fail(tr("Nexus gave an invalid link to download the collection."));
    return;
  }

  QString ext = QFileInfo(url.path()).suffix().toLower();
  if (ext != "7z" && ext != "zip" && ext != "rar") {
    ext = QStringLiteral("7z");
  }

  QDir dir(QDir(m_host.downloadOutputDirectory()).filePath("collections"));
  if (!dir.mkpath(".")) {
    fail(tr("The folder %1 couldn't be created.").arg(QDir::toNativeSeparators(dir.path())));
    return;
  }
  m_archivePath =
      dir.filePath(QStringLiteral("%1-%2.%3").arg(m_link.slug).arg(m_revision).arg(ext));
  m_archiveFile.setFileName(m_archivePath + ".part");
  if (!m_archiveFile.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
    fail(tr("%1 couldn't be written.").arg(QDir::toNativeSeparators(m_archivePath)));
    return;
  }

  setLoading(tr("Downloading the collection…"));
  QNetworkRequest request(url);
  request.setHeader(QNetworkRequest::UserAgentHeader, m_host.userAgent());
  request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                       QNetworkRequest::NoLessSafeRedirectPolicy);
  m_archiveReply = m_host.get(request);

  connect(m_archiveReply, &QNetworkReply::readyRead, this, [this] {
    if (!m_archiveReply) {
      return;
    }
    const QByteArray data = m_archiveReply->readAll();
    if (m_archiveFile.write(data) != data.size()) {
      m_archiveProblem = tr("%1 couldn't be written.")
                             .arg(QDir::toNativeSeparators(m_archivePath));
      m_archiveReply->abort();
    } else if (m_archiveFile.size() > scaled(MaxArchiveSize)) {
      m_archiveProblem = tr("The collection's archive is too large.");
      m_archiveReply->abort();
    }
  });
  connect(m_archiveReply, &QNetworkReply::downloadProgress, this,
          [this](qint64 received, qint64 total) {
            if (total > 0) {
              setLoading(tr("Downloading the collection… %1%")
                             .arg(received * 100 / total));
            }
          });
  connect(m_archiveReply, &QNetworkReply::finished, this,
          &CollectionSession::archiveDownloaded);
}

void CollectionSession::archiveDownloaded()
{
  QNetworkReply* reply = m_archiveReply;
  if (reply == nullptr) {
    return;
  }
  reply->deleteLater();
  m_archiveReply = nullptr;

  const QByteArray rest = reply->readAll();
  if (m_archiveProblem.isEmpty() && m_archiveFile.write(rest) != rest.size()) {
    m_archiveProblem =
        tr("%1 couldn't be written.").arg(QDir::toNativeSeparators(m_archivePath));
  }
  const qint64 written = m_archiveFile.size();
  m_archiveFile.close();

  // a full disk, a cut connection: never kept as if whole
  const QVariant length = reply->header(QNetworkRequest::ContentLengthHeader);
  if (m_archiveProblem.isEmpty() && reply->error() == QNetworkReply::NoError &&
      length.isValid() && length.toLongLong() != written) {
    m_archiveProblem = tr("The collection's download was incomplete.");
  }
  if (!m_archiveProblem.isEmpty()) {
    m_archiveFile.remove();
    const QString problem = m_archiveProblem;
    m_archiveProblem.clear();
    fail(problem);
    return;
  }

  if (reply->error() != QNetworkReply::NoError) {
    m_archiveFile.remove();
    // the link's key stays out of the message
    QString message = reply->errorString();
    message.replace(QRegularExpression(QStringLiteral("\\?\\S*")), QString());
    fail(tr("The collection couldn't be downloaded: %1").arg(message));
    return;
  }

  QFile::remove(m_archivePath);
  if (!m_archiveFile.rename(m_archivePath)) {
    fail(tr("%1 couldn't be written.").arg(QDir::toNativeSeparators(m_archivePath)));
    return;
  }
  readManifest();
}

void CollectionSession::readManifest()
{
  setLoading(tr("Reading the collection…"));

  // opened and read on a worker: in a solid 7z of hundreds of MB the
  // decompressor goes through what comes before collection.json, and the
  // window (and MO2) kept still meanwhile
  QString problem;
  std::optional<CollectionManifest> parsed;
  bool overLimit = false;
  const auto limits = manifestLimits();
  const QString archivePath = m_archivePath;
  runOnWorker(m_waiting, [&problem, &parsed, &overLimit, limits, archivePath] {
    std::unique_ptr<Archive> archive = CreateArchive();
    if (!archive->isValid()) {
      problem = tr("the archive library couldn't be loaded");
      return;
    }
    if (!archive->open(archivePath.toStdWString(), {})) {
      problem = tr("the archive couldn't be opened");
      return;
    }
    FileData* manifestFile = nullptr;
    for (FileData* f : archive->getFileList()) {
      const QString path = QString::fromStdWString(f->getArchiveFilePath());
      if (!f->isDirectory() && path.compare("collection.json", Qt::CaseInsensitive) == 0) {
        manifestFile = f;
        break;
      }
    }
    QTemporaryDir temp;
    if (manifestFile == nullptr) {
      problem = tr("it has no collection.json");
    } else if (manifestFile->getSize() > uint64_t(limits.bytes)) {
      // MO2 Revamped: before it is written out, not after
      overLimit = true;
    } else if (!temp.isValid()) {
      problem = tr("no temporary folder");
    } else {
      manifestFile->addOutputFilePath(L"collection.json");
      if (!archive->extract(QDir::toNativeSeparators(temp.path()).toStdWString(), {}, {},
                            {})) {
        problem = tr("collection.json couldn't be extracted");  // cov-exclude: the archive library returns true for every damaged archive a test can make; it fails on a read error of the drive
      } else {  // cov-exclude: the jump past the branch above, which can't be made
        QFile f(QDir(temp.path()).filePath("collection.json"));
        if (!f.open(QIODevice::ReadOnly)) {
          problem = tr("collection.json couldn't be read");  // cov-exclude: the file was just extracted into the temporary folder
        } else if (const auto size = f.size(); size > limits.bytes) {
          overLimit = true;
        } else {
          const QByteArray data = f.read(size);
          if (data.size() != size || !f.atEnd()) {
            problem = tr("collection.json couldn't be read");
          } else {
            QString error;
            parsed = CollectionManifest::parse(data, &error, limits, &overLimit);
            if (!parsed) {
              problem = tr("collection.json is not valid: %1").arg(error);
            }
          }
        }
      }
    }
    archive->close();
  });
  // A limit is deterministic. Keep the cached archive, don't download it
  // again or start an incomplete collection without the curator's choices.
  if (overLimit) {
    fail(tr("The collection couldn't be read: %1.").arg(tr("collection.json is too large")));
    return;
  }
  if (parsed) {
    m_manifest     = std::move(*parsed);
    m_haveManifest = true;
  }

  if (!m_haveManifest) {
    log::warn("collection {}: {}", m_link.slug, problem);

    // a damaged archive (a cut download, a disk error) is removed and
    // fetched again, once
    if (!m_refetched && !m_downloadLink.isEmpty()) {
      m_refetched = true;
      if (!QFile::remove(m_archivePath)) {
        log::warn("collection {}: the damaged archive couldn't be removed", m_link.slug);
      }
      m_archivePath.clear();
      findOrFetchArchive();
      return;
    }

    if (m_files.empty()) {
      fail(tr("The collection couldn't be read: %1.").arg(problem));
      return;
    }

    // the mod list from Nexus, without installer choices or rules
    m_manifest      = {};
    m_manifest.name = m_name;
    int i           = 0;
    for (const auto& [fileId, f] : m_files) {
      CollectionMod mod;
      mod.index    = i++;
      mod.name     = !f.modName.isEmpty() ? f.modName : f.name;
      mod.version  = f.version;
      mod.optional = f.optional;
      mod.type     = SourceType::Nexus;
      mod.modId    = f.modId;
      mod.fileId   = fileId;
      mod.fileSize = f.size;
      m_manifest.mods.push_back(mod);
    }
    m_haveManifest = true;
    m_reduced      = true;
    m_archivePath.clear();
  }

  buildEntries();
}

QString CollectionSession::uniqueModName(int row, const QSet<QString>& taken) const
{
  // the mod's name on Nexus when it comes from there: the collection keeps the
  // name its author's copy had, often with an older version in it ("CET 1.37.1
  // - Scripting fixes" for 1.38.1)
  const CollectionMod& mod = modOf(m_entries[row]);
  QString base             = mod.name.trimmed();
  if (mod.type == SourceType::Nexus) {
    const auto file = m_files.find(mod.fileId);
    if (file != m_files.end() && !file->second.modName.trimmed().isEmpty()) {
      base = file->second.modName.trimmed();
    }
  }
  if (!makeFolderName(base)) {
    base = QStringLiteral("Mod %1").arg(row + 1);
  }

  // the names of the rows before this one, without case
  QString name = base;
  for (int n = 2; taken.contains(name.toCaseFolded()); ++n) {
    name = QStringLiteral("%1 (%2)").arg(base).arg(n);
  }
  return name;
}

void CollectionSession::followInstalled(const std::vector<int>& rows,
                                        QSet<QString> claimed)
{
  // what each mod of the instance was installed from, read from its meta.ini
  // once, and only when a mod the collection installed is gone
  struct Origin
  {
    QString name;
    std::vector<std::pair<int, int>> files;  // (mod id, file id)
    QString fingerprint;                     // see folderFingerprint()
  };
  std::optional<std::vector<Origin>> origins;
  auto readOrigins = [&] {
    std::vector<Origin> list;
    for (const auto& row : m_host.modRows()) {
      const QString path = row.regular && !row.separator ? m_host.modPath(row.name)
                                                         : QString();
      if (path.isEmpty() || !QFileInfo::exists(QDir(path).filePath("meta.ini"))) {
        continue;
      }
      QSettings meta(QDir(path).filePath("meta.ini"), QSettings::IniFormat);
      Origin origin;
      origin.name        = row.name;
      origin.fingerprint = folderFingerprint(row.name);
      const int count    = meta.beginReadArray("installedFiles");
      for (int i = 0; i < count; ++i) {
        meta.setArrayIndex(i);
        origin.files.emplace_back(meta.value("modid").toInt(), meta.value("fileid").toInt());
      }
      meta.endArray();
      list.push_back(std::move(origin));
    }
    return list;
  };
  // MO2 Revamped: the mod an entry stands for now that its folder is gone,
  // never one found by its archive's name alone (review D3):
  // - the collection's own folder, renamed by the user: the fingerprint taken
  //   when it was installed (when it was made, and its meta.ini) is the same.
  //   For a bundled or external mod, which has no Nexus ids, this is the only
  //   way to know it again;
  // - another mod of the exact same Nexus file (mod and file id): the user's
  //   own, which the entry uses as one kept at the start (*own is false).
  // With more than one, the first in the mod order; empty when there is none
  auto replacementOf = [&](const Entry& e, bool* own) -> QString {
    if (!origins) {
      origins = readOrigins();
    }
    const auto& mod   = m_manifest.mods[e.mod];
    const bool hasIds = mod.modId > 0 && mod.fileId > 0;
    QStringList same, matches;
    for (const auto& origin : *origins) {
      if (claimed.contains(origin.name.toLower())) {
        continue;
      }
      if (sameFolder(origin.fingerprint, e.fingerprint)) {
        same.append(origin.name);
      } else if (hasIds && std::find(origin.files.begin(), origin.files.end(),
                                     std::make_pair(mod.modId, mod.fileId)) !=
                               origin.files.end()) {
        matches.append(origin.name);
      }
    }
    *own = !same.isEmpty();
    if (*own) {
      return same.first();
    }
    if (matches.size() > 1) {
      log::info("collection {}: '{}' is installed more than once ({}); '{}' is taken",
                m_link.slug, e.modName, matches.join(", "), matches.first());
    }
    return matches.isEmpty() ? QString() : matches.first();
  };
  for (int row : rows) {
    Entry& e = m_entries[row];
    // MO2 Revamped: a mod installed then but deleted since is installed
    // again once the user says so at the next start (askAboutDeleted); it
    // was counted as done and left out of the order. One the user
    // only renamed is followed to its new name, and one the user marked as
    // done (perhaps with no mod at all) stays done. Another mod of the same
    // Nexus file is used as the user's own: shown in the row, and left alone
    // by the file overrides, the categories and an update
    QString renamed;
    bool own = false;
    if (e.status == Status::Installed && !e.markedDone && !e.modName.isEmpty() &&
        !m_host.modExists(e.modName) && !(renamed = replacementOf(e, &own)).isEmpty()) {
      claimed.insert(renamed.toLower());
      if (own) {
        log::info("collection {}: '{}' was renamed to '{}'", m_link.slug, e.modName,
                  renamed);
      } else {
        log::info("collection {}: '{}' is gone; '{}' has the same Nexus file and is used",
                  m_link.slug, e.modName, renamed);
        e.keptExisting = true;
        e.reason       = tr("Uses your mod \"%1\"").arg(renamed);
      }
      e.modName = renamed;
    }
    if (e.status == Status::Installed && !e.markedDone && !e.modName.isEmpty() &&
        !m_host.modExists(e.modName)) {
      log::info("collection {}: '{}' was installed before but is gone; the next "
                "start asks whether to install it again",
                m_link.slug, e.modName);
      e.deletedByUser = true;
      e.status = !e.archive.isEmpty() && QFile::exists(e.archive) ? Status::Downloaded
                                                                  : Status::Pending;
      e.reason.clear();
      e.notes.clear();
      e.presetResult.clear();
      e.keptExisting = false;
      e.fingerprint.clear();
    }
  }
}

void CollectionSession::refreshEntryCategories()
{
  // A collection can download from compatible games. Category IDs and aliases
  // only belong to the catalogue of the instance's actual Nexus page.
  const QVariant setting =
      store().instanceValue(QStringLiteral("Settings/category_mappings"), {});
  const auto* game = m_host.managedGame();
  const bool enabled = game && (!setting.isValid() || setting.toBool());
  QString inheritedDomain;
  if (enabled && game->gameNexusName().isEmpty()) {
    const auto sources = game->primarySources() + game->validShortNames();
    if (!sources.isEmpty()) {
      if (const auto* primary = m_host.game(sources.front())) {
        inheritedDomain = primary->gameNexusName();
      }
    }
  }
  for (Entry& e : m_entries) {
    e.categoryId = 0;
    e.category.clear();
    const auto& mod = modOf(e);
    if (!enabled || mod.type != SourceType::Nexus) {
      continue;
    }
    const auto domain = domainOf(e).trimmed();
    if (domain.isEmpty() || (!NexusCategoryGame::matches(game, domain) &&
                             !sameName(domain, inheritedDomain))) {
      continue;
    }
    const auto it = m_files.find(mod.fileId);
    if (it != m_files.end() && it->second.modId == mod.modId) {
      e.categoryId = it->second.categoryId;
      e.category   = it->second.category;
    }
  }
}

void CollectionSession::buildEntries()
{
  m_entries.clear();
  for (int index : m_manifest.installOrder()) {
    Entry e;
    e.mod             = index;
    const auto& mod   = m_manifest.mods[index];
    e.selected        = true;
    e.fileVersion     = mod.version;
    e.size            = mod.fileSize;
    // a file of another game on Nexus: this instance takes no links for it
    e.byHand = mod.type == SourceType::Nexus && !gameMatches(domainOf(e));
    if (mod.type == SourceType::Nexus) {
      auto it = m_files.find(mod.fileId);
      if (it != m_files.end()) {
        if (!it->second.uri.contains('/')) {
          e.fileName = it->second.uri;
        }
        if (it->second.size > 0) {
          e.size = it->second.size;
        }
        if (e.fileVersion.isEmpty()) {
          e.fileVersion = it->second.version;
        }
      }
    }
    m_entries.push_back(e);
  }
  refreshEntryCategories();

  // what was done before
  const QJsonArray saved = m_saved.value("entries").toArray();
  QHash<int, int> rowOfMod;
  rowOfMod.reserve(static_cast<qsizetype>(m_entries.size()));
  for (int row = static_cast<int>(m_entries.size()) - 1; row >= 0; --row) {
    rowOfMod.insert(m_entries[row].mod, row);  // the first row of a mod wins
  }
  // MO2 Revamped: the folders the state file names, so a mod found under a new
  // name is never one another entry installed
  QSet<QString> claimed;
  for (const auto& v : saved) {
    const QString name = v.toObject().value("modName").toString().toLower();
    if (!name.isEmpty()) {
      claimed.insert(name);
    }
  }
  std::vector<int> restored;
  for (const auto& v : saved) {
    const QJsonObject o = v.toObject();
    const int mod       = o.value("mod").toInt(-1);
    const auto found    = rowOfMod.constFind(mod);
    if (found != rowOfMod.constEnd()) {
      Entry& e = m_entries[found.value()];
      if (m_manifest.mods[mod].fileId != o.value("fileId").toInt()) {
        continue;
      }
      e.status       = statusFromString(o.value("status").toString());
      e.reason       = o.value("reason").toString();
      e.archive      = o.value("archive").toString();
      e.modName      = o.value("modName").toString();
      e.selected     = o.value("selected").toBool(true) || !m_manifest.mods[mod].optional;
      e.presetResult = o.value("preset").toString();
      e.keptExisting = o.value("kept").toBool();
      e.markedDone   = o.value("markedDone").toBool();
      e.fingerprint  = o.value("fingerprint").toString();
      e.leftOut      = e.status == Status::Skipped && o.value("leftOut").toBool();
      e.deletedByUser = (e.status == Status::Pending || e.status == Status::Downloaded) &&
                        o.value("deleted").toBool();
      for (const auto& n : o.value("notes").toArray()) {
        e.notes.append(n.toString());
      }
      restored.push_back(found.value());
    }
  }
  followInstalled(restored, std::move(claimed));
  for (int row : restored) {
    Entry& e = m_entries[row];
    if (e.status == Status::Downloaded && !QFile::exists(e.archive)) {
      e.status = Status::Pending;
      e.archive.clear();
    }
  }

  m_rowByFileId.clear();
  for (int row = 0; row < static_cast<int>(m_entries.size()); ++row) {
    const int fileId = m_manifest.mods[m_entries[row].mod].fileId;
    if (fileId > 0 && !m_rowByFileId.contains(fileId)) {
      m_rowByFileId.insert(fileId, row);
    }
  }

  QSet<QString> taken;
  taken.reserve(static_cast<qsizetype>(m_entries.size()));
  for (int row = 0; row < static_cast<int>(m_entries.size()); ++row) {
    if (m_entries[row].modName.isEmpty()) {
      m_entries[row].modName = uniqueModName(row, taken);
    }
    taken.insert(m_entries[row].modName.toCaseFolded());
  }

  if (m_profileName.isEmpty()) {
    m_profileName = displayName();
    if (!makeFolderName(m_profileName)) {
      m_profileName = tr("Collection");
    }
  }
  if (m_instanceName.isEmpty()) {
    m_instanceName = displayName();
    if (!makeFolderName(m_instanceName)) {
      m_instanceName = tr("Collection");
    }
  }
  if (m_separatorName.isEmpty()) {
    m_separatorName = displayName();
    if (!makeFolderName(m_separatorName)) {
      m_separatorName = tr("Collection");
    }
  }

  m_loadingText.clear();
  // a new revision of a collection installed before: what changed
  if (m_saved.isEmpty() && m_updateFrom > 0) {
    prepareUpdate();
  }

  setStage(m_saved.value("finished").toBool() ? Stage::Done
           : m_started                        ? Stage::Paused
                                              : Stage::Ready);
  scanDownloads();

  // the state file read is no longer needed, only that there was one
  if (!m_saved.isEmpty()) {
    m_saved = QJsonObject{{QStringLiteral("loaded"), true}};
  }

  // opened by the restart into the instance made for it
  if (m_autoStart) {
    m_autoStart     = false;
    m_preflightDone = true;
    if (m_stage == Stage::Ready || m_stage == Stage::Paused) {
      QTimer::singleShot(0, this, &CollectionSession::start);
    }
  }
}

// ---------------------------------------------------------------------------
// the state file

void CollectionSession::loadState()
{
  const QString path = statePath(m_link.slug, m_revision);
  if (path.isEmpty()) {
    return;  // cov-exclude: load() has checked the slug, and the revision is known by now
  }
  QFile f(path);
  if (!f.open(QIODevice::ReadOnly)) {
    return;
  }
  const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
  if (o.isEmpty()) {
    return;
  }
  m_saved         = o;
  m_started       = o.value("started").toBool();
  // older state files had only "new profile" or not
  m_target = targetFromString(o.value("target").toString())
                 .value_or(o.value("newProfile").toBool(true) ? Target::NewProfile
                                                              : Target::CurrentProfile);
  if (m_target == Target::NewInstance && !canMakeInstance()) {
    m_target = Target::NewProfile;
  }
  m_instanceName  = o.value("instance").toString();
  m_profileName   = o.value("profile").toString();
  m_profileMade   = o.value("profileMade").toBool();
  m_separatorName = o.value("separator").toString();
  m_autoOpen      = o.value("autoOpen").toBool(true);
  m_autoDownload  = o.value("autoDownload").toBool(m_autoDownload);
  m_placeFixed    = o.value("placeFixed").toBool();
  m_profileCreatedHere = o.value("profileCreatedHere").toBool();
  m_toRemove.clear();
  for (const auto& v : o.value("toRemove").toArray()) {
    m_toRemove.append(v.toString());
  }
  m_categorySeparators =
      o.value("categorySeparators").toBool(m_categorySeparators);
  m_categorySeparatorNames = o.value("categorySeparatorNames").toObject();
  // a blanket "replace" from an older state file isn't taken: the folders are
  // asked about again
  m_approved = o.value("approvedReplacements").toObject();
}

void CollectionSession::saveState() const
{
  // written soon, once for many changes; at once on pause, at the end and
  // when the window closes (flushState())
  m_stateDirty = true;
  if (!m_saveTimer.isActive()) {
    m_saveTimer.start();
  }
}

void CollectionSession::flushState() const
{
  m_saveTimer.stop();
  if (!m_stateDirty) {
    return;
  }
  m_stateDirty = false;
  writeState();
}

void CollectionSession::writeState() const
{
  // nothing to keep before the collection was read and started
  if (!m_haveManifest || (!m_started && m_saved.isEmpty())) {
    return;
  }

  const QString path = statePath(m_link.slug, m_revision);
  if (path.isEmpty()) {
    return;  // cov-exclude: load() has checked the slug, and the revision is known by now
  }
  QDir().mkpath(QFileInfo(path).absolutePath());
  QSaveFile f(path);
  if (f.open(QIODevice::WriteOnly)) {
    f.write(QJsonDocument(stateObject()).toJson(QJsonDocument::Compact));
    if (!f.commit()) {
      log::warn("collection state couldn't be saved to {}", path);
    }
  }
}

QJsonObject CollectionSession::stateObject() const
{
  QJsonObject o;
  o.insert("slug", m_link.slug);
  o.insert("revision", m_revision);
  o.insert("game", m_domain);
  o.insert("name", displayName());
  o.insert("author", author());
  o.insert("archive", m_archivePath);
  o.insert("started", m_started);
  o.insert("finished", m_stage == Stage::Done);
  o.insert("target", targetToString(m_target));
  o.insert("instance", m_instanceName);
  o.insert("profile", m_profileName);
  o.insert("profileMade", m_profileMade);
  o.insert("separator", m_separatorName);
  o.insert("autoOpen", m_autoOpen);
  o.insert("autoDownload", m_autoDownload);
  o.insert("placeFixed", m_placeFixed);
  o.insert("profileCreatedHere", m_profileCreatedHere);
  o.insert("toRemove", QJsonArray::fromStringList(m_toRemove));
  o.insert("categorySeparators", m_categorySeparators);
  o.insert("categorySeparatorNames", m_categorySeparatorNames);
  o.insert("approvedReplacements", m_approved);

  QJsonArray entries;
  for (const auto& e : m_entries) {
    QJsonObject j;
    j.insert("mod", e.mod);
    j.insert("fileId", m_manifest.mods[e.mod].fileId);
    j.insert("status", statusToString(e.status));
    j.insert("reason", e.reason);
    j.insert("archive", e.archive);
    j.insert("modName", e.modName);
    j.insert("selected", e.selected);
    j.insert("preset", e.presetResult);
    j.insert("kept", e.keptExisting);
    if (e.markedDone) {
      j.insert("markedDone", true);
    }
    j.insert("fingerprint", e.fingerprint);
    // MO2 Revamped: still to be asked about, or left out by the user's answer
    if (e.deletedByUser && (e.status == Status::Pending || e.status == Status::Downloaded)) {
      j.insert("deleted", true);
    }
    if (e.leftOut && e.status == Status::Skipped) {
      j.insert("leftOut", true);
    }
    // what an update knows a mod with no Nexus ids by
    j.insert("name", m_manifest.mods[e.mod].name);
    j.insert("modId", m_manifest.mods[e.mod].modId);
    j.insert("notes", QJsonArray::fromStringList(e.notes));
    entries.append(j);
  }
  o.insert("entries", entries);
  return o;
}

// ---------------------------------------------------------------------------
// downloads

void CollectionSession::setStatus(int row, Status s, const QString& reason)
{
  Entry& e = m_entries[row];
  if (e.status == s && e.reason == reason) {
    return;
  }
  e.status     = s;
  e.reason     = reason;
  e.markedDone = false;
  if (s != Status::Downloading) {
    e.progress     = -1;
    e.queuedByUs   = false;
    e.retryPending = false;
  }
  emit entryChanged(row);
}

void CollectionSession::onDownloadUpdate(int index)
{
  // a running download's progress: only its row; anything else is a scan
  if (index < 0 || index >= m_host.downloadCount()) {
    scheduleScan();
    return;
  }
  const auto d = m_host.download(index);
  if (!d.known || (d.state != DownloadManager::STATE_STARTED &&
                   d.state != DownloadManager::STATE_DOWNLOADING)) {
    scheduleScan();
    return;
  }
  const auto row = m_rowByFileId.constFind(d.fileId);
  if (row == m_rowByFileId.constEnd()) {
    return;  // not one of the collection's
  }
  Entry& e = m_entries[row.value()];
  if (e.status != Status::Downloading || modOf(e).modId != d.modId) {
    scheduleScan();
    return;
  }
  if (e.progress != d.progress) {
    e.progress = d.progress;
    emit entryChanged(row.value());
  }
}

void CollectionSession::scheduleScan()
{
  if (m_haveManifest && !m_entries.empty() && !m_scanTimer.isActive()) {
    m_scanTimer.start();
  }
}

void CollectionSession::scanDownloads()
{
  if (m_entries.empty()) {
    return;
  }

  // a box shown while queuing a download (Already queued, Wrong game) runs
  // the event loop and its timers: the scan in progress finishes first
  if (m_scanning) {
    scheduleScan();
    return;
  }
  m_scanning = true;
  const auto unlock = qScopeGuard([this] {
    m_scanning = false;
  });

  const int total = m_host.downloadCount();
  bool arrived    = false;
  bool changedAny = false;

  // the downloads as they are now, by file id and by name and size, and the
  // links being fetched: once per scan, so a scan is linear in files and downloads
  std::vector<ICollectionHost::DownloadInfo> downloads;
  downloads.reserve(total);
  QHash<int, std::vector<int>> byFileId;
  QHash<QString, std::vector<int>> byNameSize;
  byFileId.reserve(total);
  for (int i = 0; i < total; ++i) {
    downloads.push_back(m_host.download(i));
    const auto& d = downloads.back();
    if (d.known) {
      byFileId[d.fileId].push_back(i);
    }
    byNameSize[QStringLiteral("%1|%2").arg(d.fileName.toCaseFolded()).arg(d.size)]
        .push_back(i);
  }
  QSet<quint64> pendingFiles;
  for (const auto& [modId, fileId] : m_host.pendingDownloads()) {
    pendingFiles.insert((quint64(quint32(modId)) << 32) | quint32(fileId));
  }

  for (int row = 0; row < static_cast<int>(m_entries.size()); ++row) {
    Entry& e        = m_entries[row];
    const auto& mod = modOf(e);
    if (mod.type != SourceType::Nexus || !e.selected ||
        (e.status != Status::Pending && e.status != Status::WaitingForClick &&
         e.status != Status::Downloading)) {
      continue;
    }

    int complete = -1, running = -1, stalled = -1;
    // the candidates, in the downloads' order as a full pass would see them
    std::vector<int> candidates;
    if (mod.fileId > 0) {
      const auto it = byFileId.constFind(mod.fileId);
      if (it != byFileId.constEnd()) {
        candidates = it.value();
      }
    }
    if (!e.fileName.isEmpty() && e.size > 0) {
      const auto it = byNameSize.constFind(
          QStringLiteral("%1|%2").arg(e.fileName.toCaseFolded()).arg(e.size));
      if (it != byNameSize.constEnd()) {
        candidates.insert(candidates.end(), it.value().begin(), it.value().end());
        std::sort(candidates.begin(), candidates.end());
        candidates.erase(std::unique(candidates.begin(), candidates.end()),
                         candidates.end());
      }
    }
    for (int i : candidates) {
      if (complete >= 0) {
        break;
      }
      const auto& d   = downloads[i];
      const bool byId = d.known && mod.fileId > 0 && d.fileId == mod.fileId &&
                        (mod.modId <= 0 || d.modId == mod.modId);
      // Name and size are only a fallback for incomplete metadata. A file
      // positively identified as belonging to another mod cannot substitute.
      const bool different = d.known &&
          ((d.fileId > 0 && mod.fileId > 0 && d.fileId != mod.fileId) ||
           (d.modId > 0 && mod.modId > 0 && d.modId != mod.modId));
      const bool byName = !byId && !different && !e.fileName.isEmpty() && e.size > 0 &&
                          d.fileName.compare(e.fileName, Qt::CaseInsensitive) == 0 &&
                          d.size == e.size;
      if (!byId && !byName) {
        continue;
      }
      const auto state = d.state;
      if (isDownloadComplete(state)) {
        complete = i;
      } else if (byId && (state == DownloadManager::STATE_ERROR ||
                          (state == DownloadManager::STATE_PAUSED &&
                           !d.lastError.isEmpty()))) {
        // stopped by a failure (the download manager pauses one that is out
        // of its own retries), not by the user
        stalled = i;
      } else if (byId && isDownloadRunning(state)) {
        running = i;
      }
    }

    const bool pending = pendingFiles.contains(
        (quint64(quint32(mod.modId)) << 32) | quint32(mod.fileId));

    const Status before = e.status;
    if (stalled < 0) {
      e.errorSeen.invalidate();
    }
    if (complete >= 0) {
      e.archive = downloads[complete].path;
      setStatus(row, Status::Downloaded);
    } else if (running >= 0 || pending) {
      e.awaitingClick = false;
      e.retryAt.invalidate();
      const int progress = running >= 0 ? downloads[running].progress : -1;
      const bool queued  = e.queuedByUs;
      setStatus(row, Status::Downloading);
      e.queuedByUs = queued;
      if (e.progress != progress) {
        e.progress = progress;
        emit entryChanged(row);
      }
    } else if (stalled >= 0 && (e.status == Status::Downloading ||
                                e.status == Status::WaitingForClick)) {
      handleStalled(row, stalled);
    } else if (e.status == Status::Downloading) {
      if (e.queuedByUs && e.queuedAt.isValid() && e.queuedAt.elapsed() < scaled(QueueTimeoutMs)) {
        // queued, not in the list yet
      } else if (e.queuedByUs) {
        setStatus(row, Status::Failed, tr("The download didn't start."));
      } else {
        // removed from the downloads
        setStatus(row, Status::Pending);
      }
    }

    if (e.status != before) {
      changedAny = true;
      if (before == Status::WaitingForClick &&
          (e.status == Status::Downloading || e.status == Status::Downloaded)) {
        arrived = true;
      }
    }
  }

  if (changedAny) {
    saveState();
    emit changed();
  }

  if (m_stage != Stage::Running) {
    return;
  }

  // the 5 s check runs while files download, wait for a click or wait to be
  // installed; download signals start a scan otherwise
  bool watching = false;
  for (const auto& e : m_entries) {
    if (e.status == Status::Downloading || e.status == Status::WaitingForClick ||
        e.status == Status::Downloaded) {
      watching = true;
      break;
    }
  }
  if (watching && !m_watchdog.isActive()) {
    m_watchdog.start();
  } else if (!watching && m_watchdog.isActive()) {
    m_watchdog.stop();
  }

  // the next page opens once the last one's file came
  if (arrived && !downloadsAutomatically() && m_autoOpen) {
    bool waiting = false;
    for (const auto& e : m_entries) {
      waiting = waiting || e.status == Status::WaitingForClick;
    }
    if (!waiting) {
      openNext();
    }
  }

  pumpDownloads();
  pumpInstall();
}

void CollectionSession::pumpDownloads()
{
  // only a Premium account queues: one not known yet waits for the sign-in
  if (m_stage != Stage::Running || !isPremium() || !m_autoDownload || m_pumping) {
    return;
  }
  m_pumping         = true;
  const auto unlock = qScopeGuard([this] {
    m_pumping = false;
  });

  int active = count(Status::Downloading);
  // Queuing can open a dialog and run a nested event loop. Respect a
  // pause or a switch to manual downloads before queuing the next file.
  for (int row = 0; row < static_cast<int>(m_entries.size()) && active < PremiumParallel &&
                    m_stage == Stage::Running && m_autoDownload; ++row) {
    Entry& e        = m_entries[row];
    const auto& mod = modOf(e);
    if (!e.selected || e.byHand || mod.type != SourceType::Nexus ||
        e.status != Status::Pending || mod.modId <= 0 || mod.fileId <= 0) {
      continue;
    }
    // only links this instance takes: another game's file is installed by hand
    if (!gameMatches(domainOf(e))) {
      e.byHand = true;
      emit entryChanged(row);
      continue;
    }
    setStatus(row, Status::Downloading);
    e.queuedByUs = true;
    e.queuedAt.start();
    ++active;
    m_host.queueNxmDownload(QStringLiteral("nxm://%1/mods/%2/files/%3")
                                .arg(domainOf(e))
                                .arg(mod.modId)
                                .arg(mod.fileId));
  }
}

void CollectionSession::handleStalled(int row, int download)
{
  // nothing is retried while the collection is paused or finishing
  if (m_stage != Stage::Running) {
    return;
  }
  Entry& e          = m_entries[row];
  const auto info   = m_host.download(download);
  const QString why = info.lastError;

  // a free account's file waits for the user's new click: the stopped
  // download stays as it is until that click resumes it
  if (e.awaitingClick) {
    return;
  }

  // a download in the error state is still in the download manager's own
  // retries (2, 10 and 30 seconds): they come first
  if (info.state == DownloadManager::STATE_ERROR) {
    if (!e.errorSeen.isValid()) {
      e.errorSeen.start();
    }
    if (e.errorSeen.elapsed() < scaled(50000)) {
      return;
    }
  }

  // one retry at a time per file; a retry just sent gets a moment to fetch
  // its new link before the stop counts again
  if (e.retryPending || (e.retryAt.isValid() && e.retryAt.elapsed() < scaled(15000))) {
    return;
  }
  if (e.retries >= MaxRetries) {
    setStatus(row, Status::Failed,
              why.isEmpty() ? tr("The download failed after %1 tries.").arg(MaxRetries)
                            : tr("The download failed after %1 tries: %2")
                                  .arg(MaxRetries)
                                  .arg(why));
    return;
  }

  // the stop counts here, once per stop, and the retry follows after 5, 20
  // and 60 seconds
  static const int delays[MaxRetries] = {5, 20, 60};
  const int delay = delays[e.retries];
  ++e.retries;
  e.retryPending = true;
  const auto request = ++e.retryRequest;
  setStatus(row, Status::Downloading,
            tr("The download stopped; trying again (%1 of %2).")
                .arg(e.retries)
                .arg(MaxRetries));
  QPointer<CollectionSession> self(this);
  const int fileId = modOf(e).fileId;
  QTimer::singleShot(static_cast<int>(scaled(delay * 1000)), this, [self, row, fileId, request] {
    if (self) {
      self->retryDownload(row, fileId, request);
    }
  });
}

int CollectionSession::stalledDownload(const Entry& e) const
{
  // the file's download, when it is stopped by a failure and nothing is
  // already fetching a link for it
  const auto& mod = modOf(e);
  for (const auto& [modId, fileId] : m_host.pendingDownloads()) {
    if (modId == mod.modId && fileId == mod.fileId) {
      return -1;
    }
  }
  for (int i = 0; i < m_host.downloadCount(); ++i) {
    const auto d = m_host.download(i);
    if (!d.known || d.fileId != mod.fileId || (mod.modId > 0 && d.modId != mod.modId)) {
      continue;
    }
    if (d.state == DownloadManager::STATE_ERROR ||
        (d.state == DownloadManager::STATE_PAUSED && !d.lastError.isEmpty())) {
      return i;
    }
  }
  return -1;
}

void CollectionSession::retryDownload(int row, int fileId, quint64 request)
{
  if (row < 0 || row >= static_cast<int>(m_entries.size())) {
    return;  // cov-exclude: the entries are made once, and the timer is for one of them
  }
  Entry& e        = m_entries[row];
  const auto& mod = modOf(e);
  // A skipped row can have been retried manually during the delay. Its
  // old timer must never consume the new attempt or decrement a reset count.
  if (!e.retryPending || e.retryRequest != request || mod.fileId != fileId) {
    return;
  }
  e.retryPending = false;
  if (m_stage != Stage::Running) {
    // paused meanwhile: the stop is looked at again on Continue
    --e.retries;
    return;
  }
  if (e.status != Status::Downloading && e.status != Status::WaitingForClick) {
    return;  // it came, or the user did something else meanwhile
  }
  // only a download still stopped: one that resumed or is being fetched
  // would get a box about it already running
  if (stalledDownload(e) < 0) {
    return;
  }
  e.retryAt.start();
  e.errorSeen.invalidate();

  if (isPremium() && m_autoDownload && !e.byHand && gameMatches(domainOf(e))) {
    // a fresh link from Nexus; the download manager resumes the stopped file
    // with it (one request for the file, within the API limits)
    log::debug("collection {}: retrying the download of file {}", m_link.slug, fileId);
    m_host.queueNxmDownload(QStringLiteral("nxm://%1/mods/%2/files/%3")
                                .arg(domainOf(e))
                                .arg(mod.modId)
                                .arg(mod.fileId));
  } else {
    // a free account's link comes only from a click on the page
    e.awaitingClick = true;
    setStatus(row, Status::WaitingForClick,
              tr("Click the file on Nexus again: its download stopped."));
    openPage(row);
  }
  saveState();
  emit changed();
}

void CollectionSession::retryFailed()
{
  int count = 0;
  for (int row = 0; row < static_cast<int>(m_entries.size()); ++row) {
    Entry& e = m_entries[row];
    if (e.status == Status::Failed && e.selected) {
      e.retries = 0;
      e.retryAt.invalidate();
      e.errorSeen.invalidate();
      retry(row);
      ++count;
    }
  }
  if (count > 0 && m_stage != Stage::Running) {
    start();
  }
}

bool CollectionSession::openNext()
{
  for (int pass = 0; pass < 2; ++pass) {
    // a page not opened yet, then one opened before that has no file yet
    const Status wanted = pass == 0 ? Status::Pending : Status::WaitingForClick;
    for (int row = 0; row < static_cast<int>(m_entries.size()); ++row) {
      const Entry& e = m_entries[row];
      if (e.selected && !e.byHand && modOf(e).type == SourceType::Nexus &&
          e.status == wanted) {
        openPage(row);
        return true;
      }
    }
  }
  return false;
}

void CollectionSession::openPage(int row)
{
  if (row < 0 || row >= static_cast<int>(m_entries.size())) {
    return;
  }
  const Entry& e  = m_entries[row];
  const auto& mod = modOf(e);
  if (mod.type == SourceType::Nexus) {
    if (mod.modId <= 0 || mod.fileId <= 0) {
      return;
    }
    m_host.openUrl(QUrl(nexusPage(e)));
    // a free account's click on the page brings the file; Premium queues it
    if (e.status == Status::Pending && !e.byHand && !downloadsAutomatically()) {
      setStatus(row, Status::WaitingForClick);
      saveState();
      emit changed();
    }
  } else if (!mod.url.isEmpty()) {
    const QUrl url(mod.url);
    if (url.scheme() == "https" || url.scheme() == "http") {
      m_host.openUrl(url);
    }
  }
}

void CollectionSession::chooseFile(int row, const QString& path)
{
  if (row < 0 || row >= static_cast<int>(m_entries.size()) || path.isEmpty()) {
    return;
  }
  m_entries[row].archive = path;
  retry(row);
}

void CollectionSession::markDone(int row)
{
  if (row < 0 || row >= static_cast<int>(m_entries.size())) {
    return;
  }
  m_entries[row].selected = true;
  setStatus(row, Status::Installed, tr("Marked as done"));
  m_entries[row].markedDone = true;
  saveState();
  emit changed();
  scheduleScan();
}

void CollectionSession::retry(int row)
{
  if (row < 0 || row >= static_cast<int>(m_entries.size())) {
    return;
  }
  Entry& e = m_entries[row];
  e.selected      = true;
  // the user asks for it: no question about it at the next start
  e.leftOut       = false;
  e.deletedByUser = false;
  e.retries       = 0;
  e.retryPending  = false;
  e.awaitingClick = false;
  e.retryAt.invalidate();
  e.errorSeen.invalidate();
  if (!e.archive.isEmpty() && !QFileInfo(e.archive).isFile()) {
    e.archive.clear();
  }
  setStatus(row, e.archive.isEmpty() ? Status::Pending : Status::Downloaded);
  if (m_stage == Stage::Done) {
    setStage(Stage::Paused);
  }
  saveState();
  emit changed();
  scheduleScan();
}

void CollectionSession::skip(int row)
{
  if (row < 0 || row >= static_cast<int>(m_entries.size())) {
    return;
  }
  setStatus(row, Status::Skipped, tr("Skipped"));
  saveState();
  emit changed();
  scheduleScan();
}

// ---------------------------------------------------------------------------
// installing

void CollectionSession::pause()
{
  if (m_stage == Stage::Running) {
    setStage(Stage::Paused);
    saveState();
    flushState();
    // MO2 Revamped: a mod of several GB kept unpacking for minutes after Pause, and
    // the window couldn't close until it ended. It's cut, and installed again from
    // its download on Continue
    if (m_unpacking) {
      m_unpackStopped = true;
      m_unpackCut     = m_host.cancelInstall() || m_unpackCut;
    }
  }
}

bool CollectionSession::prepareProfile()
{
  const QString current = m_host.currentProfileName();

  if (m_target == Target::CurrentProfile) {
    if (!m_profileMade) {
      m_profileName = current;
      m_profileMade = true;
    }
  } else if (!m_profileMade) {
    QString name = m_profileName.trimmed();
    if (!fixDirectoryName(name) || name.isEmpty()) {
      m_host.warn(tr("Profile"),
                  tr("\"%1\" can't be used as a profile name.").arg(m_profileName));
      return false;
    }

    QDir profiles(store().profilesPath());
    if (profiles.exists(name)) {
      if (!m_host.confirm(tr("Profile"),
                          tr("A profile named \"%1\" already exists. Install the "
                             "collection into it?")
                              .arg(name))) {
        return false;
      }
      // the folder's own name, as Windows ignores case
      for (const QString& folder : profiles.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        if (folder.compare(name, Qt::CaseInsensitive) == 0) {
          name = folder;
          break;
        }
      }
    } else {
      QString problem;
      if (!m_host.createProfile(name, &problem)) {
        m_host.warn(tr("Profile"), tr("The profile couldn't be created: %1").arg(problem));
        return false;
      }
      m_profileCreatedHere = true;
    }
    m_profileName = name;
    m_profileMade = true;
    saveState();
  }

  if (m_host.currentProfileName().isEmpty() ||
      m_host.currentProfileName().compare(m_profileName, Qt::CaseInsensitive) != 0) {
    // a profile made for this collection is switched to; any other only when asked
    if (m_started && !m_host.confirm(tr("Profile"),
                                     tr("This collection is being installed into the "
                                        "profile \"%1\". Switch to it?")
                                         .arg(m_profileName))) {
      return false;
    }
    if (!m_switchProfile || !m_switchProfile(m_profileName)) {
      m_host.warn(tr("Profile"),
                  tr("The profile \"%1\" couldn't be selected.").arg(m_profileName));
      return false;
    }
  }
  return true;
}

QString CollectionSession::folderFingerprint(const QString& modName) const
{
  // what tells this folder from another one put under the same name later:
  // when it was made, and what its meta.ini says it is
  const QDir mods(store().modsPath());
  const QFileInfo fi(mods.filePath(modName));
  if (!fi.isDir()) {
    return {};
  }
  QSettings meta(QDir(fi.absoluteFilePath()).filePath("meta.ini"), QSettings::IniFormat);
  return QStringLiteral("%1|%2|%3|%4")
      .arg(fi.birthTime().toMSecsSinceEpoch())
      .arg(meta.value("modid").toString())
      .arg(meta.value("version").toString())
      .arg(meta.value("installationFile").toString());
}

bool CollectionSession::sameFolder(const QString& before, const QString& now)
{
  if (before.isEmpty() || now.isEmpty()) {
    return false;
  }
  // an install can write "1.2" where MO2 writes "1.2.0.0" when it saves the mod
  const auto plain = [](const QString& fingerprint) {
    QStringList parts = fingerprint.split('|');
    if (parts.size() > 2) {
      parts[2] = VersionInfo(parts[2]).canonicalString();
    }
    return parts;
  };
  return before == now || plain(before) == plain(now);
}

void CollectionSession::setInstalledVersion(const QString& modName, const QString& path,
                                            const QString& version)
{
  m_host.setModVersion(modName, version);
  // MO2 writes it to the disk later: without it there now, the fingerprint taken
  // next would stop matching the folder
  QSettings meta(QDir(path).filePath("meta.ini"), QSettings::IniFormat);
  meta.setValue("version", VersionInfo(version).canonicalString());
}

QStringList CollectionSession::approvedFor(const QString& modName) const
{
  // only a folder that is still the one the user said yes to
  const QString key = modName.toLower();
  const auto it     = m_approved.constFind(key);
  if (key.isEmpty() || it == m_approved.constEnd()) {
    return {};
  }
  const QString now = folderFingerprint(key);
  if (now.isEmpty() || now != it.value().toString()) {
    return {};
  }
  return {key};
}

bool CollectionSession::askAboutExisting()
{
  const QDir mods(store().modsPath());
  std::vector<int> rows;
  QStringList names;
  for (int row = 0; row < static_cast<int>(m_entries.size()); ++row) {
    const Entry& e = m_entries[row];
    if (!e.selected || isFinished(e) || !mods.exists(e.modName)) {
      continue;
    }
    // approved before, and still the same folder
    const QString key = e.modName.toLower();
    if (m_approved.contains(key) &&
        m_approved.value(key).toString() == folderFingerprint(e.modName)) {
      continue;
    }
    rows.push_back(row);
    names.append(e.modName);
  }
  if (rows.empty()) {
    return true;
  }

  const auto choice = m_host.askExisting(names, static_cast<int>(rows.size()));
  if (choice == ICollectionHost::ExistingChoice::Replace) {
    // these folders exactly, as they are now
    for (int row : rows) {
      const QString& name = m_entries[row].modName;
      m_approved.insert(name.toLower(), folderFingerprint(name));
    }
  } else if (choice == ICollectionHost::ExistingChoice::Keep) {
    for (int row : rows) {
      m_entries[row].keptExisting = true;
      setStatus(row, Status::Installed, tr("Kept the installed mod"));
      m_host.setModActive(m_entries[row].modName, true);
    }
  } else {
    return false;
  }
  saveState();
  return true;
}

bool CollectionSession::askAboutDeleted()
{
  std::vector<int> rows;
  QStringList names;
  for (int row = 0; row < static_cast<int>(m_entries.size()); ++row) {
    const Entry& e = m_entries[row];
    if (e.deletedByUser && e.selected &&
        (e.status == Status::Pending || e.status == Status::Downloaded)) {
      rows.push_back(row);
      names.append(e.modName);
    }
  }
  if (rows.empty()) {
    return true;
  }

  const auto choice = m_host.askDeleted(names, static_cast<int>(rows.size()));
  if (choice == ICollectionHost::DeletedChoice::Cancel) {
    return false;
  }
  for (int row : rows) {
    Entry& e        = m_entries[row];
    e.deletedByUser = false;
    if (choice == ICollectionHost::DeletedChoice::LeaveOut) {
      e.leftOut = true;
      setStatus(row, Status::Skipped, tr("Left out: you deleted it"));
      log::info("collection {}: '{}' is left out, as the user deleted it", m_link.slug,
                e.modName);
    }
  }
  saveState();
  return true;
}

void CollectionSession::startInNewInstance()
{
  const QString problem = instanceNameProblem(m_instanceName);
  if (!problem.isEmpty()) {
    m_host.warn(tr("New instance"), problem);
    return;
  }
  const QString name = m_instanceName.trimmed();

  ICollectionHost::NewInstance ci;
  QStringList lines;
  switch (m_host.createInstance(name, ci, lines)) {
  case ICollectionHost::InstanceResult::NoGame:
    m_host.warn(tr("New instance"),
                tr("The instance couldn't be created: no game plugin."));
    return;
  case ICollectionHost::InstanceResult::Failed:
    m_host.warn(tr("New instance"),
                tr("The instance couldn't be created.") + "\n\n" + lines.join('\n'));
    return;
  case ICollectionHost::InstanceResult::Created:
    break;
  }
  log::info("collection {}: instance '{}' created", m_link.slug, name);

  // MO2 Revamped: what this instance already settled isn't asked again there,
  // in the middle of the collection: its theme, its categories (the Nexus
  // ones, imported once) and the first-steps offer
  {
    const QDir from = m_host.instanceDir();
    const QDir to(ci.dataPath);
    bool categories = true;
    for (const QString& f : {QStringLiteral("categories.dat"),
                             QStringLiteral("nexuscatmap.dat")}) {
      if (from.exists(f) && !to.exists(f)) {
        categories = QFile::copy(from.filePath(f), to.filePath(f)) && categories;
      } else if (!from.exists(f)) {
        categories = false;
      }
    }
    QSettings ini(ci.iniPath, QSettings::IniFormat);
    if (m_host.themeChoiceCompleted()) {
      if (const auto style = m_host.styleName()) {
        ini.setValue("Settings/style", *style);
      }
      ini.setValue("Settings/revamped_theme_choice_prompt_completed", true);
    }
    if (categories) {
      // with the version a first start writes, so no upgrade step of an older
      // MO2's runs on it
      // top-level keys, which QSettings keeps in [General] (a "General/" group
      // would be its own [%General])
      ini.setValue("first_start", false);
      ini.setValue("version", m_host.version());
    }
    ini.setValue("Settings/revamped_first_steps_offered", true);
    ini.sync();
  }

  // the collection's state in the new instance, as chosen here (its mods into
  // the instance's own profile), and the note that opens it at its start
  QJsonObject state = stateObject();
  state.insert("started", false);
  state.insert("finished", false);
  state.insert("target", targetToString(Target::CurrentProfile));
  state.insert("profile", QString());
  state.insert("profileMade", false);
  // the place is the new instance's own profile
  state.insert("placeFixed", true);
  // its Default profile is made by the new instance, for the collection
  state.insert("profileCreatedHere", true);
  state.insert("instance", QString());
  state.insert("approvedReplacements", QJsonObject());
  state.insert("archive", QString());
  QJsonArray entries;
  for (const auto& v : state.value("entries").toArray()) {
    QJsonObject e = v.toObject();
    // its downloads folder is its own: everything starts again from Nexus
    const QString status = e.value("status").toString();
    e.insert("status", status == "skipped" ? status : QStringLiteral("pending"));
    e.insert("archive", QString());
    e.insert("reason", status == "skipped" ? e.value("reason") : QJsonValue(QString()));
    e.insert("kept", false);
    e.insert("preset", QString());
    entries.append(e);
  }
  state.insert("entries", entries);

  // the collection's archive, so it isn't fetched again there (small; the
  // mods' files are downloaded in the new instance)
  if (!m_archivePath.isEmpty() && QFile::exists(m_archivePath)) {
    const QDir archives(QDir(ci.dataPath).filePath(
        QString::fromStdWString(AppConfig::downloadPath()) + "/collections"));
    archives.mkpath(".");
    // a copy of up to GBs: on a worker, the window keeps painting
    bool copied          = false;
    const QString source = m_archivePath;
    const QString target = archives.filePath(QFileInfo(m_archivePath).fileName());
    runOnWorker(m_waiting, [&copied, source, target] {
      copied = QFile::copy(source, target);
    });
    if (!copied) {
      log::warn("collection {}: the archive couldn't be copied to the new instance",
                m_link.slug);
    }
  }

  const QDir target(QDir(ci.dataPath).filePath("collections"));
  target.mkpath(".");
  const QString link = QStringLiteral("nxm://%1/collections/%2/revisions/%3")
                           .arg(m_domain, m_link.slug)
                           .arg(m_revision);
  QJsonObject pending;
  pending.insert("link", link);
  QSaveFile stateFile(target.filePath(QStringLiteral("%1-%2.json")
                                          .arg(m_link.slug)
                                          .arg(m_revision)));
  QSaveFile pendingFile(target.filePath("pending.json"));
  bool written = stateFile.open(QIODevice::WriteOnly) &&
                 stateFile.write(QJsonDocument(state).toJson()) > 0 &&
                 stateFile.commit();
  written = written && pendingFile.open(QIODevice::WriteOnly) &&
            pendingFile.write(QJsonDocument(pending).toJson()) > 0 &&
            pendingFile.commit();
  if (!written) {
    log::warn("collection {}: the note for the new instance couldn't be written",
              m_link.slug);
  }

  // switched to as the instance manager does: Mod Organizer restarts in it
  const QString text =
      written ? tr("The instance \"%1\" was created. Mod Organizer now restarts in it, "
                   "and the collection goes on there.")
                    .arg(name)
              : tr("The instance \"%1\" was created. Mod Organizer now restarts in it; "
                   "open the collection there again.")
                    .arg(name);
  if (!m_host.confirmRestart(tr("New instance"), text)) {
    m_host.inform(tr("New instance"),
                  tr("The collection goes on when you open the instance "
                     "\"%1\" from Manage instances.")
                      .arg(name));
    return;
  }
  if (!m_host.restartInto(ci)) {
    m_host.inform(tr("New instance"),
                  tr("Mod Organizer can't close right now. The collection "
                     "goes on when you open the instance \"%1\".")
                      .arg(name));
  }
}

bool CollectionSession::confirmSpace()
{
  // what is left: archives still to download, and every mod still to install
  // (unpacked, a mod takes about a third more than its archive)
  qint64 toDownload = 0, toInstall = 0;
  for (const auto& e : m_entries) {
    if (!e.selected || e.byHand || e.status == Status::Installed ||
        e.status == Status::Skipped || e.size <= 0) {
      continue;
    }
    if (e.archive.isEmpty() || !QFileInfo::exists(e.archive)) {
      toDownload += e.size;
    }
    toInstall += e.size + e.size / 3;
  }
  if (toDownload + toInstall == 0) {
    return true;
  }

  // per drive: the downloads and the mods may be on different ones; a new
  // instance goes where the instances are
  const QString downloads = store().downloadsPath();
  const QString mods =
      m_target == Target::NewInstance && !m_profileMade ? m_host.globalInstancesRootPath()
                                                        : store().modsPath();
  struct Need
  {
    QString root;
    qint64 free  = -1;
    qint64 bytes = 0;
  };
  QList<Need> needs;
  const auto add = [&needs](const QString& path, qint64 bytes) {
    QString existing = path;
    while (!existing.isEmpty() && !QFileInfo::exists(existing)) {
      const QString up = QFileInfo(existing).absolutePath();
      if (up == existing) {
        break;
      }
      existing = up;
    }
    const QStorageInfo info(existing);
    if (!info.isValid()) {
      return;
    }
    for (auto& n : needs) {
      if (n.root == info.rootPath()) {
        n.bytes += bytes;
        return;
      }
    }
    needs.append({info.rootPath(), info.bytesAvailable(), bytes});
  };
  add(downloads, toDownload);
  add(mods, toInstall);

  // a little room for the game, Windows and the logs
  constexpr qint64 margin = 2LL * 1024 * 1024 * 1024;
  QStringList shortOn;
  for (const auto& n : needs) {
    if (n.free >= 0 && n.bytes + margin > n.free) {
      shortOn.append(tr("%1: needs about %2, has %3 free")
                         .arg(QDir::toNativeSeparators(n.root),
                              MOBase::localizedByteSize(n.bytes),
                              MOBase::localizedByteSize(n.free)));
    }
  }
  if (shortOn.isEmpty()) {
    return true;
  }

  log::warn("collection {}: not enough space? {}", m_link.slug, shortOn.join("; "));
  return m_host.confirmLowSpace(shortOn);
}

namespace
{

// the store a game folder comes from when it isn't Steam, empty for Steam or
// when it can't be told
QString storeEdition(const QDir& dir)
{
  if (dir.exists(QStringLiteral("Galaxy64.dll")) || dir.exists(QStringLiteral("Galaxy.dll")) ||
      !dir.entryList({QStringLiteral("goggame-*.info")}, QDir::Files).isEmpty()) {
    return QStringLiteral("GOG");
  }
  if (dir.exists(QStringLiteral("EOSSDK-Win64-Shipping.dll")) ||
      dir.exists(QStringLiteral("EOSSDK-Win32-Shipping.dll")) ||
      dir.exists(QStringLiteral(".egstore"))) {
    return QStringLiteral("Epic Games Store");
  }
  if (dir.exists(QStringLiteral("appxmanifest.xml")) ||
      dir.exists(QStringLiteral("MicrosoftGame.config"))) {
    return QStringLiteral("Microsoft Store / Game Pass");
  }
  return {};
}

// up to max names, then "and n more"
QString shortList(const QStringList& names, int max = 8)
{
  if (names.size() <= max) {
    return names.join(QStringLiteral(", "));
  }
  return QCoreApplication::translate("CollectionSession", "%1 and %n more", "",
                                     static_cast<int>(names.size() - max))
      .arg(names.mid(0, max).join(QStringLiteral(", ")));
}

}  // namespace

QStringList CollectionSession::preflightIssues() const
{
  QStringList issues;
  const IPluginGame* game = m_host.managedGame();
  if (game == nullptr) {
    return issues;
  }

  // the game's version: mods that hook into the game are built for one
  QStringList versions = m_gameVersions;
  for (const QString& v : m_manifest.gameVersions) {
    if (!v.trimmed().isEmpty() && !versions.contains(v.trimmed())) {
      versions.append(v.trimmed());
    }
  }
  QString installed;
  try {
    installed = game->gameVersion();
  } catch (const std::exception& e) {
    log::debug("collection {}: the game's version couldn't be read: {}", m_link.slug,
               e.what());
  }
  if (!versions.isEmpty() && !versionKey(installed).isEmpty()) {
    bool same = false;
    for (const QString& v : versions) {
      same = same || versionKey(v) == versionKey(installed);
    }
    if (!same) {
      issues.append(
          tr("Game version: the collection was made with %1, this game is %2. Mods "
             "that hook into the game (script extender plugins, Address Library, "
             "engine fixes) are built for one version and can crash on another. Look "
             "for a collection made for your version, or put the game on the collection's "
             "version first.")
              .arg(versions.join(QStringLiteral(", ")), installed));
    }
  }

  // the script extender, and the store the game comes from
  const auto extender = m_host.scriptExtender();
  if (extender != nullptr) {
    const QString edition = storeEdition(game->gameDirectory());
    if (!edition.isEmpty()) {
      issues.append(
          tr("Game edition: this game is the %1 edition. Collections are almost "
             "always made on Steam, and script extenders and DLL plugins often have a "
             "separate %1 build, or none. Check those mods' pages for a %1 version.")
              .arg(edition));
    }

    QString token = extender->loaderName().toLower();
    if (const auto at = token.indexOf(QStringLiteral("_loader")); at > 0) {
      token = token.left(at);
    }
    while (!token.isEmpty() && token.back().isDigit()) {
      token.chop(1);
    }
    const auto mentions = [&token](const QString& text) {
      return (token.size() >= 3 && text.contains(token, Qt::CaseInsensitive)) ||
             text.contains(QStringLiteral("script extender"), Qt::CaseInsensitive);
    };

    bool mentioned = mentions(m_manifest.installInstructions) ||
                     mentions(m_manifest.description);
    bool shipped   = false;
    for (const auto& mod : m_manifest.mods) {
      const bool named = mentions(mod.name) || mentions(mod.logicalFilename);
      mentioned = mentioned || named || mentions(mod.instructions);
      // one MO2 installs itself, into the mod's Root/ folder
      shipped = shipped || (named && isGameRootType(mod.deployType) &&
                            (mod.type == SourceType::Nexus ||
                             mod.type == SourceType::Bundle));
    }

    if (mentioned && !shipped && !extender->isInstalled()) {
      bool inRoot = false;
      const QDir mods(store().modsPath());
      for (const QString& folder : mods.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        if (QFileInfo::exists(
                mods.filePath(folder + QStringLiteral("/Root/") + extender->loaderName()))) {
          inRoot = true;
          break;
        }
      }
      if (!inRoot) {
        issues.append(
            tr("Script extender: the collection needs %1, which isn't in the game "
               "folder (%2). Download it from its website and copy %3 and its DLL "
               "files next to the game's exe, or install it as a mod with its files "
               "in a Root folder. Without it, the mods that need it do nothing or "
               "crash the game.")
                .arg(token.toUpper(),
                     QDir::toNativeSeparators(game->gameDirectory().absolutePath()),
                     extender->loaderName()));
      }
    }
  }

  // DLC and Creation Club content the plugin list needs
  if (m_manifest.hasPlugins) {
    QSet<QString> official;
    for (const QStringList& list :
         {game->primaryPlugins(), game->DLCPlugins(), game->CCPlugins()}) {
      for (const QString& p : list) {
        official.insert(p.toLower());
      }
    }
    const QDir data = game->dataDirectory();
    QStringList missing;
    for (const auto& p : m_manifest.plugins) {
      if (p.enabled && official.contains(p.name.toLower()) && !data.exists(p.name) &&
          !missing.contains(p.name, Qt::CaseInsensitive)) {
        missing.append(p.name);
      }
    }
    if (!missing.isEmpty()) {
      issues.append(
          tr("Missing game content: the collection uses %1, which this game doesn't "
             "have. Get the DLC or Creation Club content (for Skyrim, the Anniversary "
             "Edition upgrade) from the store and run the game once. Plugins that need "
             "it make the game crash at start until they are disabled.")
              .arg(shortList(missing)));
    }
  }

  // mods hidden or removed on Nexus, files deleted
  QStringList gone;
  int byClick = 0;
  for (const auto& e : m_entries) {
    const auto& mod = modOf(e);
    if (!e.selected || isFinished(e) || e.byHand || mod.type != SourceType::Nexus) {
      continue;
    }
    if (e.archive.isEmpty() || !QFileInfo::exists(e.archive)) {
      ++byClick;
    }
    const auto it = m_files.find(mod.fileId);
    if (it == m_files.end()) {
      continue;
    }
    const QString& status = it->second.modStatus;
    if ((!status.isEmpty() &&
         status.compare(QStringLiteral("published"), Qt::CaseInsensitive) != 0) ||
        it->second.fileCategory.compare(QStringLiteral("REMOVED"),
                                        Qt::CaseInsensitive) == 0) {
      gone.append(it->second.modName.isEmpty() ? mod.name : it->second.modName);
    }
  }
  if (!gone.isEmpty()) {
    issues.append(
        tr("Unavailable on Nexus: %1. These were hidden or removed by their authors, "
           "or the file was deleted, so their downloads will likely fail. The "
           "collection goes on without them and lists them at the end: look for a "
           "replacement, or ask the curator for an updated revision.")
            .arg(shortList(gone)));
  }

  // a free account clicks every file
  constexpr int ManyClicks = 50;
  if (!isPremium() && m_host.accountKnown() &&
      byClick >= ManyClicks) {
    issues.append(
        tr("Free Nexus account: each of the %n file(s) to download needs a click on "
           "\"Slow download\" on its Nexus page. MO2 opens the pages one by one and "
           "you can stop and continue at any time; Premium downloads them by itself.",
           "", byClick));
  }

  // a profile that already has mods: its order and plugins get mixed
  if (m_target == Target::CurrentProfile && !m_profileMade) {
    if (!m_host.currentProfileName().isEmpty()) {
      QSet<QString> ours;
      for (const auto& e : m_entries) {
        ours.insert(e.modName.toLower());
      }
      int active = 0;
      for (const auto& row : m_host.modRows()) {
        if (row.regular && !row.separator && !ours.contains(row.name.toLower()) &&
            row.enabled) {
          ++active;
        }
      }
      if (active > 0) {
        issues.append(
            tr("This profile already has %n active mod(s) of its own. The "
               "collection's mod order and plugin list will be mixed with them, and "
               "they may conflict. A new profile (or instance) keeps them apart.",
               "", active));
      }
    }
  }

  return issues;
}

bool CollectionSession::preflight()
{
  const QStringList issues = preflightIssues();
  if (issues.isEmpty()) {
    return true;
  }
  for (const QString& i : issues) {
    log::warn("collection {}: before the start: {}", m_link.slug, i);
  }

  return m_host.confirmIssues(issues);
}

void CollectionSession::start()
{
  if (m_stage != Stage::Ready && m_stage != Stage::Paused && m_stage != Stage::Done) {
    return;
  }
  if (m_host.installRunning()) {
    m_host.inform(tr("Collection"),
                  tr("Another installation is in progress. Try again when "
                     "it has finished."));
    return;
  }

  if (!confirmSpace()) {
    return;
  }

  // the first start only: once it runs, the user has seen these
  if (!m_started && !m_preflightDone) {
    if (!preflight()) {
      return;
    }
    m_preflightDone = true;
  }

  // an instance of its own: made here, the collection goes on there
  if (m_target == Target::NewInstance && !m_profileMade) {
    startInNewInstance();
    return;
  }

  if (!prepareProfile() || !askAboutDeleted() || !askAboutExisting()) {
    return;
  }

  // an update: the earlier revision's mods that aren't in this one
  if (!m_toRemove.isEmpty() && !removeDropped()) {
    return;
  }

  for (int row = 0; row < static_cast<int>(m_entries.size()); ++row) {
    if (!m_entries[row].selected && m_entries[row].status != Status::Installed) {
      setStatus(row, Status::Skipped, tr("Not selected"));
    }
  }

  // the separator the collection's mods go under
  QString separator = m_separatorName.trimmed();
  if (fixDirectoryName(separator) && !separator.isEmpty()) {
    const QString internal = separator + "_separator";
    if (!m_host.modExists(internal)) {
      if (m_host.createMod(internal, {}, true)) {
        m_host.refresh();
        m_host.writeModlistNow();
      }
    }
  }

  m_started = true;
  setStage(Stage::Running);
  saveState();

  scanDownloads();

  // page by page starts with the first page; automatic downloads start in the
  // scan above, or with the next scan once the sign-in is known
  if (!downloadsAutomatically() && m_autoOpen) {
    bool waiting = false;
    for (const auto& e : m_entries) {
      waiting = waiting || e.status == Status::WaitingForClick;
    }
    if (!waiting) {
      openNext();
    }
  }
}

void CollectionSession::pumpInstall()
{
  if (m_stage != Stage::Running || m_installing || m_finalizing) {
    return;
  }
  if (m_host.installRunning()) {
    return;  // the watchdog comes back
  }

  // buildEntries uses installOrder(), sorted by phase. A retry or selection
  // while paused can bring back an earlier phase before the timer fires.
  const auto nextPhase = [this] {
    for (const auto& e : m_entries) {
      if (!isFinished(e)) {
        return modOf(e).phase;
      }
    }
    return INT_MAX;
  };
  const int phase = nextPhase();
  if (phase == INT_MAX) {
    finalize();
    return;
  }

  for (int row = 0; row < static_cast<int>(m_entries.size()); ++row) {
    const Entry& e  = m_entries[row];
    const auto& mod = modOf(e);
    if (isFinished(e) || mod.phase != phase) {
      continue;
    }
    if (e.status == Status::Downloaded ||
        (mod.type == SourceType::Bundle && e.status == Status::Pending)) {
      m_installing = true;
      QPointer<CollectionSession> self(this);
      QTimer::singleShot(0, this, [self, row, phase, nextPhase, ready = e.status] {
        if (!self) {
          return;  // cov-exclude: the timer's context is the session, so it doesn't fire after the session is gone
        }
        self->m_installRow     = row;
        self->m_installPercent = -1;
        emit self->entryChanged(row);
        // whatever happens in the install, the next one can start
        const auto done = qScopeGuard([self, row] {
          if (self) {
            self->m_installRow     = -1;
            self->m_installPercent = -1;
            emit self->entryChanged(row);
            if (!self) {
              return;
            }
            self->m_installing = false;
            self->saveState();
            self->scheduleScan();
            emit self->changed();
          }
        });
        // Pause or Skip can arrive after this install was queued, including
        // during entryChanged(). Let the guard release the slot for Continue.
        if (!self || self->m_stage != Stage::Running ||
            self->isFinished(self->m_entries[row]) || self->m_entries[row].status != ready ||
            nextPhase() != phase || self->m_host.installRunning()) {
          return;
        }
        try {
          self->installEntry(row);
        } catch (const std::exception& e) {
          if (self) {
            self->setStatus(row, Status::Failed,
                            tr("Not installed: %1").arg(QString::fromUtf8(e.what())));
          }
        } catch (...) {
          if (self) {
            self->setStatus(row, Status::Failed,
                            tr("Not installed: the installation was cancelled or "
                               "failed."));
          }
        }
      });
      return;
    }
  }
  // waiting for downloads or for the user
}

bool CollectionSession::installEntry(int row)
{
  const QString current = m_host.currentProfileName();
  if (current.isEmpty() || current.compare(m_profileName, Qt::CaseInsensitive) != 0) {
    pause();
    m_host.inform(tr("Collection"),
                  tr("Another profile was selected. The collection is paused; "
                     "press Continue to resume it in \"%1\".")
                      .arg(m_profileName));
    return false;
  }

  Entry& e        = m_entries[row];
  const auto& mod = modOf(e);

  if (mod.type == SourceType::Bundle) {
    return installBundle(row);
  }

  if (!QFile::exists(e.archive)) {
    e.archive.clear();
    setStatus(row, Status::Failed, tr("The downloaded file is missing."));
    return false;
  }

  // a mod for the game's folder goes in as Vortex lays it out; when its
  // archive doesn't show where the game's folder is, the usual installers
  e.rootLayout = false;
  if (!rootLayoutData(mod).isEmpty()) {
    bool handled = false;
    const bool ok = installRootMod(row, &handled);
    if (handled) {
      return ok;
    }
  }

  const QString choices = mod.choicesJson();

  // the approved folder and the preset are for this install only, whatever
  // way it ends. Read once, before the folder changes: only the folder this
  // install writes to
  const QStringList approvedBefore = approvedFor(e.modName);
  QObject* app                     = QCoreApplication::instance();
  app->setProperty(PresetResultProperty, QVariant());
  app->setProperty(PresetProperty, choices.isEmpty() ? QVariant() : QVariant(choices));
  // installers that only ask for the mod's name take the collection's
  app->setProperty("mo2r.collectionInstall", true);
  const auto reset = qScopeGuard([app] {
    app->setProperty("mo2r.collectionInstall", QVariant());
    app->setProperty(PresetProperty, QVariant());
    app->setProperty(PresetResultProperty, QVariant());
  });

  log::debug("collection {}: installing '{}'", m_link.slug, e.modName);
  QPointer<CollectionSession> self(this);
  QString installedName;
  QString error;
  QSet<QString> existingBefore;
  try {
    // which folders were there (read once, then kept as installs add to it),
    // and which the user said may be replaced
    if (!m_modFoldersRead) {
      for (const QString& folder :
           QDir(store().modsPath()).entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        m_modFolders.insert(folder.toLower());
      }
      m_modFoldersRead = true;
    }
    existingBefore = m_modFolders;
    // installs resumed after the final step (files put back): deferred again
    if (m_stage == Stage::Running && !m_finalizing) {
      m_host.setDirectoryRefreshDeferred(true);
    }
    // MO2 Revamped: the install runs events with no window of its own in
    // front (its progress is this window's); closing the window waits for it
    ++m_waiting;
    m_unpacking       = true;
    m_unpackStopped   = false;
    m_unpackCut       = false;
    const auto waited = qScopeGuard([self] {
      if (self) {
        --self->m_waiting;
        self->m_unpacking = false;
      }
    });
    installedName = m_host.installArchive(e.archive, e.modName, approvedBefore);
  } catch (const std::exception& ex) {
    error = QString::fromUtf8(ex.what());
  }
  const QString preset = app->property(PresetResultProperty).toString();

  if (!self) {
    return false;
  }

  if (!error.isEmpty()) {
    setStatus(row, Status::Failed, tr("Not installed: %1").arg(error));
    return false;
  }
  // not when the user cancelled the installer's own window after a pause
  if (installedName.isEmpty() && m_unpackCut) {
    log::debug("collection {}: '{}' was cut by the pause", m_link.slug, e.modName);
    // The user may have skipped this file while the extraction was stopping.
    if (!isFinished(e)) {
      setStatus(row, Status::Downloaded);
    }
    return false;
  }
  if (installedName.isEmpty()) {
    setStatus(row, Status::Failed,
              tr("Not installed: the installation was cancelled or failed."));
    return false;
  }

  e.modName      = installedName;
  e.presetResult = choices.isEmpty() ? QString() : (preset.isEmpty() ? "none" : preset);
  m_host.setModActive(e.modName, true);
  // into a folder that was there: only one the user said may be replaced gets
  // the collection's patches and file list (a Merge keeps the user's files)
  const QString folder = e.modName.toLower();
  if (existingBefore.contains(folder) &&
      !approvedBefore.contains(folder, Qt::CaseInsensitive)) {
    if (!modOf(e).patches.empty() || !modOf(e).hashes.empty()) {
      e.notes = {tr("Patches and the exact file list weren't applied: the mod went into "
                    "an existing mod's folder.")};
    }
  } else {
    postInstall(row);
  }
  m_modFolders.insert(folder);
  e.fingerprint = folderFingerprint(e.modName);
  setStatus(row, Status::Installed);
  return true;
}

namespace
{
// MO2 Revamped: counts the session's nested waits (CollectionSession::waiting)
struct WaitGuard
{
  explicit WaitGuard(int& n) : m_n(n) { ++m_n; }
  ~WaitGuard() { --m_n; }
  WaitGuard(const WaitGuard&)            = delete;
  WaitGuard& operator=(const WaitGuard&) = delete;
  int& m_n;
};

// MO2 Revamped: runs job on a worker thread; events (not the user's) run
// meanwhile, and the window waits to close (CollectionDialog::closeEvent) so
// the session isn't deleted here
void runOnWorker(int& waiting, std::function<void()> job)
{
  QEventLoop wait;
  std::unique_ptr<QThread> worker(QThread::create(std::move(job)));
  QObject::connect(worker.get(), &QThread::finished, &wait, &QEventLoop::quit);
  worker->start();
  {
    const WaitGuard guard(waiting);
    wait.exec(QEventLoop::ExcludeUserInputEvents);
  }
  worker->wait();
}
}  // namespace

// confirmSpace() is an estimate based on downloads. The two paths that bypass
// InstallationManager must also check the actual selection on the target volume.
bool CollectionSession::extractModFiles(Archive& archive, const QString& target,
                                        QString& error)
{
  bool ok = false;
  runOnWorker(m_waiting, [&, limit = m_extractionSpaceLimit] {
    try {
      using Budget = Revamped::ExtractionBudget;
      const auto spaceError = tr("Not enough free space or extraction limit exceeded "
                                 "(128 GiB, with 512 MiB left free).");
      QStorageInfo volume(target);
      auto available = [&]() -> qint64 {
        const qint64 bytes = volume.isValid() && volume.isReady()
                                 ? volume.bytesAvailable() : -1;
        return limit ? qMin(bytes, limit()) : bytes;
      };
      Budget budget(available());
      const quint64 initial = budget.remaining;
      for (const auto* file : archive.getFileList()) {
        if (!budget.admit(file->getSize(), file->getOutputFilePaths().size())) {
          error = spaceError;
          return;
        }
      }

      // Check the running byte count on every write. Refresh the volume on
      // the first write, then at most 8 MiB apart, more often near the reserve.
      const quint64 ceiling = initial - budget.remaining;
      constexpr qint64 reserve = qint64(Budget::reserve);
      quint64 nextCheck = 0;
      bool stopped = false;
      auto progress = [&](Archive::ProgressType type, quint64 current, quint64) {
        if (stopped || type != Archive::ProgressType::EXTRACTION) {
          return;
        }
        if (current <= ceiling) {
          if (current < nextCheck) {
            return;
          }
          volume.refresh();
          const qint64 free = available();
          if (free >= reserve) {
            nextCheck = current + qMin<quint64>(8ULL << 20, quint64(free - reserve));
            return;
          }
        }
        stopped = true;
        archive.cancel();
      };
      const bool extracted = archive.extract(
          target.toStdWString(), progress, {}, [&error](const std::wstring& message) {
            error = QString::fromStdWString(message);
          });
      // A late cancellation may still return success. Check the last partial
      // interval too, including archives for which no progress was reported.
      volume.refresh();
      if (stopped || available() < reserve) {
        error = spaceError;
        return;
      }
      ok = extracted && error.isEmpty();
    } catch (const std::exception& ex) {
      error = QString::fromUtf8(ex.what());
    }
  });
  return ok;
}

bool CollectionSession::installBundle(int row)
{
  Entry& e        = m_entries[row];
  const auto& mod = modOf(e);

  if (mod.fileExpression.isEmpty() || m_archivePath.isEmpty()) {
    setStatus(row, Status::Failed,
              tr("The mod's files are missing from the collection's archive."));
    return false;
  }

  // the files are in bundled/<fileExpression>/ in the collection's archive
  std::unique_ptr<Archive> archive = CreateArchive();
  if (!archive->isValid() || !archive->open(m_archivePath.toStdWString(), {})) {
    setStatus(row, Status::Failed, tr("The collection's archive couldn't be opened."));
    return false;
  }
  const auto closeArchive = qScopeGuard([&archive] {
    archive->close();
  });

  // every name is checked before anything is extracted: one that could land
  // outside the mod's folder refuses the whole mod
  const QString prefix = QStringLiteral("bundled/%1/").arg(mod.fileExpression);
  std::vector<std::pair<FileData*, QString>> files;
  for (FileData* f : archive->getFileList()) {
    QString path = QString::fromStdWString(f->getArchiveFilePath());
    path.replace('\\', '/');
    if (f->isDirectory() || !path.startsWith(prefix, Qt::CaseInsensitive)) {
      continue;
    }
    const QString relative = path.mid(prefix.size());
    if (!isSafeRelativePath(relative)) {
      log::warn("collection {}: unsafe path in bundle '{}': {}", m_link.slug,
                mod.fileExpression, path);
      setStatus(row, Status::Failed,
                tr("The mod's files in the collection's archive have unsafe names."));
      return false;
    }
    files.emplace_back(f, relative);
  }
  if (files.empty()) {
    setStatus(row, Status::Failed,
              tr("The mod's files are missing from the collection's archive."));
    return false;
  }

  // an installed mod set aside by Replace comes back if this fails
  const auto created = m_host.createMod(e.modName, approvedFor(e.modName), false);
  if (!created) {
    setStatus(row, Status::Failed, tr("Not installed: the mod couldn't be created."));
    return false;
  }
  const bool isNew = created->isNew;

  const QString target = QDir::toNativeSeparators(created->path);
  const std::filesystem::path base(target.toStdWString());
  bool ok = true;
  QString error;
  for (auto& [f, relative] : files) {
    const std::filesystem::path out = base / relative.toStdWString();
    if (!staysInside(base, out)) {
      ok    = false;
      error = tr("The mod's files in the collection's archive have unsafe names.");
      break;
    }
    f->addOutputFilePath(QDir::toNativeSeparators(relative).toStdWString());
  }

  if (ok) {
    ok = extractModFiles(*archive, target, error);
  }

  // what was written stays in the folder
  // cov-exclude-begin: the paths written are the ones checked above, and the archive library gives none back
  if (ok) {
    for (const auto& [f, relative] : files) {
      for (const auto& written : f->getOutputFilePaths()) {
        if (!staysInside(base, base / written)) {
          ok    = false;
          error = tr("The mod's files in the collection's archive have unsafe names.");
        }
      }
    }
  }
  // cov-exclude-end

  if (!ok) {
    // the old version back, or the new folder gone
    m_host.finishCreatedMod(false);
    if (isNew) {
      QDir(target).removeRecursively();
    }
    m_host.refresh();
    setStatus(row, Status::Failed,
              error.isEmpty() ? tr("The mod's files couldn't be extracted.")
                              : tr("The mod's files couldn't be extracted: %1").arg(error));
    return false;
  }

  m_host.finishCreatedMod(true);
  m_host.refreshInstalledMod(created->name);

  e.modName = created->name;
  setInstalledVersion(e.modName, created->path, mod.version);
  m_host.setModActive(e.modName, true);
  e.fingerprint = folderFingerprint(e.modName);
  setStatus(row, Status::Installed);
  return true;
}

QString CollectionSession::rootLayoutData(const CollectionMod& mod) const
{
  // a mod with installer choices is laid out by its FOMOD, as Vortex does
  if (!isGameRootType(mod.deployType) || !mod.choicesJson().isEmpty()) {
    return {};
  }
  const IPluginGame* game = m_host.managedGame();
  if (game == nullptr) {
    return {};
  }
  // a data folder right in the game's (Data, Data Files): Root/ is then the
  // game's folder, and the data folder's files are the mod's own
  const QString data   = QDir::cleanPath(game->dataDirectory().absolutePath());
  const QString parent = QFileInfo(data).absolutePath();
  if (parent.compare(QDir::cleanPath(game->gameDirectory().absolutePath()),
                     Qt::CaseInsensitive) != 0) {
    return {};
  }
  return QFileInfo(data).fileName();
}

bool CollectionSession::installRootMod(int row, bool* handled)
{
  *handled        = false;
  Entry& e        = m_entries[row];
  const auto& mod = modOf(e);
  const QString dataName = rootLayoutData(mod);

  std::unique_ptr<Archive> archive = CreateArchive();
  if (!archive->isValid() || !archive->open(e.archive.toStdWString(), {})) {
    // the usual installers say why
    return false;
  }
  const auto closeArchive = qScopeGuard([&archive] {
    archive->close();
  });

  QStringList paths;
  std::vector<std::pair<FileData*, QString>> all;
  for (FileData* f : archive->getFileList()) {
    if (f->isDirectory()) {
      continue;
    }
    QString path = QString::fromStdWString(f->getArchiveFilePath());
    path.replace('\\', '/');
    paths.append(path);
    all.emplace_back(f, path);
  }
  const QString base = gameRootBase(paths, mod.deployType, mod.hashes, dataName);
  if (base.isNull()) {
    log::debug("collection {}: '{}' is a {} mod, but its archive doesn't show the "
               "game's folder; the installers take it",
               m_link.slug, e.modName, mod.deployType);
    return false;
  }

  // the files under that folder, each to where MO2 has it; outside it,
  // nothing (Vortex leaves those out too)
  std::vector<std::pair<FileData*, QString>> files;
  for (auto& [f, path] : all) {
    if (!path.startsWith(base, Qt::CaseInsensitive)) {
      continue;
    }
    const QString target = rootLayoutPath(path.mid(base.size()), dataName);
    if (!isSafeRelativePath(target)) {
      log::warn("collection {}: unsafe path in '{}': {}", m_link.slug, e.modName, path);
      *handled = true;
      setStatus(row, Status::Failed, tr("The mod's archive has unsafe file names."));
      return false;
    }
    files.emplace_back(f, target);
  }
  if (files.empty()) {
    return false;  // cov-exclude: the base is the folder of one of the files
  }
  *handled = true;

  // an installed mod set aside by Replace comes back if this fails; the
  // folders the user said may be replaced, before this one changes
  const QStringList approvedBefore = approvedFor(e.modName);
  const auto created               = m_host.createMod(e.modName, approvedBefore, false);
  if (!created) {
    setStatus(row, Status::Failed, tr("Not installed: the mod couldn't be created."));
    return false;
  }
  const bool isNew     = created->isNew;
  const QString folder = created->name;
  const bool replaced  = approvedBefore.contains(folder, Qt::CaseInsensitive);

  const QString target = QDir::toNativeSeparators(created->path);
  const std::filesystem::path out(target.toStdWString());
  bool ok = true;
  QString error;
  for (auto& [f, relative] : files) {
    if (!staysInside(out, out / relative.toStdWString())) {
      ok    = false;
      error = tr("The mod's archive has unsafe file names.");
      break;
    }
    f->addOutputFilePath(QDir::toNativeSeparators(relative).toStdWString());
  }
  if (ok) {
    ok = extractModFiles(*archive, target, error);
  }
  // what was written stays in the folder
  // cov-exclude-begin: the paths written are the ones checked above, and the archive library gives none back
  if (ok) {
    for (const auto& [f, relative] : files) {
      for (const auto& written : f->getOutputFilePaths()) {
        if (!staysInside(out, out / written)) {
          ok    = false;
          error = tr("The mod's archive has unsafe file names.");
        }
      }
    }
  }
  // cov-exclude-end
  if (!ok) {
    m_host.finishCreatedMod(false);
    if (isNew) {
      QDir(target).removeRecursively();
    }
    m_host.refresh();
    setStatus(row, Status::Failed,
              error.isEmpty() ? tr("The mod's files couldn't be extracted.")
                              : tr("The mod's files couldn't be extracted: %1").arg(error));
    return false;
  }

  m_host.finishCreatedMod(true);
  m_host.refreshInstalledMod(folder);

  e.modName = folder;
  setInstalledVersion(e.modName, created->path, mod.version);
  m_host.setModActive(e.modName, true);
  e.rootLayout = true;
  log::info("collection {}: '{}' installed for the game's folder ({} files, from '{}')",
            m_link.slug, e.modName, files.size(), base);
  // as for any mod: only a new folder, or one the user said may be replaced,
  // gets the collection's patches and file list
  if (isNew || replaced) {
    postInstall(row);
  } else if (!mod.patches.empty() || !mod.hashes.empty()) {
    e.notes = {tr("Patches and the exact file list weren't applied: the mod went into "
                  "an existing mod's folder.")};
  }
  m_modFolders.insert(e.modName.toLower());
  e.fingerprint = folderFingerprint(e.modName);
  setStatus(row, Status::Installed);
  return true;
}

// ---------------------------------------------------------------------------
// phase 2: patches, exact file lists, file overrides, INI tweaks, updates

bool CollectionSession::extractArchiveFiles(
    const std::function<bool(const QString& path)>& wanted, const QString& dir,
    std::vector<std::pair<QString, QString>>* found) const
{
  // path in the archive (forward slashes) to the extracted file
  if (m_archivePath.isEmpty()) {
    return false;
  }
  // on a worker: a solid 7z of the collection is decompressed up to the
  // files wanted, seconds for each mod with patches, and the window kept
  // still meanwhile
  bool ok                   = false;
  const QString archivePath = m_archivePath;
  runOnWorker(m_waiting, [&] {
    std::unique_ptr<Archive> archive = CreateArchive();
    if (!archive->isValid() || !archive->open(archivePath.toStdWString(), {})) {
      return;
    }
    int n = 0;
    for (FileData* f : archive->getFileList()) {
      QString path = QString::fromStdWString(f->getArchiveFilePath());
      path.replace('\\', '/');
      if (f->isDirectory() || !wanted(path) || !isSafeRelativePath(path)) {
        continue;
      }
      // flat in the folder: numbered, so no path from the archive is used
      const QString name = QStringLiteral("%1.bin").arg(n++);
      f->addOutputFilePath(name.toStdWString());
      found->emplace_back(path, QDir(dir).filePath(name));
    }
    ok = true;
    if (n > 0) {
      ok = archive->extract(QDir::toNativeSeparators(dir).toStdWString(), {}, {}, {});
    }
    archive->close();
  });
  return ok;
}


void CollectionSession::postInstall(int row)
{
  Entry& e        = m_entries[row];
  const auto& mod = modOf(e);
  const QString modFolder = m_host.modPath(e.modName);
  if (modFolder.isEmpty() || (mod.patches.empty() && mod.hashes.empty())) {
    return;
  }
  e.notes.clear();
  const QDir dir(modFolder);
  // a mod installed for the game's folder: the collection's paths are the
  // game folder's, the mod's are MO2's (Root/...)
  const QString rootData = e.rootLayout ? rootLayoutData(mod) : QString();
  const auto place = [&rootData](const QString& path) {
    return rootData.isEmpty() ? path : rootLayoutPath(path, rootData);
  };
  std::vector<FileHash> listed = mod.hashes;
  for (FileHash& h : listed) {
    h.path = place(h.path);
  }

  // binary patches, from patches/<mod>/<file>.diff in the collection's archive
  if (!mod.patches.empty()) {
    // only this mod's own folder of the archive (named by the collection's
    // mod, or by the mod's folder in MO2)
    const QString ownPrefix    = "patches/" + normalizedPath(mod.name) + "/";
    const QString folderPrefix = "patches/" + normalizedPath(e.modName) + "/";
    QTemporaryDir temp;
    std::vector<std::pair<QString, QString>> diffs;
    if (temp.isValid()) {
      extractArchiveFiles(
          [&ownPrefix, &folderPrefix](const QString& path) {
            const QString n = normalizedPath(path);
            return (n.startsWith(ownPrefix) || n.startsWith(folderPrefix)) &&
                   n.endsWith(QStringLiteral(".diff"));
          },
          temp.path(), &diffs);
    }

    // what can be told without reading the files, here; the reading, the
    // checksum and the patching on a worker thread
    struct PatchJob
    {
      size_t slot = 0;
      QString file;      // as the collection names it
      QString target;    // the mod's file
      QString diffFile;  // extracted
      quint32 expected = 0;
      enum Result
      {
        Applied,
        Missing,
        TooLarge,
        WrongFile,
        Failed,
        NotWritten
      } result = Failed;
      QString why;
    };
    std::vector<QString> patchNotes(mod.patches.size());
    auto jobs = std::make_shared<std::vector<PatchJob>>();
    for (size_t i = 0; i < mod.patches.size(); ++i) {
      const auto& [file, crcText] = mod.patches[i];
      const QString relative = place(QString(file).replace('\\', '/'));
      if (!isSafeRelativePath(relative)) {
        patchNotes[i] = tr("Patch not applied to %1: unsafe file name.").arg(file);
        continue;
      }
      // as Vortex: a patch needs the CRC of the file it was made for
      const auto expected = parseCrc(crcText);
      if (!expected) {
        patchNotes[i] = tr("Patch not applied to %1: the collection gives no valid "
                           "checksum for it.")
                            .arg(file);
        continue;
      }
      // and comes from this mod's own folder of the archive only
      // (named by the path in the collection, the game folder's for a Root/ mod)
      const QString suffix = "/" + normalizedPath(file) + ".diff";
      QString diffFile;
      for (const auto& [path, extracted] : diffs) {
        const QString n = normalizedPath(path);
        if (!n.endsWith(suffix)) {
          continue;
        }
        const QString folder = n.mid(8, n.size() - 8 - suffix.size());
        if (folder == normalizedPath(mod.name) || folder == normalizedPath(e.modName)) {
          diffFile = extracted;
          break;
        }
      }
      if (diffFile.isEmpty()) {
        patchNotes[i] =
            tr("Patch not applied to %1: it is missing from the collection's archive.")
                .arg(file);
        continue;
      }
      PatchJob job;
      job.slot     = i;
      job.file     = file;
      job.target   = dir.filePath(relative);
      job.diffFile = diffFile;
      job.expected = *expected;
      jobs->push_back(std::move(job));
    }

    if (!jobs->empty()) {
      runOnWorker(m_waiting, [jobs] {
        for (PatchJob& job : *jobs) {
          QFile original(job.target);
          QFile diff(job.diffFile);
          if (!original.open(QIODevice::ReadOnly) || !diff.open(QIODevice::ReadOnly)) {
            job.result = PatchJob::Missing;
            continue;
          }
          // read whole: not for a file past the patcher's limit
          if (original.size() > MaxPatchedSize ||
              !patchSizeAllowed(diff.size(), original.size())) {
            job.result = PatchJob::TooLarge;
            continue;
          }
          const QByteArray before = original.readAll();
          original.close();
          if (job.expected != crc32(before)) {
            job.result = PatchJob::WrongFile;
            continue;
          }
          QByteArray after;
          if (!bspatch(before, diff.readAll(), after, &job.why)) {
            job.result = PatchJob::Failed;
            continue;
          }
          // replaced at once, or the original stays
          QSaveFile out(job.target);
          if (!out.open(QIODevice::WriteOnly) || out.write(after) != after.size() ||
              !out.commit()) {
            job.result = PatchJob::NotWritten;
            continue;
          }
          job.result = PatchJob::Applied;
        }
      });
    }

    int applied = 0;
    for (const PatchJob& job : *jobs) {
      QString& note = patchNotes[job.slot];
      switch (job.result) {
      case PatchJob::Applied:
        ++applied;
        break;
      case PatchJob::Missing:
        note = tr("Patch not applied to %1: the file is missing.").arg(job.file);
        break;
      case PatchJob::TooLarge:
        note = tr("Patch not applied to %1: the patch or the file is too large.")
                   .arg(job.file);
        break;
      case PatchJob::WrongFile:
        note = tr("Patch not applied to %1: the file isn't the one the patch "
                  "was made for.")
                   .arg(job.file);
        break;
      case PatchJob::Failed:
        note = tr("Patch not applied to %1: %2").arg(job.file, job.why);
        break;
      case PatchJob::NotWritten:
        note = tr("Patch not applied to %1: the file couldn't be written.").arg(job.file);
        break;
      }
    }
    for (const QString& note : patchNotes) {
      if (!note.isEmpty()) {
        e.notes.append(note);
      }
    }
    if (applied > 0) {
      e.notes.append(tr("%n file(s) patched.", "", applied));
    }
  }

  // a replicate install: only the files the collection lists
  if (!listed.empty()) {
    QStringList present;
    QDirIterator it(dir.path(), QDir::Files | QDir::Hidden, QDirIterator::Subdirectories);
    while (it.hasNext()) {
      const QString relative = dir.relativeFilePath(it.next());
      if (relative.compare(QStringLiteral("meta.ini"), Qt::CaseInsensitive) != 0 &&
          !relative.endsWith(QStringLiteral(".mohidden"), Qt::CaseInsensitive)) {
        present.append(relative);
      }
    }
    // the MD5s the list asks for, on one worker thread: big files take long,
    // and the window keeps painting meanwhile. Which files: a first comparison
    // that only notes the files it asks for (the listed ones and those the
    // installer may have moved); what it asks doesn't depend on the answers
    QStringList toHash;
    compareFileList(listed, present, [&toHash](const QString& relative) {
      toHash.append(relative);
      return QString();
    });
    toHash.removeDuplicates();
    auto sums = std::make_shared<QHash<QString, QString>>();
    if (!toHash.isEmpty()) {
      const QString root = dir.path();
      runOnWorker(m_waiting, [root, toHash, sums] {
        const QDir d(root);
        for (const QString& relative : toHash) {
          QFile f(d.filePath(relative));
          QString sum;
          if (f.open(QIODevice::ReadOnly)) {
            QCryptographicHash hash(QCryptographicHash::Md5);
            hash.addData(&f);
            sum = QString::fromLatin1(hash.result().toHex());
          }
          sums->insert(relative, sum);
        }
      });
    }
    const auto md5Of = [&sums](const QString& relative) {
      return sums->value(relative);
    };
    const auto result = compareFileList(listed, present, md5Of);

    if (result.missing.size() * 2 > static_cast<qsizetype>(listed.size())) {
      // the mod's files aren't laid out as the collection's list says: nothing
      // is hidden on a guess
      e.notes.append(tr("The collection's exact file list wasn't applied: most of its "
                        "files aren't where it expects them."));
    } else {
      int hidden = 0;
      for (const QString& extra : result.extra) {
        const QString path = dir.filePath(extra);
        if (!QFile::exists(path + ".mohidden") && QFile::rename(path, path + ".mohidden")) {
          ++hidden;
        }
      }
      if (hidden > 0) {
        e.notes.append(
            tr("%n file(s) not in the collection's list were hidden.", "", hidden));
      }
      if (!result.missing.isEmpty()) {
        e.notes.append(tr("Files the collection lists that are missing: %1")
                           .arg(result.missing.mid(0, 10).join(", ")));
      }
    }
    if (!result.mismatched.isEmpty()) {
      e.notes.append(tr("Files that differ from the collection's: %1")
                         .arg(result.mismatched.mid(0, 10).join(", ")));
    }
  }
}

void CollectionSession::applyFileOverrides()
{
  m_overrideNotes.clear();

  // only the mods this collection installed: the user's own are left alone
  std::vector<int> ours;
  for (int row = 0; row < static_cast<int>(m_entries.size()); ++row) {
    const Entry& e = m_entries[row];
    if (e.status == Status::Installed && !e.keptExisting && e.reason.isEmpty() &&
        m_host.modExists(e.modName)) {
      ours.push_back(row);
    }
  }

  // their priorities and folders, once
  std::vector<std::pair<int, QDir>> placeOf(m_entries.size());
  for (int row : ours) {
    const Entry& e = m_entries[row];
    placeOf[row]   = {m_host.modPriority(e.modName), QDir(m_host.modPath(e.modName))};
  }

  // whether a file is in a mod: asked on disk, until a mod has been asked
  // about often (many overrides); then its files (normalized relative paths,
  // hidden ones too) are read once and asked from that. A folder walk for a
  // few lookups would cost more than it saves. Not the directory structure:
  // its refresh after the new order has only been queued here, and it leaves
  // out inactive mods and hidden files
  constexpr int WalkAfterLookups = 64;
  struct ModFiles
  {
    int lookups = 0;
    bool cached = false;
    QSet<QString> files;
  };
  std::map<int, ModFiles> filesOf;
  const auto exists = [&filesOf, &placeOf](int row, const QString& key,
                                           const QString& path) {
    ModFiles& m = filesOf[row];
    if (!m.cached && ++m.lookups > WalkAfterLookups) {
      const QDir& dir = placeOf[row].second;
      QDirIterator walk(dir.path(), QDir::Files | QDir::Hidden | QDir::System,
                        QDirIterator::Subdirectories);
      while (walk.hasNext()) {
        m.files.insert(normalizedPath(dir.relativeFilePath(walk.next())));
      }
      m.cached = true;
    }
    return m.cached ? m.files.contains(key) : QFileInfo::exists(path);
  };

  for (int winner : ours) {
    const Entry& w = m_entries[winner];
    if (modOf(w).fileOverrides.isEmpty()) {
      continue;
    }
    const QDir& winnerDir    = placeOf[winner].second;
    const int winnerPriority = placeOf[winner].first;
    int hidden               = 0;
    // a mod installed for the game's folder: its paths are the game folder's.
    // In MO2 a data file is at the top of any mod and the rest in Root/, so
    // the winner's path is the same file in every other mod
    const QString rootData = w.rootLayout ? rootLayoutData(modOf(w)) : QString();
    for (const QString& file : modOf(w).fileOverrides) {
      const QString collectionPath = QString(file).replace('\\', '/');
      const QString relative =
          rootData.isEmpty() ? collectionPath : rootLayoutPath(collectionPath, rootData);
      if (!isSafeRelativePath(relative) || !QFile::exists(winnerDir.filePath(relative))) {
        continue;
      }
      // the copies that would win over it by the order
      const QString key = normalizedPath(relative);
      for (int other : ours) {
        if (other == winner || placeOf[other].first <= winnerPriority) {
          continue;
        }
        const QString path = placeOf[other].second.filePath(relative);
        if (!exists(other, key, path) ||
            exists(other, key + ".mohidden", path + ".mohidden")) {
          continue;
        }
        if (QFile::rename(path, path + ".mohidden")) {
          // a mod read into the cache keeps it as the disk is now
          ModFiles& m = filesOf[other];
          if (m.cached) {
            m.files.remove(key);
            m.files.insert(key + ".mohidden");
          }
          ++hidden;
        }
      }
    }
    if (hidden > 0) {
      m_overrideNotes.append(tr("%1: %n file(s) in mods after it hidden, so its own "
                                "win.",
                                "", hidden)
                                 .arg(w.modName));
    }
  }
}

void CollectionSession::applyIniTweaks()
{
  m_iniNotes.clear();
  if (m_host.currentProfileName().isEmpty()) {
    return;  // cov-exclude: finalizeCanGoOn() has just checked that the profile is the collection's
  }

  // "INI Tweaks/<name> [<target ini>].ini" in the collection's archive
  QTemporaryDir temp;
  std::vector<std::pair<QString, QString>> tweaks;
  if (!temp.isValid() ||
      !extractArchiveFiles(
          [](const QString& path) {
            return path.startsWith(QStringLiteral("ini tweaks/"), Qt::CaseInsensitive) &&
                   !iniTweakTarget(QFileInfo(path).fileName()).isEmpty();
          },
          temp.path(), &tweaks) ||
      tweaks.empty()) {
    return;
  }

  // a profile made for the collection keeps its own INI files; one of the
  // user's own isn't changed that way without asking
  if (!m_host.profileLocalSettings()) {
    if (m_profileCreatedHere ||
        m_host.confirm(tr("INI tweaks"),
                       tr("The collection changes game settings. Give the profile "
                          "\"%1\" its own copy of the game's INI files for "
                          "them?")
                           .arg(m_host.currentProfileName()))) {
      m_host.enableProfileLocalSettings();
    }
  }
  const IPluginGame* game = m_host.managedGame();
  const QStringList gameInis = game != nullptr ? game->iniFiles() : QStringList();
  const QString profileDir = QDir::cleanPath(m_host.profilePath());

  bool asked      = false;
  bool documentsOk = false;
  for (const auto& [path, extracted] : tweaks) {
    const QString name   = QFileInfo(path).fileName();
    const QString target = iniTweakTarget(name);
    if (iniTweakOptional(name)) {
      m_iniNotes.append(tr("Optional INI tweak not applied: %1").arg(name));
      continue;
    }
    // only the game's own settings files, as Vortex
    if (!gameInis.contains(target, Qt::CaseInsensitive)) {
      m_iniNotes.append(
          tr("INI tweak not applied, %1 isn't one of the game's INI files: %2")
              .arg(target, name));
      continue;
    }
    const QString file = QDir::cleanPath(m_host.profileIniPath(target));
    if (!file.startsWith(profileDir + "/", Qt::CaseInsensitive)) {
      // the game's own INI files in Documents: only when the user says so
      if (!asked) {
        asked       = true;
        documentsOk = m_host.confirm(
            tr("INI tweaks"),
            tr("The collection changes settings in the game's own INI "
               "files in Documents: %1. Change them?")
                .arg(gameInis.join(", ")));
      }
      if (!documentsOk) {
        m_iniNotes.append(tr("INI tweak not applied: %1").arg(name));
        continue;
      }
    }

    QFile in(extracted);
    QFile current(file);
    if (!in.open(QIODevice::ReadOnly)) {
      continue;  // cov-exclude: the file was just extracted into the temporary folder
    }
    // MO2 Revamped: an INI tweak is a few lines; a huge one isn't merged
    if (in.size() > scaled(MaxIniTweakSize)) {
      m_iniNotes.append(tr("INI tweak not applied: %1").arg(name));
      continue;
    }
    QString text;
    IniEncoding encoding;
    if (current.open(QIODevice::ReadOnly)) {
      text = decodeIni(current.readAll(), &encoding);
      current.close();
    }
    const QString merged = mergeIni(text, decodeIni(in.readAll(), nullptr));
    QDir().mkpath(QFileInfo(file).absolutePath());
    QSaveFile out(file);
    const QByteArray bytes = encodeIni(merged, encoding);
    if (out.open(QIODevice::WriteOnly) && out.write(bytes) == bytes.size() &&
        out.commit()) {
      m_iniNotes.append(tr("INI tweak applied to %1: %2").arg(target, name));
    } else {
      m_iniNotes.append(tr("INI tweak not applied: %1").arg(name));
    }
  }
}

void CollectionSession::setUpdateFrom(int revision)
{
  m_updateFrom = revision;
}

QString CollectionSession::revisionLink(int revision) const
{
  return QStringLiteral("nxm://%1/collections/%2/revisions/%3")
      .arg(m_domain, m_link.slug)
      .arg(revision);
}

void CollectionSession::prepareUpdate()
{
  QFile f(statePath(m_link.slug, m_updateFrom));
  if (!f.open(QIODevice::ReadOnly)) {
    return;
  }
  const QJsonObject old = QJsonDocument::fromJson(f.readAll()).object();
  if (old.isEmpty()) {
    return;
  }

  // the place and the choices made for the earlier revision
  m_target = targetFromString(old.value("target").toString()).value_or(Target::NewProfile);
  m_profileName   = old.value("profile").toString();
  m_profileMade   = old.value("profileMade").toBool() || old.value("started").toBool();
  m_placeFixed    = true;
  m_separatorName = old.value("separator").toString(m_separatorName);
  m_autoOpen      = old.value("autoOpen").toBool(m_autoOpen);
  m_autoDownload  = old.value("autoDownload").toBool(m_autoDownload);
  m_categorySeparators     = old.value("categorySeparators").toBool(m_categorySeparators);
  m_categorySeparatorNames = old.value("categorySeparatorNames").toObject();
  m_approved               = old.value("approvedReplacements").toObject();

  // what each earlier file was, and what became of it
  struct Old
  {
    QString status, modName, reason, fingerprint, name;
    bool kept       = false;
    bool markedDone = false;
    bool leftOut    = false;
    bool deleted    = false;
  };
  std::vector<RevisionFile> before;
  std::vector<Old> olds;
  for (const auto& v : old.value("entries").toArray()) {
    const QJsonObject o = v.toObject();
    before.push_back({o.value("modId").toInt(), o.value("fileId").toInt()});
    olds.push_back({o.value("status").toString(), o.value("modName").toString(),
                    o.value("reason").toString(), o.value("fingerprint").toString(),
                    o.value("name").toString(), o.value("kept").toBool(),
                    o.value("markedDone").toBool(), o.value("leftOut").toBool(),
                    o.value("deleted").toBool()});
  }
  std::vector<RevisionFile> after;
  for (const auto& e : m_entries) {
    after.push_back({modOf(e).modId, modOf(e).fileId});
  }
  RevisionDiff diff = diffRevisions(before, after);
  // a mod with no Nexus ids (bundled, external) is the same one by its name in the
  // collection; its files may have changed, so it counts as updated. State files
  // from before that name was kept have only the mod's name in MO2
  const auto unnumbered = [](const RevisionFile& f) {
    return f.modId <= 0 && f.fileId <= 0;
  };
  std::erase_if(diff.removed, [&](int b) {
    const auto it = std::find_if(diff.added.begin(), diff.added.end(), [&](int a) {
      return unnumbered(before[b]) && unnumbered(after[a]) &&
             (olds[b].name.isEmpty()
                  ? olds[b].modName.compare(m_entries[a].modName, Qt::CaseInsensitive) == 0
                  : olds[b].name == modOf(m_entries[a]).name);
    });
    if (it == diff.added.end()) {
      return false;
    }
    diff.changed.emplace_back(b, *it);
    diff.added.erase(it);
    return true;
  });
  const auto installedByUs = [](const Old& o) {
    return o.status == "installed" && !o.kept && o.reason.isEmpty();
  };

  std::vector<int> installed;
  for (const auto& [b, a] : diff.same) {
    Entry& e = m_entries[a];
    if (olds[b].status == "installed") {
      e.status       = Status::Installed;
      e.modName      = olds[b].modName;
      e.keptExisting = olds[b].kept;
      e.markedDone   = olds[b].markedDone;
      e.reason       = olds[b].reason;
      e.fingerprint  = olds[b].fingerprint;
      installed.push_back(a);
    } else if (olds[b].deleted) {
      // noticed before the update: still to be asked about
      e.modName       = olds[b].modName;
      e.deletedByUser = true;
    } else if (olds[b].status == "skipped") {
      e.status  = Status::Skipped;
      e.reason  = olds[b].reason;
      e.leftOut = olds[b].leftOut;
    }
  }
  // renamed or deleted since, as when the same revision is opened again
  QSet<QString> claimed;
  for (const Old& o : olds) {
    if (!o.modName.isEmpty()) {
      claimed.insert(o.modName.toLower());
    }
  }
  followInstalled(installed, std::move(claimed));
  for (const auto& [b, a] : diff.changed) {
    // the new file goes into the same mod: replaced without asking, as updated,
    // while it is still the folder the collection installed. The user's own
    // version in its place is asked about (askAboutExisting)
    if (installedByUs(olds[b]) && !olds[b].modName.isEmpty()) {
      m_entries[a].modName = olds[b].modName;
      const QString now    = folderFingerprint(olds[b].modName);
      if (sameFolder(olds[b].fingerprint, now)) {
        m_approved.insert(olds[b].modName.toLower(), now);
      }
    }
  }
  m_toRemove.clear();
  m_keptNotes.clear();
  for (int b : diff.removed) {
    if (!installedByUs(olds[b]) || olds[b].modName.isEmpty()) {
      continue;
    }
    // still the folder the collection installed: else it is the user's now
    if (sameFolder(olds[b].fingerprint, folderFingerprint(olds[b].modName))) {
      m_toRemove.append(olds[b].modName);
    } else if (m_host.modExists(olds[b].modName)) {
      m_keptNotes.append(olds[b].modName);
    }
  }

  m_updateNote = tr("Update from revision %1: %2 unchanged, %3 updated, %4 new, %5 "
                    "no longer in it.")
                     .arg(m_updateFrom)
                     .arg(diff.same.size())
                     .arg(diff.changed.size())
                     .arg(diff.added.size())
                     .arg(diff.removed.size());
  m_saved = old;
  m_saved.insert("finished", false);
  log::info("collection {}: {}", m_link.slug, m_updateNote);
}

bool CollectionSession::removeDropped()
{
  QStringList present;
  for (const QString& name : m_toRemove) {
    if (m_host.modExists(name)) {
      present.append(name);
    }
  }
  m_toRemove.clear();
  if (present.isEmpty()) {
    return true;
  }

  // the mods folder is the instance's: other profiles may use them
  QStringList elsewhere;
  const QDir profiles(store().profilesPath());
  const QString current = m_host.currentProfileName();
  for (const QString& p : profiles.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
    if (!current.isEmpty() && p.compare(current, Qt::CaseInsensitive) == 0) {
      continue;
    }
    QFile list(profiles.filePath(p + "/modlist.txt"));
    if (!list.open(QIODevice::ReadOnly)) {
      continue;
    }
    // the profile's active mods, once, instead of a scan per removed mod
    QSet<QString> active;
    for (const QString& line : QString::fromUtf8(list.readAll()).split('\n')) {
      const QString trimmed = line.trimmed();
      if (trimmed.startsWith('+')) {
        active.insert(trimmed.mid(1).toLower());
      }
    }
    for (const QString& name : present) {
      if (active.contains(name.toLower())) {
        elsewhere.append(p);
        break;
      }
    }
  }
  QString text =
      tr("%n mod(s) are no longer in this revision. Move them to the Recycle Bin?", "",
         static_cast<int>(present.size())) +
      "\n\n" + present.join('\n');
  if (!elsewhere.isEmpty()) {
    text += "\n\n" + tr("Other profiles use some of them: %1").arg(elsewhere.join(", "));
  }
  const auto answer = m_host.askYesNoCancel(tr("Update the collection"), text);
  if (answer == ICollectionHost::Answer::Cancel) {
    m_toRemove = present;
    return false;
  }
  if (answer == ICollectionHost::Answer::Yes) {
    // the Recycle Bin, never deleted for good
    m_host.removeMods(present);
    m_removedNotes = present;
    m_host.refresh();
  } else {
    m_keptNotes += present;
  }
  saveState();
  return true;
}

void CollectionSession::finalizeFailed(const QString& why)
{
  log::error("collection {}: ordering failed: {}", m_link.slug, why);
  m_finalizing  = false;
  m_loadingText = tr("Ordering the mods failed: %1").arg(why);
  setStage(Stage::Paused);
  saveState();
}

bool CollectionSession::finalizeCanGoOn()
{
  // as installEntry(): still running, and still in the collection's profile.
  // Otherwise nothing is applied; it pauses, and Continue does the ordering again
  const QString current = m_host.currentProfileName();
  const bool otherProfile =
      current.isEmpty() || current.compare(m_profileName, Qt::CaseInsensitive) != 0;
  if (m_stage == Stage::Running && !otherProfile) {
    return true;
  }
  log::debug("collection {}: ordering stopped ({})", m_link.slug,
             otherProfile ? "another profile" : "not running");
  m_finalizing     = false;
  m_conflictsReady = false;
  m_conflictPairs.clear();
  m_loadingText.clear();
  const bool wasRunning = m_stage == Stage::Running;
  if (wasRunning) {
    pause();
  } else {
    saveState();
    emit changed();
  }
  if (wasRunning && otherProfile) {
    // after the callback it may be called from (a refresh's)
    QPointer<CollectionSession> self(this);
    QTimer::singleShot(0, this, [self] {
      if (self) {
        self->m_host.inform(tr("Collection"),
                            tr("Another profile was selected. The collection is paused; "
                               "press Continue to resume it in \"%1\".")
                                .arg(self->m_profileName));
      }
    });
  }
  return false;
}

void CollectionSession::finalize()
{
  if (m_finalizing) {
    return;  // cov-exclude: pumpInstall() doesn't call it while finalizing, and the reading of the folders clears the flag first
  }
  m_finalizing = true;
  setLoading(tr("Ordering the mods…"));

  // the mods that share files, for the grouping: their folders are read on a
  // worker thread, and the ordering goes on when it is done
  if (m_categorySeparators && !m_conflictsReady) {
    std::vector<std::pair<int, QString>> folders;
    for (const auto& e : m_entries) {
      if (e.status != Status::Installed || e.modName.isEmpty()) {
        continue;
      }
      const QString folder = m_host.modPath(e.modName);
      if (!folder.isEmpty()) {
        folders.emplace_back(e.mod, folder);
      }
    }
    auto pairs = std::make_shared<std::vector<std::pair<int, int>>>();
    QThread* worker = QThread::create([folders, pairs] {
      *pairs = sharedFilePairs(folders);
    });
    // freed when it ends, even with the session gone
    connect(worker, &QThread::finished, worker, &QObject::deleteLater);
    m_conflictWorker = worker;
    connect(worker, &QThread::finished, this, [this, pairs] {
      m_conflictPairs  = std::move(*pairs);
      m_conflictsReady = true;
      m_finalizing     = false;
      finalize();
    });
    worker->start();
    return;
  }
  m_conflictsReady = false;

  // the session may have been paused, or the profile changed, meanwhile
  if (!finalizeCanGoOn()) {
    return;
  }

  // the order and the plugins need the whole structure: the deferred rebuild
  // runs with this refresh
  m_host.setDirectoryRefreshDeferred(false);
  try {
    applyModOrder();
    applyFileOverrides();
    m_host.refresh();
  } catch (const std::exception& ex) {
    m_conflictPairs.clear();
    finalizeFailed(QString::fromUtf8(ex.what()));
    return;
  }
  m_conflictPairs.clear();
  m_conflictPairs.shrink_to_fit();

  QPointer<CollectionSession> self(this);
  m_host.onNextRefresh(
      [self] {
        if (!self || !self->finalizeCanGoOn()) {
          return;
        }
        try {
          self->applyPlugins();
          self->applyIniTweaks();
        } catch (const std::exception& ex) {
          self->finalizeFailed(QString::fromUtf8(ex.what()));
          return;
        }
        // files put back meanwhile (Retry failed): the collection goes on
        for (const auto& e : self->m_entries) {
          if (!self->isFinished(e)) {
            self->m_finalizing = false;
            self->m_loadingText.clear();
            self->saveState();
            emit self->changed();
            self->scheduleScan();
            return;
          }
        }
        self->m_finalizing = false;
        self->m_loadingText.clear();
        self->setStage(Stage::Done);
        self->saveState();
        self->flushState();
        // the file lists and patches of installed mods are no longer needed
        for (const auto& e : self->m_entries) {
          if (e.status == Status::Installed) {
            auto& mod = self->m_manifest.mods[e.mod];
            std::vector<FileHash>().swap(mod.hashes);
            std::vector<std::pair<QString, QString>>().swap(mod.patches);
          }
        }
        // once, at the end
        self->m_host.beep();
        emit self->finished();
      });
}

std::vector<std::pair<int, int>>
CollectionSession::sharedFilePairs(const std::vector<std::pair<int, QString>>& folders)
{
  // one index over every file: its path (without case) by a 64-bit hash, to
  // the first mod that has it; the paths two or more mods have keep all of
  // them. No set of strings per mod
  QHash<quint64, int> first;
  QHash<quint64, std::vector<int>> shared;
  for (const auto& [mod, path] : folders) {
    const QDir dir(path);
    QDirIterator walk(path, QDir::Files | QDir::Hidden, QDirIterator::Subdirectories);
    QSet<quint64> own;  // a mod's own repeats count once
    while (walk.hasNext()) {
      // the session going (MO2 closing): no answer is wanted any more
      if (QThread::currentThread()->isInterruptionRequested()) {
        return {};
      }
      const QString relative = dir.relativeFilePath(walk.next()).toLower();
      if (relative == QLatin1String("meta.ini") ||
          relative.endsWith(QLatin1String(".mohidden"))) {
        continue;
      }
      const quint64 key = static_cast<quint64>(qHash(relative, 0x9E3779B97F4A7C15ull));
      if (own.contains(key)) {
        continue;  // cov-exclude: a folder has each path once; only a hash collision repeats a key
      }
      own.insert(key);
      const auto it = first.constFind(key);
      if (it == first.constEnd()) {
        first.insert(key, mod);
      } else {
        auto& owners = shared[key];
        if (owners.empty()) {
          owners.push_back(it.value());
        }
        owners.push_back(mod);
      }
    }
  }

  QSet<quint64> seen;
  std::vector<std::pair<int, int>> pairs;
  for (auto it = shared.cbegin(); it != shared.cend(); ++it) {
    const auto& owners = it.value();
    for (size_t a = 0; a < owners.size(); ++a) {
      for (size_t b = a + 1; b < owners.size(); ++b) {
        const int x = std::min(owners[a], owners[b]);
        const int y = std::max(owners[a], owners[b]);
        if (x == y) {
          continue;  // cov-exclude: a mod is an owner once (its own repeats were dropped)
        }
        const quint64 key = (quint64(quint32(x)) << 32) | quint32(y);
        if (!seen.contains(key)) {
          seen.insert(key);
          pairs.emplace_back(x, y);
        }
      }
    }
  }
  return pairs;
}

namespace
{
// The category files use one UTF-8 line per record, with '|' as a delimiter.
// Cleaning a remote label here could link a different category or add it twice.
bool validCollectionCategory(const QString& name)
{
  return !name.trimmed().isEmpty() && name.isValidUtf16() &&
         !name.contains(QChar::Null) && !name.contains(QLatin1Char('|')) &&
         !name.contains(QLatin1Char('\r')) && !name.contains(QLatin1Char('\n'));
}
}  // namespace

int CollectionSession::categoryFor(const Entry& e,
                                   const QHash<QString, int>& nexusNames) const
{
  const QString curator = modOf(e).category.trimmed();
  const QString nexus   = e.category.trimmed();
  const QString name    = curator.isEmpty() ? nexus : curator;
  const bool nexusSame =
      curator.isEmpty() || curator.compare(nexus, Qt::CaseInsensitive) == 0;
  const int nexusId = nexusSame && e.categoryId > 0 ? e.categoryId : 0;

  // An explicit mapping wins even if several categories share the same name.
  if (nexusId > 0) {
    if (const int id = m_host.categoryOfNexus(nexusId); id > 0) {
      return id;
    }
  }
  // Validate before guessing by name. Check the original Nexus label too,
  // since trimming it can conceal a leading or trailing line break.
  if ((nexusSame && !validCollectionCategory(e.category)) ||
      (!curator.isEmpty() && !validCollectionCategory(modOf(e).category))) {
    return 0;
  }
  const auto key = name.toCaseFolded();
  if (nexusSame && nexusNames.value(key) < 0) {
    return 0;
  }

  // Match a literal name first. As in the category importer, a Nexus "User
  // Interface" may use "UI" only when there isn't a separate Nexus "UI".
  // A negative result means the local name is ambiguous. Don't create a
  // further duplicate or choose one of the existing categories arbitrarily.
  int existing = m_host.categoryByName(name);
  if (existing == 0 && nexusSame && key == QStringLiteral("user interface") &&
      !nexusNames.contains(QStringLiteral("ui"))) {
    existing = m_host.categoryByName(QStringLiteral("UI"));
  }
  if (existing != 0) {
    return std::max(0, existing);
  }

  // a new one, tied to its Nexus category when there is one
  const int id = m_host.addCategory(name, nexus, nexusId);
  if (id > 0 && !m_createdCategories.contains(name)) {
    m_createdCategories.append(name);
  }
  return id > 0 ? id : 0;
}

QString CollectionSession::categorySeparator(const QString& category)
{
  // the one made for this collection before
  const QString known = m_categorySeparatorNames.value(category.toLower()).toString();
  if (!known.isEmpty() && m_host.modExists(known + "_separator")) {
    return known;
  }

  // its name, or with the collection's in front when the user has one already
  QString name = category;
  fixDirectoryName(name);
  if (name.isEmpty() || m_host.modExists(name + "_separator") ||
      m_host.modExists(name)) {
    QString prefixed = QStringLiteral("%1 - %2").arg(m_separatorName.trimmed(), category);
    fixDirectoryName(prefixed);
    name = prefixed;
    for (int n = 2; m_host.modExists(name + "_separator"); ++n) {
      name = QStringLiteral("%1 (%2)").arg(prefixed).arg(n);
    }
  }

  if (!m_host.createMod(name + "_separator", {}, true)) {
    return {};
  }
  m_categorySeparatorNames.insert(category.toLower(), name);
  return name;
}

std::vector<QStringList> CollectionSession::otherProfileModLists() const
{
  // every other profile's modlist.txt, names only, highest priority first
  std::vector<QStringList> result;
  const QString current = m_host.currentProfileName();
  const QDir profiles(store().profilesPath());
  for (const QString& p : profiles.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
    if (!current.isEmpty() && p.compare(current, Qt::CaseInsensitive) == 0) {
      continue;
    }
    QFile file(profiles.filePath(p + "/modlist.txt"));
    if (!file.open(QIODevice::ReadOnly)) {
      continue;
    }
    QStringList lines;
    for (QString line : QString::fromUtf8(file.readAll()).split('\n')) {
      line = line.trimmed();
      if (!line.isEmpty() && !line.startsWith('#')) {
        lines.append(line.mid(1));
      }
    }
    result.push_back(std::move(lines));
  }
  return result;
}

bool CollectionSession::separatorEmptyEverywhere(
    const QString& internalName, const std::vector<QStringList>& otherProfiles) const
{
  // in this profile: no mod between it and the next separator by priority
  const auto rows = m_host.modRows();
  const auto self = std::find_if(rows.begin(), rows.end(), [&internalName](const auto& r) {
    return r.name.compare(internalName, Qt::CaseInsensitive) == 0;
  });
  if (m_host.currentProfileName().isEmpty() || self == rows.end()) {
    return false;  // cov-exclude: the caller has checked that the separator is there, and the profile is the collection's
  }
  const int from = self->priority;
  int until      = INT_MAX;
  std::vector<int> modPriorities;
  for (auto it = rows.begin(); it != rows.end(); ++it) {
    if (it == self || it->automaticPriority) {
      continue;
    }
    if (it->separator) {
      if (it->priority > from) {
        until = std::min(until, it->priority);
      }
    } else {
      modPriorities.push_back(it->priority);
    }
  }
  for (int p : modPriorities) {
    if (p > from && p < until) {
      return false;
    }
  }

  // in every other profile's modlist.txt (highest priority first): no mod
  // line between it and the separator above it
  for (const QStringList& lines : otherProfiles) {
    int at = -1;
    for (int k = 0; k < lines.size(); ++k) {
      if (lines[k].compare(internalName, Qt::CaseInsensitive) == 0) {
        at = k;
        break;
      }
    }
    if (at < 0) {
      continue;
    }
    for (int k = at - 1; k >= 0; --k) {
      if (lines[k].endsWith(QLatin1String("_separator"), Qt::CaseInsensitive)) {
        break;
      }
      return false;  // a mod under it in that profile
    }
  }
  return true;
}

void CollectionSession::applyModOrder()
{
  std::vector<int> mods;
  std::map<int, int> rowOfMod;
  for (int row = 0; row < static_cast<int>(m_entries.size()); ++row) {
    const Entry& e = m_entries[row];
    if (e.status == Status::Installed && !e.modName.isEmpty() &&
        m_host.modExists(e.modName)) {
      mods.push_back(e.mod);
      rowOfMod[e.mod] = row;
    }
  }

  const SortResult sorted = sortModsByRules(m_manifest, mods);
  m_modCycles.clear();
  for (const auto& [a, b] : sorted.broken) {
    m_modCycles.append(QStringLiteral("%1 > %2").arg(m_entries[rowOfMod[a]].modName,
                                                     m_entries[rowOfMod[b]].modName));
  }

  // Settings may have changed since the preview. Keep curator labels on
  // the manifest independent of the current Nexus mapping preference.
  refreshEntryCategories();
  // Repeated files in one category are common. Ignore conflicting ID/name
  // pairs for name-based guesses, without losing explicit local mappings.
  QHash<QString, int> nexusNames;
  QHash<int, QString> nameById;
  for (const Entry& e : m_entries) {
    if (validCollectionCategory(e.category)) {
      const auto key = e.category.trimmed().toCaseFolded();
      int& id = nexusNames[key];
      if (e.categoryId > 0) {
        id = id == 0 || id == e.categoryId ? e.categoryId : -1;
        auto& first = nameById[e.categoryId];
        if (first.isEmpty()) {
          first = key;
        } else if (first != key) {
          id = -1;
          nexusNames[first] = -1;
        }
      }
    }
  }

  // each mod installed here gets its category; the user's own mods (kept as
  // they were, or marked as done) keep theirs. Not part of the order
  std::map<int, QString> groupOf;
  for (int mod : sorted.order) {
    const Entry& e = m_entries[rowOfMod[mod]];
    int category   = 0;
    if (!e.keptExisting && e.reason.isEmpty()) {
      category = categoryFor(e, nexusNames);
      if (category > 0) {
        m_host.setModCategory(e.modName, category);
      }
    } else {
      category = m_host.modPrimaryCategory(e.modName);
    }
    const QString name = category > 0 ? m_host.categoryName(category) : QString();
    groupOf[mod] = name;
  }

  // grouped under a separator per category. Only the rules between mods that
  // share a file count: the others change nothing the game sees
  m_overflowCount = 0;
  GroupResult grouped;
  grouped.order = sorted.order;
  if (m_categorySeparators) {
    // inside a category the collection's own order: phases, then mods[]
    const auto position = [&rowOfMod](int mod) {
      return rowOfMod[mod];
    };
    grouped = groupByCategory(
        sorted,
        [&groupOf](int mod) {
          return groupOf[mod];
        },
        position, &m_conflictPairs);
    // one section only: its separator would say nothing more
    const size_t sectionCount = grouped.groups.size() + (grouped.overflow.empty() ? 0 : 1);
    if (sectionCount < 2) {
      grouped.grouped = false;
      grouped.order   = sorted.order;
    }
  }

  // the separators first, then one refresh, so their indexes exist
  std::vector<std::pair<QString, std::vector<int>>> sections;
  QSet<QString> usedSeparators;
  if (grouped.grouped) {
    for (const auto& [category, members] : grouped.groups) {
      const QString title = category.isEmpty() ? tr("Other") : category;
      sections.push_back({categorySeparator(title), members});
    }
    if (!grouped.overflow.empty()) {
      sections.push_back({categorySeparator(tr("Patches and overrides")), grouped.overflow});
      m_overflowCount = static_cast<int>(grouped.overflow.size());
    }
    for (const auto& section : sections) {
      usedSeparators.insert(section.first.toLower());
    }
    m_host.refresh();
  } else {
    sections.push_back({QString(), grouped.order});
  }

  // category separators this collection made before that this order no
  // longer uses (an earlier run grouped otherwise): removed only when no mod
  // sits under them in any profile, as the mods folder is shared
  if (m_categorySeparators && !usedSeparators.isEmpty()) {
    QStringList unused;
    std::vector<QStringList> otherLists;
    bool otherListsRead = false;
    for (auto it = m_categorySeparatorNames.begin(); it != m_categorySeparatorNames.end();) {
      const QString name = it.value().toString();
      if (usedSeparators.contains(name.toLower())) {
        ++it;
        continue;
      }
      if (!m_host.modExists(name + "_separator")) {
        it = m_categorySeparatorNames.erase(it);  // gone already
        continue;
      }
      if (otherLists.empty() && !otherListsRead) {
        otherLists     = otherProfileModLists();
        otherListsRead = true;
      }
      if (separatorEmptyEverywhere(name + "_separator", otherLists)) {
        unused.append(name + "_separator");
        it = m_categorySeparatorNames.erase(it);
      } else {
        ++it;
      }
    }
    // no refresh here: removeModsForce() forgets the mods (ModInfo's indexes
    // rebuilt) and refreshes the profile's mod status, which is all the order
    // below reads; finalize() refreshes once the order is in place. The
    // directory structure is already being refreshed (the one above)
    if (!unused.isEmpty()) {
      m_host.removeMods(unused);
    }
  }

  // the final order, each moved to the end in turn: the collection's
  // separator, then each section's separator and mods
  QString separator = m_separatorName.trimmed();
  QStringList moving;
  auto add = [this, &moving](const QString& name) {
    if (m_host.modExists(name)) {
      moving.append(name);
    }
  };
  if (fixDirectoryName(separator) && !separator.isEmpty() &&
      m_host.modExists(separator + "_separator")) {
    add(separator + "_separator");
  }

  QStringList names;
  for (const auto& [section, members] : sections) {
    if (!section.isEmpty() && m_host.modExists(section + "_separator")) {
      add(section + "_separator");
    }
    for (int mod : members) {
      const QString& name = m_entries[rowOfMod[mod]].modName;
      add(name);
      names.append(name);
    }
  }
  if (!moving.isEmpty()) {
    m_host.moveModsToEnd(moving);
  }
  m_host.setModsActive(names, true);
  // in the profile's modlist.txt now, not only when the list is next written
  m_host.writeModlistNow();

  // the user's own mods in the collection's order: said in the summary
  m_movedOwn.clear();
  for (int mod : sorted.order) {
    const Entry& e = m_entries[rowOfMod[mod]];
    if (e.keptExisting || !e.reason.isEmpty()) {
      m_movedOwn.append(e.modName);
    }
  }
}

void CollectionSession::applyPlugins()
{
  m_pluginCycles.clear();
  m_offerLoot = false;
  if (!isBethesda()) {
    return;
  }

  for (const auto& p : m_manifest.plugins) {
    if (!m_host.pluginMissing(p.name)) {
      m_host.setPluginEnabled(p.name, p.enabled);
    }
  }

  if (!m_manifest.pluginRules.empty() && !m_manifest.excludePluginRules) {
    QStringList all = m_host.pluginNames();
    std::stable_sort(all.begin(), all.end(), [this](const QString& a, const QString& b) {
      return m_host.pluginPriority(a) < m_host.pluginPriority(b);
    });
    QStringList masters, others;
    for (const QString& p : all) {
      (m_host.pluginIsMaster(p) ? masters : others).append(p);
    }
    QStringList order = sortPluginsByRules(masters, m_manifest.pluginRules, &m_pluginCycles);
    order += sortPluginsByRules(others, m_manifest.pluginRules, &m_pluginCycles);
    m_host.setPluginOrder(order);
  } else {
    m_offerLoot = true;
  }

  m_host.savePluginList();
}

QString CollectionSession::summary() const
{
  QStringList lines;
  // MO2 Revamped: the ones the user marked as done aren't counted as ours
  int markedDone = 0;
  for (const auto& e : m_entries) {
    markedDone += e.status == Status::Installed && e.markedDone ? 1 : 0;
  }
  lines.append(tr("Installed: %1", "summary count")
                   .arg(count(Status::Installed) - markedDone));
  if (markedDone > 0) {
    lines.append(tr("Marked as done by you: %1", "summary count").arg(markedDone));
  }
  lines.append(tr("Skipped: %1", "summary count").arg(count(Status::Skipped)));
  lines.append(tr("Failed: %1", "summary count").arg(count(Status::Failed)));

  QStringList failed, byHand, patched;
  for (const auto& e : m_entries) {
    if (e.status == Status::Failed) {
      failed.append(QStringLiteral("%1: %2").arg(e.modName, e.reason));
    }
    if (e.status == Status::Installed && !modOf(e).choicesJson().isEmpty() &&
        e.presetResult != "applied" && !e.keptExisting) {
      byHand.append(e.modName);
    }
    for (const QString& note : e.notes) {
      patched.append(QStringLiteral("%1: %2").arg(e.modName, note));
    }
  }

  auto section = [&lines](const QString& title, const QStringList& items) {
    if (!items.isEmpty()) {
      lines.append(QString());
      lines.append(title);
      for (const auto& i : items) {
        lines.append(QStringLiteral("  • ") + i);
      }
    }
  };
  section(tr("Not installed:"), failed);
  section(tr("Installer options chosen by hand:"), byHand);
  if (!m_updateNote.isEmpty()) {
    lines.append(QString());
    lines.append(m_updateNote);
  }
  section(tr("Patches and exact file lists:"), patched);
  section(tr("Files that win over the other mods' copies:"), m_overrideNotes);
  section(tr("Categories added to your category list:"), m_createdCategories);
  section(tr("Your own mods, moved and enabled in the collection's order:"), m_movedOwn);
  section(tr("INI tweaks:"), m_iniNotes);
  section(tr("Moved to the Recycle Bin, no longer in the collection:"), m_removedNotes);
  section(tr("Still installed, no longer in the collection:"), m_keptNotes);
  section(tr("Mod order rules dropped to break a loop:"), m_modCycles);
  if (m_overflowCount > 0) {
    lines.append(QString());
    lines.append(tr("%n mod(s) whose order rules cross categories went under \"%1\", "
                    "at the end.",
                    "", m_overflowCount)
                     .arg(tr("Patches and overrides")));
  }
  section(tr("Plugin order rules dropped to break a loop:"), m_pluginCycles);

  return lines.join('\n');
}
