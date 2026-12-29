#include "downloadlogic.h"

#include "bbcode.h"
#include "downloadurl.h"

#include <QCoreApplication>
#include <QDir>
#include <QHttp2Configuration>
#include <QRegularExpression>
#include <QSettings>

#include <log.h>
#include <utility.h>

#include <algorithm>
#include <set>

using namespace MOBase;
using DownloadUrl::withoutQuery;

namespace
{
const char UNFINISHED[] = ".unfinished";
}

namespace DownloadLogic
{

// ---- the .meta file

QDateTime fileCreated(const QFileInfo& fileInfo)
{
  QDateTime created = fileInfo.birthTime();
  if (!created.isValid())
    created = fileInfo.metadataChangeTime();
  if (!created.isValid())
    created = fileInfo.lastModified();
  return created;
}

MetaData readMeta(const QString& filePath)
{
  MetaData m;
  {
    QSettings metaFile(filePath + ".meta", QSettings::IniFormat);
    m.removed       = metaFile.value("removed", false).toBool();
    m.paused        = metaFile.value("paused", false).toBool();
    m.uninstalled   = metaFile.value("uninstalled", false).toBool();
    m.installed     = metaFile.value("installed", false).toBool();
    m.url           = metaFile.value("url", "").toString();
    m.gameName      = metaFile.value("gameName", "").toString();
    m.modID         = metaFile.value("modID", 0).toInt();
    m.fileID        = metaFile.value("fileID", 0).toInt();
    m.name          = metaFile.value("name", "").toString();
    m.modName       = metaFile.value("modName", "").toString();
    m.description   = metaFile.value("description").toString();
    m.version       = metaFile.value("version", "0").toString();
    m.newestVersion = metaFile.value("newestVersion", "0").toString();
    m.category      = metaFile.value("category", 0).toInt();
    m.fileCategory  = metaFile.value("fileCategory", 0).toInt();
    m.repository    = metaFile.value("repository", "Nexus").toString();
    m.userData      = metaFile.value("userData").toMap();
    m.sourceList    = metaFile.value("sourceList").toString().trimmed();
  }

  // the date the list shows and sorts by, as getFileTime() finds it: one look
  // at each file here instead of one per file at the first sort
  m.created = fileCreated(QFileInfo(filePath));
  return m;
}

void setMetaFlags(const QString& metaPath,
                  const std::vector<std::pair<QString, bool>>& flags)
{
  QSettings metaFile(metaPath, QSettings::IniFormat);
  for (const auto& flag : flags) {
    metaFile.setValue(flag.first, flag.second);
  }
}

void writeMeta(const QString& metaPath, const MetaFields& f)
{
  QSettings metaFile(metaPath, QSettings::IniFormat);
  // A metadata-only refresh may not return a new upload time. Keep the
  // previous value only when this is still the same repository file.
  const bool keepTime =
      !f.fileTime.isValid() && f.fileID > 0 && f.modID > 0 &&
      metaFile.value("fileID").toInt() == f.fileID &&
      metaFile.value("modID").toInt() == f.modID &&
      metaFile.value("gameName").toString().compare(f.gameName, Qt::CaseInsensitive) == 0 &&
      metaFile.value("repository", "Nexus").toString().compare(f.repository, Qt::CaseInsensitive) == 0;
  metaFile.setValue("gameName", f.gameName);
  metaFile.setValue("modID", f.modID);
  metaFile.setValue("fileID", f.fileID);
  metaFile.setValue("url", f.urls.join(";"));
  metaFile.setValue("name", f.name);
  metaFile.setValue("description", f.description);
  metaFile.setValue("modName", f.modName);
  metaFile.setValue("version", f.version);
  metaFile.setValue("newestVersion", f.newestVersion);
  if (!keepTime) {
    metaFile.setValue("fileTime", f.fileTime);
  }
  metaFile.setValue("fileCategory", f.fileCategory);
  metaFile.setValue("category", f.category);
  metaFile.setValue("repository", f.repository);
  metaFile.setValue("userData", f.userData);
  metaFile.setValue("installed", f.state == DownloadManager::STATE_INSTALLED);
  metaFile.setValue("uninstalled", f.state == DownloadManager::STATE_UNINSTALLED);
  metaFile.setValue("paused", (f.state == DownloadManager::STATE_PAUSED) ||
                                  (f.state == DownloadManager::STATE_ERROR));
  metaFile.setValue("removed", f.hidden);
}

State stateForKind(DownloadRules::Kind kind)
{
  switch (kind) {
  case DownloadRules::Kind::Paused:
    return DownloadManager::STATE_PAUSED;
  case DownloadRules::Kind::Uninstalled:
    return DownloadManager::STATE_UNINSTALLED;
  case DownloadRules::Kind::Installed:
    return DownloadManager::STATE_INSTALLED;
  case DownloadRules::Kind::Ready:
  default:
    return DownloadManager::STATE_READY;
  }
}

// ---- rows of the list

QString fileTypeString(int fileType)
{
  switch (fileType) {
  case 1:
    return QCoreApplication::translate("DownloadManager", "Main");
  case 2:
    return QCoreApplication::translate("DownloadManager", "Update");
  case 3:
    return QCoreApplication::translate("DownloadManager", "Optional");
  case 4:
    return QCoreApplication::translate("DownloadManager", "Old");
  case 5:
    return QCoreApplication::translate("DownloadManager", "Miscellaneous");
  case 6:
    return QCoreApplication::translate("DownloadManager", "Deleted");
  case 7:
    return QCoreApplication::translate("DownloadManager", "Archived");
  default:
    return QCoreApplication::translate("DownloadManager", "Unknown");
  }
}

bool isInfoIncomplete(bool readOnly, const QString& repository, int fileID, int modID)
{
  // MO2 Revamped: a read-only source's archive can't be queried (its .meta
  // would be written beside it); what its name says is all there is
  if (readOnly) {
    return false;
  }
  if (repository != "Nexus") {
    // other repositories currently don't support re-querying info anyway
    return false;
  }
  return (fileID == 0) || (modID == 0);
}

QString displayName(const QString& plainName, const QString& typeString,
                    const QString& version)
{
  return QString("%1 (%2, v%3)").arg(plainName).arg(typeString).arg(version);
}

std::optional<QString> matchGameByNexusName(const QString& gameName,
                                            const QStringList& games,
                                            const GameLookup& lookup, bool lastWins)
{
  std::optional<QString> found;
  for (auto game : games) {
    const auto gamePlugin = lookup(game);
    if (gamePlugin && gamePlugin->nexusName.compare(gameName, Qt::CaseInsensitive) == 0) {
      found = gamePlugin->shortName;
      if (!lastWins) {
        break;
      }
    }
  }
  return found;
}

std::optional<QString> matchLinkGame(const QString& linkGame, const QStringList& games,
                                     const GameLookup& lookup)
{
  for (auto game : games) {
    const auto gamePlugin = lookup(game);

    // some game plugins give names in validShortNames() that may refer to other
    // plugins, like ttw returning "FalloutNV" and "Fallout3"; if these plugins
    // are not loaded, getGame() might return null
    if (!gamePlugin) {
      // log an error, it's most probably not normal
      log::error("no plugin for game '{}', an antivirus might have deleted it", game);
      continue;
    }

    if (linkGame.compare(gamePlugin->shortName, Qt::CaseInsensitive) == 0 ||
        linkGame.compare(gamePlugin->nexusName, Qt::CaseInsensitive) == 0) {
      return gamePlugin->shortName;
    }
  }
  return std::nullopt;
}

QString linkGameDisplayName(const QString& linkGame, const std::vector<GameNames>& plugins)
{
  QString name = linkGame;
  for (const GameNames& game : plugins) {
    if (linkGame.compare(game.shortName, Qt::CaseInsensitive) == 0 ||
        linkGame.compare(game.nexusName, Qt::CaseInsensitive) == 0) {
      name = game.displayName;
      break;
    }
  }
  return name;
}

int findPending(const QVector<Pending>& pending, const QString& gameShortName, int modID,
                int fileID)
{
  for (int i = 0; i < pending.size(); ++i) {
    const auto& iter = pending[i];
    if (gameShortName.compare(std::get<0>(iter), Qt::CaseInsensitive) == 0 &&
        (std::get<1>(iter) == modID) && (std::get<2>(iter) == fileID)) {
      return i;
    }
  }
  return -1;
}

std::pair<QString, QString> alreadyStartedTexts(const ModRepositoryFileInfo& info,
                                                const QString& downloadFileName)
{
  QString debugStr("download requested is already started (mod %1: %2, file %3: %4)");
  QString infoStr(QCoreApplication::translate(
      "DownloadManager", "There is already a download started for this file.\n\nMod "
                         "%1:\t%2\nFile %3:\t%4"));

  // %1
  debugStr = debugStr.arg(info.modID);
  infoStr  = infoStr.arg(info.modID);

  // %2
  if (!info.name.isEmpty()) {
    debugStr = debugStr.arg(info.name);
    infoStr  = infoStr.arg(info.name);
  } else if (!info.modName.isEmpty()) {
    debugStr = debugStr.arg(info.modName);
    infoStr  = infoStr.arg(info.modName);
  } else {
    debugStr = debugStr.arg(QStringLiteral("<blank>"));
    infoStr  = infoStr.arg(QCoreApplication::translate("DownloadManager", "unknown"));
  }

  // %3
  debugStr = debugStr.arg(info.fileID);
  infoStr  = infoStr.arg(info.fileID);

  // %4
  if (!info.fileName.isEmpty()) {
    debugStr = debugStr.arg(info.fileName);
    infoStr  = infoStr.arg(info.fileName);
  } else if (!downloadFileName.isEmpty()) {
    debugStr = debugStr.arg(downloadFileName);
    infoStr  = infoStr.arg(downloadFileName);
  } else {
    debugStr = debugStr.arg(QStringLiteral("<blank>"));
    infoStr  = infoStr.arg(QCoreApplication::translate("DownloadManager", "unknown"));
  }
  return {debugStr, infoStr};
}

QString alreadyQueuedText(int modID, int fileID)
{
  return QCoreApplication::translate(
             "DownloadManager",
             "There is already a download queued for this file.\n\nMod %1\nFile %2")
      .arg(modID)
      .arg(fileID);
}

// ---- states

PauseAction pauseAction(State state, bool replyRunning)
{
  if (state == DownloadManager::STATE_DOWNLOADING) {
    return replyRunning ? PauseAction::StartPausing : PauseAction::SetPaused;
  }
  if ((state == DownloadManager::STATE_FETCHINGMODINFO) ||
      (state == DownloadManager::STATE_FETCHINGFILEINFO) ||
      (state == DownloadManager::STATE_FETCHINGMODINFO_MD5)) {
    return PauseAction::SetReady;
  }
  return PauseAction::None;
}

bool alreadyComplete(qint64 totalSize, qint64 outputSize, bool hasReply, bool replyFinished,
                     State state)
{
  return totalSize <= outputSize && hasReply && replyFinished &&
         state != DownloadManager::STATE_ERROR;
}

bool isFetching(State state)
{
  return (state < DownloadManager::STATE_CANCELED) ||
         (state == DownloadManager::STATE_FETCHINGFILEINFO) ||
         (state == DownloadManager::STATE_FETCHINGMODINFO) ||
         (state == DownloadManager::STATE_FETCHINGMODINFO_MD5);
}

RemoveVerdict removeVerdict(bool readOnly, State state)
{
  if (readOnly) {
    return RemoveVerdict::ReadOnly;
  }
  if ((state == DownloadManager::STATE_STARTED) ||
      (state == DownloadManager::STATE_DOWNLOADING)) {
    return RemoveVerdict::Active;
  }
  return RemoveVerdict::Ok;
}

QString removalPath(const QString& outputDirectory, const QString& fileName, State state,
                    const QString& outputFileName)
{
  QString filePath = outputDirectory + "/" + fileName;
  if ((state == DownloadManager::STATE_PAUSED) || (state == DownloadManager::STATE_ERROR)) {
    filePath = outputFileName;
  }
  return filePath;
}

std::vector<unsigned int> chosenForRemoval(int index,
                                           const std::vector<ListedDownload>& downloads)
{
  bool removeAll                           = (index == -1);
  DownloadManager::DownloadState removeState =
      (index == -2 ? DownloadManager::STATE_INSTALLED : DownloadManager::STATE_UNINSTALLED);

  std::vector<unsigned int> chosen;
  for (const auto& info : downloads) {
    if ((removeAll && (info.state >= DownloadManager::STATE_READY)) ||
        (removeState == info.state)) {
      chosen.push_back(info.id);
    }
  }
  return chosen;
}

// ---- the list in the downloads folder

std::vector<std::wstring> nameFilters(const QStringList& supportedExtensions)
{
  std::vector<std::wstring> nameFilters;
  for (const auto& extension : supportedExtensions) {
    nameFilters.push_back(L"." + extension.toLower().toStdWString());
  }

  nameFilters.push_back(QString(UNFINISHED).toLower().toStdWString());
  return nameFilters;
}

QStringList orphanedMetaFiles(const QString& directory)
{
  QDir dir(directory);

  // find orphaned meta files and delete them (sounds cruel but it's better for
  // everyone)
  QStringList orphans;
  QStringList metaFiles = dir.entryList(QStringList() << "*.meta");
  foreach (const QString& metaFile, metaFiles) {
    QString baseFile = metaFile.left(metaFile.length() - 5);
    if (!QFile::exists(dir.absoluteFilePath(baseFile))) {
      orphans.append(dir.absoluteFilePath(metaFile));
    }
  }
  return orphans;
}

std::set<std::wstring> namesWithoutUnfinished(const std::set<std::wstring>& seen)
{
  std::set<std::wstring> listed = seen;
  const std::wstring unfinished = QString(UNFINISHED).toLower().toStdWString();
  for (const auto& name : seen) {
    if (name.size() > unfinished.size() && name.ends_with(unfinished)) {
      listed.insert(name.substr(0, name.size() - unfinished.size()));
    }
  }
  return listed;
}

NexusName parseNexusName(const QString& base)
{
  // Nexus' file names: <name>-<mod id>-<version>-<upload time>
  static const QRegularExpression nexusName(
      QStringLiteral("^(.+?)-(\\d+)-(.+)-(\\d{9,11})$"));
  const auto match = nexusName.match(base);
  NexusName r;
  r.matched = match.hasMatch();
  r.name    = match.hasMatch() ? match.captured(1) : base;
  r.modID   = match.hasMatch() ? match.captured(2).toInt() : 0;
  if (match.hasMatch()) {
    r.version = match.captured(3).replace(QLatin1Char('-'), QLatin1Char('.'));
  }
  return r;
}

QDateTime fromFileTime(FILETIME time)
{
  ULARGE_INTEGER t;
  t.LowPart  = time.dwLowDateTime;
  t.HighPart = time.dwHighDateTime;
  return QDateTime::fromMSecsSinceEpoch(static_cast<qint64>(t.QuadPart / 10000) -
                                        11644473600000LL);
}

// ---- requests

QNetworkRequest downloadRequest(const QUrl& url, const QVariant& userAgent)
{
  QHttp2Configuration h2Conf;
  h2Conf.setSessionReceiveWindowSize(16777215);  // 16 MiB, based on Chrome and Firefox values
  h2Conf.setStreamReceiveWindowSize(16777215);
  QNetworkRequest request(url);
  request.setHeader(QNetworkRequest::UserAgentHeader, userAgent);
  request.setAttribute(QNetworkRequest::CacheSaveControlAttribute, false);
  request.setAttribute(QNetworkRequest::CacheLoadControlAttribute,
                       QNetworkRequest::AlwaysNetwork);
  request.setHttp2Configuration(h2Conf);
  return request;
}

void addResumeHeaders(QNetworkRequest& request, bool afterError, qint64 resumePos)
{
  // MO2 Revamped: an automatic retry goes over HTTP/1.1, a connection of its
  // own: replies that end empty or short come from a shared HTTP/2 one
  // that broke (many downloads from one server at once, as a collection)
  if (afterError) {
    request.setAttribute(QNetworkRequest::Http2AllowedAttribute, false);
  }
  QByteArray rangeHeader = "bytes=" + QByteArray::number(resumePos) + "-";
  request.setRawHeader("Range", rangeHeader);
}

bool isWebAddress(const QUrl& url)
{
  const QString scheme = url.scheme().toLower();
  return (scheme == "http" || scheme == "https") && !url.host().isEmpty();
}

std::optional<QString> firstNonWebScheme(const QStringList& urls)
{
  for (const QString& url : urls) {
    const QUrl u(url);
    if (!isWebAddress(u)) {
      const QString scheme = u.scheme().toLower();
      return scheme.isEmpty() ? QString("?") : scheme;
    }
  }
  return std::nullopt;
}

ResumePlan planResume(const QStringList& urls, int currentUrl, bool errorState)
{
  ResumePlan plan;
  plan.currentUrl = currentUrl;
  if ((urls.size() == 0) || ((urls.size() == 1) && (urls[0].size() == 0))) {
    plan.kind = ResumeKind::NoUrls;
    return plan;
  }
  if (errorState) {
    plan.currentUrl = (plan.currentUrl + 1) % urls.count();
  }
  QUrl resumeUrl = QUrl::fromEncoded(urls[plan.currentUrl].toUtf8());
  // the download's next address when this one isn't a web address
  for (int tries = 1; !isWebAddress(resumeUrl) && tries < urls.count(); ++tries) {
    plan.currentUrl = (plan.currentUrl + 1) % urls.count();
    resumeUrl       = QUrl::fromEncoded(urls[plan.currentUrl].toUtf8());
  }
  plan.url  = resumeUrl;
  plan.kind = isWebAddress(resumeUrl) ? ResumeKind::Web : ResumeKind::NotWeb;
  return plan;
}

// ---- progress and stalls

int progressPercent(qint64 resumePos, qint64 bytesReceived, qint64 bytesTotal)
{
  // MO2 Revamped: a server that gives no length makes Qt report a total of -1
  // (a negative or over-100 percentage, a division by zero on a resume at 1 byte)
  if (bytesTotal < 0 || resumePos + bytesTotal <= 0) {
    return 0;
  }
  return ((resumePos + bytesReceived) * 100) / (resumePos + bytesTotal);
}

double speedOf(double meanBytes, double meanMs)
{
  return meanBytes / (meanMs / 1000.0);
}

qint64 remainingMs(double speed, qint64 bytesTotal, qint64 bytesReceived)
{
  // no time left to show when the length is unknown (a total under what came in)
  return speed > 0 && bytesTotal >= bytesReceived
             ? static_cast<qint64>((bytesTotal - bytesReceived) / speed * 1000)
             : 0;
}

bool progressShown(int oldPercent, int newPercent, qint64 elapsed, qint64 shownAt)
{
  return newPercent != oldPercent || elapsed - shownAt >= 250;
}

QString progressText(int percent, double speed, qint64 remaining)
{
  return QCoreApplication::translate("DownloadManager", "%1% - %2 - ~%3")
      .arg(percent)
      .arg(MOBase::localizedByteSpeed(speed))
      .arg(MOBase::localizedTimeRemaining(remaining));
}

std::vector<StallVerdict> checkStalled(const std::vector<StallEntry>& entries)
{
  std::vector<StallVerdict> verdicts(entries.size());
  for (std::size_t i = 0; i < entries.size(); ++i) {
    const StallEntry& info = entries[i];
    if (!info.receiving) {
      continue;
    }
    // a reply without an answer yet may only be waiting for a connection: Qt
    // opens a few per server (6 over HTTP/1.1) and queues the rest. While
    // another download from that server is getting data it is in that queue,
    // and its clock starts again; a server that answers nobody still times out
    if (!info.hasHeaders) {
      bool queued = false;
      for (std::size_t j = 0; j < entries.size(); ++j) {
        const StallEntry& other = entries[j];
        if (j != i && other.receiving && other.hasHeaders &&
            other.host.compare(info.host, Qt::CaseInsensitive) == 0 &&
            other.elapsed - other.lastDataAt < StallLimit) {
          queued = true;
          break;
        }
      }
      if (queued) {
        verdicts[i].action = StallAction::Restart;
        continue;
      }
    }
    const qint64 quiet = info.elapsed - info.lastDataAt;
    if (quiet >= StallLimit) {
      verdicts[i].action = StallAction::Stop;
      verdicts[i].quiet  = quiet;
    }
  }
  return verdicts;
}

// ---- Nexus' answers

QString alternativeLocalName(const QString& fileName)
{
  // MO sometimes prepends <digit>_ to the filename in case of duplicate downloads.
  // this may muck up the file name comparison
  QString alternativeLocalName = fileName;

  QRegularExpression expression("^\\d+_(.*)$");
  auto match = expression.match(alternativeLocalName);
  if (match.hasMatch()) {
    alternativeLocalName = match.captured(1);
  }
  return alternativeLocalName;
}

int findRemoteFile(const QVariantList& files, const QString& remoteFileName,
                   const QString& fileNameOfDownload, const QString& alternativeName)
{
  int index = 0;
  for (QVariant file : files) {
    QVariantMap fileInfo    = file.toMap();
    QString fileName        = fileInfo["file_name"].toString();
    QString fileNameVariant = fileName.mid(0).replace(' ', '_');
    if ((fileName == remoteFileName) || (fileNameVariant == remoteFileName) ||
        (fileName == fileNameOfDownload) || (fileNameVariant == fileNameOfDownload) ||
        (fileName == alternativeName) || (fileNameVariant == alternativeName)) {
      return index;
    }
    ++index;
  }
  return -1;
}

void applyMatchedFile(ModRepositoryFileInfo& info, const QVariantMap& fileInfo)
{
  info.name = fileInfo["name"].toString();
  info.version.parse(fileInfo["version"].toString());
  if (!info.version.isValid()) {
    info.version = info.newestVersion;
  }
  info.fileCategory = fileInfo["category_id"].toInt();
  info.fileTime =
      QDateTime::fromSecsSinceEpoch(fileInfo["uploaded_timestamp"].toLongLong());
  info.fileID      = fileInfo["file_id"].toInt();
  info.fileName    = fileInfo["file_name"].toString();
  info.description = BBCode::convertToHTML(fileInfo["description"].toString());
}

void applyChosenFile(ModRepositoryFileInfo& info, const QVariantMap& fileInfo)
{
  info.name = fileInfo["name"].toString();
  info.version.parse(fileInfo["version"].toString());
  info.fileCategory = fileInfo["category_id"].toInt();
  info.fileID       = fileInfo["file_id"].toInt();
}

std::vector<FileChoice> choosableFiles(QVariantList files)
{
  std::sort(files.begin(), files.end(), [](const QVariant& lhs, const QVariant& rhs) {
    return lhs.toMap()["uploaded_timestamp"].toInt() >
           rhs.toMap()["uploaded_timestamp"].toInt();
  });
  std::vector<FileChoice> choices;
  for (QVariant file : files) {
    QVariantMap fileInfo = file.toMap();
    if (fileInfo["category_id"].toInt() != FileRemoved &&
        fileInfo["category_id"].toInt() != FileArchived)
      choices.push_back({fileInfo["file_name"].toString(), file});
  }
  return choices;
}

void applyDescription(ModRepositoryFileInfo& info, const QVariantMap& result,
                      const std::function<QString(const QString&)>& htmlToPlainText)
{
  info.categoryID = result["category_id"].toInt();
  info.modName    = htmlToPlainText(result["name"].toString().trimmed());
}

void applyFileInfoResult(ModRepositoryFileInfo& info, const QVariantMap& result)
{
  info.name = result["name"].toString();
  info.version.parse(result["version"].toString());
  if (!info.version.isValid()) {
    info.version = info.newestVersion;
  }
  info.fileName     = result["file_name"].toString();
  info.fileCategory = result["category_id"].toInt();
  info.fileTime = QDateTime::fromSecsSinceEpoch(result["uploaded_timestamp"].toLongLong());
  info.description = BBCode::convertToHTML(result["description"].toString());

  info.repository = "Nexus";
}

int chooseMd5Result(const QVariantList& resultlist, const QString& fileName)
{
  // MO2 Revamped: no result at all goes the old way below too (by name)
  int chosenIdx = resultlist.count() == 1 ? 0 : -1;

  // Look for the exact file name
  if (chosenIdx < 0) {
    for (int i = 0; i < resultlist.count(); i++) {
      auto results     = resultlist[i].toMap();
      auto fileDetails = results["file_details"].toMap();

      if (fileDetails["file_name"].toString().compare(fileName, Qt::CaseInsensitive) == 0) {
        if (chosenIdx < 0) {
          chosenIdx = i;  // intentional to not break in order to check other results
        } else {
          log::debug("Multiple files with same name found during MD5 search.");
          chosenIdx = -1;
          break;
        }
      }
    }
  }

  // Look for the only active one
  if (chosenIdx < 0) {
    for (int i = 0; i < resultlist.count(); i++) {
      auto results     = resultlist[i].toMap();
      auto fileDetails = results["file_details"].toMap();

      if (fileDetails["category_id"].toInt() != FileRemoved &&
          fileDetails["category_id"].toInt() != FileArchived) {
        if (chosenIdx < 0) {
          chosenIdx = i;  // intentional to not break in order to check other results
        } else {
          log::debug("Multiple active files found during MD5 search.");
          chosenIdx = -1;
          break;
        }
      }
    }
  }
  return chosenIdx;
}

Md5Applied applyMd5Result(ModRepositoryFileInfo& info, const QVariantMap& results,
                          const QString& gameShortName)
{
  auto fileDetails = results["file_details"].toMap();
  auto modDetails  = results["mod"].toMap();

  info.name        = fileDetails["name"].toString();
  info.fileID      = fileDetails["file_id"].toInt();
  info.description = BBCode::convertToHTML(fileDetails["description"].toString());
  info.version.parse(fileDetails["version"].toString());
  if (!info.version.isValid())
    info.version.parse(fileDetails["mod_version"].toString());
  info.fileCategory = fileDetails["category_id"].toInt();

  info.modID      = modDetails["mod_id"].toInt();
  info.modName    = modDetails["name"].toString();
  info.categoryID = modDetails["category_id"].toInt();

  info.gameName = gameShortName;

  // If the file description is not present, send another query to get it
  Md5Applied applied;
  if (!fileDetails["description"].isValid()) {
    applied.remoteFileName     = fileDetails["file_name"].toString();
    applied.descriptionMissing = true;
  }
  return applied;
}

namespace
{
int evaluateFileInfoMap(const QVariantMap& map, const ServerList::container& preferredServers)
{
  int preference  = 0;
  bool found      = false;
  const auto name = map["short_name"].toString();

  for (const auto& server : preferredServers) {
    if (server.name() == name) {
      preference = server.preferred();
      found      = true;
      break;
    }
  }

  if (!found) {
    return 0;
  }

  return 100 + preference * 20;
}

// sort function to sort by best download server
bool serverByPreference(const ServerList::container& preferredServers, const QVariant& LHS,
                        const QVariant& RHS)
{
  const auto a = evaluateFileInfoMap(LHS.toMap(), preferredServers);
  const auto b = evaluateFileInfoMap(RHS.toMap(), preferredServers);
  return (a > b);
}
}  // namespace

void sortServers(QVariantList& servers, const ServerList::container& preferred)
{
  std::sort(servers.begin(), servers.end(), [&preferred](const QVariant& a, const QVariant& b) {
    return serverByPreference(preferred, a, b);
  });
}

QStringList httpsLinks(const QVariantList& resultList)
{
  QStringList URLs;

  foreach (const QVariant& server, resultList) {
    // MO2 Revamped: Nexus' CDN links are https; anything else in the answer
    // (a file:// or \\server address) is never opened
    const QString uri = server.toMap()["URI"].toString();
    const QUrl url(uri);
    if (url.scheme().compare("https", Qt::CaseInsensitive) != 0 || url.host().isEmpty()) {
      log::warn("download link from Nexus ignored, not https: '{}'",
                url.scheme().isEmpty() ? QString("?") : url.scheme());
      continue;
    }
    URLs.append(uri);
  }
  return URLs;
}

int findResumable(const std::vector<ResumableDownload>& downloads, int modID, int fileID,
                  const QString& infoGameName, const QString& gameName)
{
  for (std::size_t i = 0; i < downloads.size(); ++i) {
    const ResumableDownload& download = downloads[i];
    if (download.modID != modID || download.fileID != fileID ||
        (download.gameName.compare(infoGameName, Qt::CaseInsensitive) != 0 &&
         download.gameName.compare(gameName, Qt::CaseInsensitive) != 0) ||
        download.state >= DownloadManager::STATE_FETCHINGMODINFO ||
        download.state == DownloadManager::STATE_CANCELING ||
        download.state == DownloadManager::STATE_CANCELED) {
      continue;
    }
    return static_cast<int>(i);
  }
  return -1;
}

FailureReport requestFailureReport(bool linkRequest, int errorCode)
{
  if (linkRequest && (errorCode == 403 || errorCode == 410)) {
    return FailureReport::Refused;
  } else if (linkRequest && errorCode == QNetworkReply::ContentOperationNotPermittedError) {
    return FailureReport::AsGiven;
  }
  return FailureReport::Failed;
}

RequestFailed requestFailedAction(State state, int gamesToQuery, int downloadModID,
                                  int failedModID)
{
  // MD5 searches continue until all possible games are done
  if (state == DownloadManager::STATE_FETCHINGMODINFO_MD5) {
    if (gamesToQuery >= 2) {
      return RequestFailed::NextGame;
    } else {
      return RequestFailed::QueryByName;
    }
  }

  if (downloadModID == failedModID) {
    if (state < DownloadManager::STATE_FETCHINGMODINFO) {
      return RequestFailed::Remove;
    } else {
      return RequestFailed::Ready;
    }
  }
  return RequestFailed::None;
}

// ---- how a reply ended

Failure describeFailure(bool replyNoError, bool shortRead, bool stalled, int status,
                        const QString& errorStringWithoutQuery, int errorCode)
{
  Failure f;
  f.text = QString("%1 (%2)").arg(errorStringWithoutQuery).arg(errorCode);
  if (replyNoError) {
    // Qt's "Unknown error (0)" says nothing
    f.text = shortRead
                 ? QCoreApplication::translate(
                       "DownloadManager", "the connection ended before the whole file came")
                 : QCoreApplication::translate("DownloadManager", "the server sent no data");
  }
  f.logged = f.text;
  // MO2 Revamped: kept for the row's tool tip, in words where Qt has none
  if (stalled) {
    f.text      = QCoreApplication::translate("DownloadManager",
                                              "the server stopped sending data");
    f.lastError = f.text;
  } else if (status == 416) {
    f.lastError = QCoreApplication::translate("DownloadManager",
                                              "the server refused to continue the download");
  } else {
    f.lastError = f.text;
  }
  return f;
}

bool isNexusHost(const QString& host)
{
  return host.endsWith("nexusmods.com", Qt::CaseInsensitive) ||
         host.endsWith("nexus-cdn.com", Qt::CaseInsensitive);
}

QString linkRefusedText(bool nexusServer)
{
  if (nexusServer) {
    return QCoreApplication::translate(
        "DownloadManager",
        "Nexus refused the download link (it may have expired). Click the download on "
        "Nexus again.");
  }
  return QCoreApplication::translate(
      "DownloadManager", "The server refused the download link (it may have expired).");
}

std::optional<ServerSpeed> serverSpeed(const QVariantList& downloadMap, const QString& url,
                                       qint64 elapsedSeconds, qint64 totalSize,
                                       qint64 preResumeSize)
{
  foreach (const QVariant& server, downloadMap) {
    QVariantMap serverMap = server.toMap();
    if (serverMap["URI"].toString() == url) {
      if (elapsedSeconds > 5) {
        return ServerSpeed{serverMap["short_name"].toString(),
                           (totalSize - preResumeSize) / elapsedSeconds};
      }  // no division by zero please! Also, if the download is shorter than a
         // few seconds, the result is way to inprecise
      break;
    }
  }
  return std::nullopt;
}

// ---- the end of a reply

FinishFlags finishFlags(State state, bool writeFailed, bool linkRefused, bool webPage)
{
  FinishFlags f;
  // MO2 Revamped: one already canceled (its reply aborted) is no error either;
  // with nothing written yet it was taken for a failed download and retried
  f.canceling = state == DownloadManager::STATE_CANCELING ||
                state == DownloadManager::STATE_CANCELED;
  // writeData() tells about its own failed write before it pauses
  f.tellWriteFailed = writeFailed && !f.canceling && state != DownloadManager::STATE_PAUSING;
  f.tellLinkRefused = linkRefused && !f.canceling;
  f.tellWebPage     = webPage && !linkRefused && !f.canceling;
  f.pauseFirst      = (writeFailed || linkRefused || webPage) && !f.canceling;
  return f;
}

bool endCanFail(State state, bool canceling)
{
  return !canceling && state != DownloadManager::STATE_PAUSING &&
         state != DownloadManager::STATE_PAUSED;
}

FinishPath finishPath(State state)
{
  if (state == DownloadManager::STATE_CANCELED) {
    return FinishPath::Cancel;
  }
  if (state == DownloadManager::STATE_PAUSED || state == DownloadManager::STATE_ERROR ||
      state == DownloadManager::STATE_PAUSING) {
    return FinishPath::Pause;
  }
  return FinishPath::Complete;
}

bool outOfRetries(bool error, int triesLeft)
{
  return error && triesLeft == 0;
}

bool willRetry(bool error, int triesLeft)
{
  return (triesLeft > 0) && error;
}

// ---- renaming

QString renameTarget(QString newName, State state)
{
  if (state < DownloadManager::STATE_FETCHINGMODINFO) {
    newName.append(UNFINISHED);
  }
  return newName;
}

bool renameMetaFile(const QString& oldMetaPath, const QString& newName)
{
  QFile metaFile(oldMetaPath);
  if (!oldMetaPath.isEmpty() && metaFile.exists() &&
      oldMetaPath.compare(newName + ".meta", Qt::CaseInsensitive) != 0) {
    return metaFile.rename(newName.mid(0).append(".meta"));
  }
  return false;
}

// ---- finding downloads

int indexByName(const std::vector<ArchiveEntry>& entries, const QString& fileName)
{
  for (std::size_t i = 0; i < entries.size(); ++i) {
    if (entries[i].fileName == fileName) {
      return static_cast<int>(i);
    }
  }
  return -1;
}

int indexByArchive(const std::vector<ArchiveEntry>& entries, const QString& archivePath)
{
  if (archivePath.isEmpty()) {
    return -1;
  }
  const QString wanted = QDir::fromNativeSeparators(archivePath);
  for (std::size_t i = 0; i < entries.size(); ++i) {
    if (QDir::fromNativeSeparators(entries[i].outputFileName)
            .compare(wanted, Qt::CaseInsensitive) == 0) {
      return static_cast<int>(i);
    }
  }
  return -1;
}

int indexByArchivePath(const std::vector<ArchiveEntry>& entries,
                       const QString& outputDirectory, const QString& path)
{
  const QFileInfo file(path);
  if (!file.isAbsolute()) {
    return indexByName(entries, path);
  }

  const QString fullPath = QDir::fromNativeSeparators(file.absoluteFilePath());
  const QString folder   = QDir::fromNativeSeparators(outputDirectory);
  if (QDir::fromNativeSeparators(file.absolutePath()).compare(folder, Qt::CaseInsensitive) !=
      0) {
    // MO2 Revamped: a read-only source's archive, found by its full path
    for (std::size_t i = 0; i < entries.size(); ++i) {
      if (entries[i].readOnly &&
          entries[i].outputFileName.compare(fullPath, Qt::CaseInsensitive) == 0) {
        return static_cast<int>(i);
      }
    }
    return -1;
  }

  for (std::size_t i = 0; i < entries.size(); ++i) {
    if (QDir::fromNativeSeparators(QFileInfo(entries[i].outputFileName).absoluteFilePath())
            .compare(fullPath, Qt::CaseInsensitive) == 0) {
      return static_cast<int>(i);
    }
  }
  return indexByName(entries, file.fileName());
}

}  // namespace DownloadLogic
