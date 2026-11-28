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

#include "nexusinterface.h"

#include "bbcode.h"
#include "iplugingame.h"
#include "nexusoauth.h"
#include "nexusoauthcore.h"
#include "nxmaccessmanager.h"
#include "selectiondialog.h"
#include "selfupdater.h"
#include "settings.h"
#include "shared/util.h"
#include <log.h>
#include <moassert.h>
#include <utility.h>

#include <QApplication>
#include <QDateTime>
#include <QJsonDocument>
#include <QNetworkCookieJar>
#include <QRegularExpression>

#include <memory>
#include <regex>
#include <vector>

using namespace MOBase;
using namespace MOShared;

// MO2 Revamped: a download link's query carries its key (?key=...&expires=...);
// it stays out of the log and the messages. Also used on errorString(), which
// quotes the url
static QString withoutQuery(QString text)
{
  static const QRegularExpression query(R"(\?[^\s"']*)");
  return text.replace(query, QString());
}

void throttledWarning(const APIUserAccount& user)
{
  log::error("You have fewer than {} requests remaining ({}). Only downloads and "
             "login validation are being allowed.",
             APIUserAccount::ThrottleThreshold, user.remainingRequests());
}

NexusBridge::NexusBridge(PluginContainer* pluginContainer, const QString& subModule)
    : m_Interface(&NexusInterface::instance()), m_SubModule(subModule)
{}

void NexusBridge::requestDescription(QString gameName, int modID, QVariant userData)
{
  m_RequestIDs.insert(
      m_Interface->requestDescription(gameName, modID, this, userData, m_SubModule));
}

void NexusBridge::requestFiles(QString gameName, int modID, QVariant userData)
{
  m_RequestIDs.insert(
      m_Interface->requestFiles(gameName, modID, this, userData, m_SubModule));
}

void NexusBridge::requestFileInfo(QString gameName, int modID, int fileID,
                                  QVariant userData)
{
  m_RequestIDs.insert(m_Interface->requestFileInfo(gameName, modID, fileID, this,
                                                   userData, m_SubModule));
}

void NexusBridge::requestDownloadURL(QString gameName, int modID, int fileID,
                                     QVariant userData)
{
  m_RequestIDs.insert(m_Interface->requestDownloadURL(gameName, modID, fileID, this,
                                                      userData, m_SubModule));
}

void NexusBridge::requestToggleEndorsement(QString gameName, int modID,
                                           QString modVersion, bool endorse,
                                           QVariant userData)
{
  m_RequestIDs.insert(m_Interface->requestToggleEndorsement(
      gameName, modID, modVersion, endorse, this, userData, m_SubModule));
}

void NexusBridge::requestToggleTracking(QString gameName, int modID, bool track,
                                        QVariant userData)
{
  m_RequestIDs.insert(m_Interface->requestToggleTracking(gameName, modID, track, this,
                                                         userData, m_SubModule));
}

void NexusBridge::requestGameInfo(QString gameName, QVariant userData)
{
  m_RequestIDs.insert(
      m_Interface->requestGameInfo(gameName, this, userData, m_SubModule));
}

void NexusBridge::nxmDescriptionAvailable(QString gameName, int modID,
                                          QVariant userData, QVariant resultData,
                                          int requestID)
{
  std::set<int>::iterator iter = m_RequestIDs.find(requestID);
  if (iter != m_RequestIDs.end()) {
    m_RequestIDs.erase(iter);

    emit descriptionAvailable(gameName, modID, userData, resultData);
  }
}

void NexusBridge::nxmFilesAvailable(QString gameName, int modID, QVariant userData,
                                    QVariant resultData, int requestID)
{
  std::set<int>::iterator iter = m_RequestIDs.find(requestID);
  if (iter != m_RequestIDs.end()) {
    m_RequestIDs.erase(iter);

    QList<ModRepositoryFileInfo*> fileInfoList;
    // MO2 Revamped: the infos live until the signal has been handled; the list
    // held the address of one loop-local object, gone (and reused) each turn
    std::vector<std::unique_ptr<ModRepositoryFileInfo>> fileInfos;

    QVariantMap resultInfo = resultData.toMap();
    QList resultList       = resultInfo["files"].toList();

    for (const QVariant& file : resultList) {
      auto temp            = std::make_unique<ModRepositoryFileInfo>();
      QVariantMap fileInfo = file.toMap();
      temp->uri            = fileInfo["file_name"].toString();
      temp->name           = fileInfo["name"].toString();
      temp->description    = BBCode::convertToHTML(fileInfo["description"].toString());
      temp->version        = VersionInfo(fileInfo["version"].toString());
      temp->categoryID     = fileInfo["category_id"].toInt();
      temp->fileID         = fileInfo["file_id"].toInt();
      temp->fileSize       = fileInfo["size"].toInt();
      fileInfoList.append(temp.get());
      fileInfos.push_back(std::move(temp));
    }

    emit filesAvailable(gameName, modID, userData, fileInfoList);
  }
}

void NexusBridge::nxmFileInfoAvailable(QString gameName, int modID, int fileID,
                                       QVariant userData, QVariant resultData,
                                       int requestID)
{
  std::set<int>::iterator iter = m_RequestIDs.find(requestID);
  if (iter != m_RequestIDs.end()) {
    m_RequestIDs.erase(iter);
    emit fileInfoAvailable(gameName, modID, fileID, userData, resultData);
  }
}

void NexusBridge::nxmDownloadURLsAvailable(QString gameName, int modID, int fileID,
                                           QVariant userData, QVariant resultData,
                                           int requestID)
{
  std::set<int>::iterator iter = m_RequestIDs.find(requestID);
  if (iter != m_RequestIDs.end()) {
    m_RequestIDs.erase(iter);
    emit downloadURLsAvailable(gameName, modID, fileID, userData, resultData);
  }
}

void NexusBridge::nxmEndorsementsAvailable(QVariant userData, QVariant resultData,
                                           int requestID)
{
  std::set<int>::iterator iter = m_RequestIDs.find(requestID);
  if (iter != m_RequestIDs.end()) {
    m_RequestIDs.erase(iter);
    emit endorsementsAvailable(userData, resultData);
  }
}

void NexusBridge::nxmEndorsementToggled(QString gameName, int modID, QVariant userData,
                                        QVariant resultData, int requestID)
{
  std::set<int>::iterator iter = m_RequestIDs.find(requestID);
  if (iter != m_RequestIDs.end()) {
    m_RequestIDs.erase(iter);
    emit endorsementToggled(gameName, modID, userData, resultData);
  }
}

void NexusBridge::nxmTrackedModsAvailable(QVariant userData, QVariant resultData,
                                          int requestID)
{
  std::set<int>::iterator iter = m_RequestIDs.find(requestID);
  if (iter != m_RequestIDs.end()) {
    m_RequestIDs.erase(iter);
    emit trackedModsAvailable(userData, resultData);
  }
}

void NexusBridge::nxmTrackingToggled(QString gameName, int modID, QVariant userData,
                                     bool tracked, int requestID)
{
  std::set<int>::iterator iter = m_RequestIDs.find(requestID);
  if (iter != m_RequestIDs.end()) {
    m_RequestIDs.erase(iter);
    emit trackingToggled(gameName, modID, userData, tracked);
  }
}

void NexusBridge::nxmGameInfoAvailable(QString gameName, QVariant userData,
                                       QVariant resultData, int requestID)
{
  std::set<int>::iterator iter = m_RequestIDs.find(requestID);
  if (iter != m_RequestIDs.end()) {
    m_RequestIDs.erase(iter);
    emit gameInfoAvailable(gameName, userData, resultData);
  }
}

void NexusBridge::nxmRequestFailed(QString gameName, int modID, int fileID,
                                   QVariant userData, int requestID, int errorCode,
                                   const QString& errorMessage)
{
  std::set<int>::iterator iter = m_RequestIDs.find(requestID);
  if (iter != m_RequestIDs.end()) {
    m_RequestIDs.erase(iter);
    emit requestFailed(gameName, modID, fileID, userData, errorCode, errorMessage);
  }
}

QAtomicInt NexusInterface::NXMRequestInfo::s_NextID(0);

namespace
{
// the refusal codes Nexus sends in "message": the ones its own client (Vortex)
// knows for endorsements, and the "already" ones, taken as they are named
const char* const KnownProblemCodes[] = {
    "IS_OWN_MOD",       "IS_OWN_CONTENT",    "NOT_DOWNLOADED_MOD", "TOO_SOON_AFTER_DOWNLOAD",
    "ALREADY_ENDORSED", "ALREADY_ABSTAINED", "UNAUTHORIZED"};
}  // namespace

QString NexusInterface::knownProblem(const QString& code)
{
  if (code == QLatin1String("IS_OWN_MOD") || code == QLatin1String("IS_OWN_CONTENT")) {
    return tr("Nexus doesn't let you endorse your own mod.");
  } else if (code == QLatin1String("NOT_DOWNLOADED_MOD")) {
    return tr("Nexus only takes endorsements for mods you downloaded from it with "
              "this account. Download it from Nexus first.");
  } else if (code == QLatin1String("TOO_SOON_AFTER_DOWNLOAD")) {
    return tr("Nexus takes endorsements 15 minutes after the download. Try again "
              "later.");
  } else if (code == QLatin1String("ALREADY_ENDORSED")) {
    return tr("You've already endorsed this mod on Nexus.");
  } else if (code == QLatin1String("ALREADY_ABSTAINED")) {
    return tr("You already chose not to endorse this mod on Nexus.");
  } else if (code == QLatin1String("UNAUTHORIZED")) {
    return tr("Sign in to Nexus first, in Settings > Nexus.");
  }
  return {};
}

QString NexusInterface::problemCode(const QString& text)
{
  if (text.isEmpty()) {
    return {};
  }
  for (const char* code : KnownProblemCodes) {
    if (text == knownProblem(QLatin1String(code))) {
      // both "own" codes give the same sentence
      return QLatin1String(code) == QLatin1String("IS_OWN_CONTENT")
                 ? QStringLiteral("IS_OWN_MOD")
                 : QString::fromLatin1(code);
    }
  }
  return {};
}

APILimits NexusInterface::defaultAPILimits()
{
  // https://app.swaggerhub.com/apis-docs/NexusMods/nexus-mods_public_api_params_in_form_data/1.0#/
  const int MaxDaily  = 2500;
  const int MaxHourly = 100;

  APILimits limits;

  limits.maxDailyRequests        = MaxDaily;
  limits.remainingDailyRequests  = MaxDaily;
  limits.maxHourlyRequests       = MaxHourly;
  limits.remainingHourlyRequests = MaxHourly;

  return limits;
}

APILimits NexusInterface::parseLimits(const QNetworkReply* reply, const APILimits& base)
{
  return parseLimits(reply->rawHeaderPairs(), base);
}

APILimits
NexusInterface::parseLimits(const QList<QNetworkReply::RawHeaderPair>& headers,
                            const APILimits& base)
{
  // MO2 Revamped: only the values whose header came are replaced; an answer
  // without them (a proxy's, an error's) set them all to 0, which reads as
  // the limit used up and dropped the queue
  APILimits limits = base;

  for (const auto& pair : headers) {
    const auto name = QString(pair.first).toLower();

    if (name == "x-rl-daily-limit") {
      limits.maxDailyRequests = pair.second.toInt();
    } else if (name == "x-rl-daily-remaining") {
      limits.remainingDailyRequests = pair.second.toInt();
    } else if (name == "x-rl-hourly-limit") {
      limits.maxHourlyRequests = pair.second.toInt();
    } else if (name == "x-rl-hourly-remaining") {
      limits.remainingHourlyRequests = pair.second.toInt();
    }
  }

  return limits;
}

static NexusInterface* g_instance = nullptr;

NexusInterface::NexusInterface(Settings* s) : m_PluginContainer(nullptr)
{
  MO_ASSERT(!g_instance);
  g_instance = this;

  m_User.limits(defaultAPILimits());
  m_MOVersion = createVersionInfo();

  m_AccessManager = new NXMAccessManager(this, s, m_MOVersion.displayString(3));

  m_DiskCache = new QNetworkDiskCache(this);

  connect(m_AccessManager, &NXMAccessManager::requestNXMDownload, this,
          &NexusInterface::downloadRequestedNXM);

  connect(m_AccessManager, &NXMAccessManager::credentialsReceived, this,
          &NexusInterface::setUserAccount);
}

NexusInterface::~NexusInterface()
{
  cleanup();

  MO_ASSERT(g_instance == this);
  g_instance = nullptr;
}

NXMAccessManager* NexusInterface::getAccessManager()
{
  return m_AccessManager;
}

NexusInterface& NexusInterface::instance()
{
  MO_ASSERT(g_instance);
  return *g_instance;
}

bool NexusInterface::exists()
{
  return g_instance != nullptr && g_instance->m_AccessManager != nullptr;
}

void NexusInterface::setCacheDirectory(const QString& directory)
{
  m_DiskCache->setCacheDirectory(directory);
  m_AccessManager->setCache(m_DiskCache);
}

void NexusInterface::loginCompleted()
{
  nextRequest();
}

void NexusInterface::setUserAccount(const APIUserAccount& user)
{
  m_User = user;
  emit requestsChanged(getAPIStats(), m_User);
}

bool NexusInterface::parseCurrentNexusFileName(const QString& fileName, QString& modName,
                                               int& modID, QString& version, int* month)
{
  static const QRegularExpression current(
      R"(^(.+?) ([1-9][0-9]*) (\S+) \d{4}-(\d{2})-\d{2}T\d{2}-\d{2}Z \S+\.(?:zip|rar|7z)$)",
      QRegularExpression::CaseInsensitiveOption);

  const auto match = current.match(fileName);
  if (!match.hasMatch()) {
    return false;
  }

  modName = match.captured(1);
  modID   = match.captured(2).toInt();
  version = match.captured(3);
  if (month != nullptr) {
    *month = match.captured(4).toInt();
  }
  return true;
}

void NexusInterface::interpretNexusFileName(const QString& fileName, QString& modName,
                                            int& modID, bool query)
{
  // guess the mod name from the file name
  static const QRegularExpression complex(
      R"(^([a-zA-Z0-9_'"\-.() ]*?)([-_ ][VvRr]+[0-9]+(?:(?:[\.][0-9]+){0,2}|(?:[_][0-9]+){0,2}|(?:[-.][0-9]+){0,2})?[ab]?)??-([1-9][0-9]+)?-.*?\.(zip|rar|7z))");
  // complex regex explanation:
  // group 1: modname.
  // group 2: optional version,
  //  assumed to start with v (empty most of the time).
  // group 3: NexusId,
  //  assumed wrapped in "-", will miss single digit IDs for better accuracy.
  // If no id is present the whole regex does not match.
  static const QRegularExpression simple(R"(^[^a-zA-Z]*([a-zA-Z_ ]+))");
  auto complexMatch = complex.match(fileName);
  auto simpleMatch  = simple.match(fileName);

  // assume not found
  modID = -1;

  // a number inside a date isn't an id: the month of "2026-10-30" reads as one
  static const QRegularExpression date(R"(\d{4}-\d{2}-\d{2})");
  bool idInDate = false;
  for (auto dates = date.globalMatch(fileName); dates.hasNext();) {
    const auto found = dates.next();
    idInDate         = idInDate || (complexMatch.capturedStart(3) >= found.capturedStart() &&
                            complexMatch.capturedStart(3) < found.capturedEnd());
  }

  QString currentName, currentVersion;
  int currentID = -1;
  if (parseCurrentNexusFileName(fileName, currentName, currentID, currentVersion)) {
    modName = currentName;
    if (!query) {
      modID = currentID;
    }
  } else if (complexMatch.hasMatch() && !idInDate) {
    modName = complexMatch.captured(1);
    if (!query && !complexMatch.captured(3).isNull()) {
      modID = complexMatch.captured(3).toInt();
    }
  } else if (simpleMatch.hasMatch()) {
    // MO2 Revamped: the whole name without its extension and the version at
    // its end ("red4ext-1.31.1" is red4ext, not "red"; "cet_1_38_1" is cet),
    // the old guess only when that leaves no letter
    static const QRegularExpression extension(
        R"re((\.tar)?\.(zip|rar|7z|tar|gz|xz|bz2)$)re", QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression trailingVersion(
        R"re([-_ .]+v?\d+(?:[-_.]\d+)*[a-z]?$)re", QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression letter(R"re([a-zA-Z])re");
    QString cleaned = fileName;
    cleaned.remove(extension);
    cleaned.remove(trailingVersion);
    while (!cleaned.isEmpty() && QStringLiteral("-_. ").contains(cleaned.back())) {
      cleaned.chop(1);
    }
    modName = cleaned.contains(letter) ? cleaned.trimmed() : simpleMatch.captured(0);
  } else {
    modName.clear();
  }

  if (query) {
    SelectionDialog selection(tr("Please pick the mod ID for \"%1\"").arg(fileName));
    int index   = 0;
    auto splits = fileName.split(QRegularExpression("[^0-9]"), Qt::KeepEmptyParts);
    for (auto substr : splits) {
      bool ok   = false;
      int value = substr.toInt(&ok);
      if (ok) {
        QString highlight(fileName);
        highlight.insert(index, " *");
        highlight.insert(index + substr.length() + 2, "* ");

        QStringList choice;
        choice << substr;
        choice << (index > 0 ? fileName.left(index - 1) : substr);
        selection.addChoice(substr, highlight, choice);
      }
      index += substr.length() + 1;
    }

    if (selection.numChoices() > 0) {
      if (selection.exec() == QDialog::Accepted) {
        auto choice = selection.getChoiceData().toStringList();
        modID       = choice.at(0).toInt();
        modName     = choice.at(1);
        modName     = modName.replace('_', ' ').trimmed();
        log::debug("user selected mod ID {} and mod name \"{}\"", modID, modName);
      } else {
        log::debug("user canceled mod ID selection");
      }
    } else {
      log::debug("no possible mod IDs found in file name");
    }
  }
}

QString NexusInterface::getGameURL(QString gameName) const
{
  IPluginGame* game = getGame(gameName);
  if (game != nullptr) {
    QString gameNexusName = game->gameNexusName().toLower();
    if (gameNexusName.isEmpty()) {
      return "";
    } else {
      return "https://www.nexusmods.com/" + gameNexusName;
    }
  } else {
    log::error("getGameURL can't find plugin for {}", gameName);
    return "";
  }
}

QString NexusInterface::getModURL(int modID, QString gameName = "") const
{
  return QString("%1/mods/%2").arg(getGameURL(gameName)).arg(modID);
}

std::vector<std::pair<QString, QString>>
NexusInterface::getGameChoices(const MOBase::IPluginGame* game)
{
  std::vector<std::pair<QString, QString>> choices;
  choices.push_back(
      std::pair<QString, QString>(game->gameShortName(), game->gameName()));
  for (QString gameName : game->validShortNames()) {
    for (auto gamePlugin : gamePlugins()) {
      if (gamePlugin->gameShortName().compare(gameName, Qt::CaseInsensitive) == 0) {
        choices.push_back(std::pair<QString, QString>(gamePlugin->gameShortName(),
                                                      gamePlugin->gameName()));
        break;
      }
    }
  }
  return choices;
}

void NexusInterface::setPluginContainer(PluginContainer* pluginContainer)
{
  m_PluginContainer = pluginContainer;
}

void NexusInterface::setGamePluginSource(
    std::function<std::vector<MOBase::IPluginGame*>()> source)
{
  m_GamePluginSource = std::move(source);
}

std::vector<MOBase::IPluginGame*> NexusInterface::gamePlugins() const
{
  if (m_GamePluginSource) {
    return m_GamePluginSource();
  }
  return m_PluginContainer->plugins<IPluginGame>();  // cov-exclude: needs a PluginContainer, which comes with OrganizerCore; the tests give a plugin source
}

int NexusInterface::requestDescription(QString gameName, int modID, QObject* receiver,
                                       QVariant userData, const QString& subModule,
                                       MOBase::IPluginGame const* game)
{
  if (game == nullptr) {
    return failNoGamePlugin(gameName, modID, 0, receiver, userData, subModule);
  }

  NXMRequestInfo requestInfo(modID, NXMRequestInfo::TYPE_DESCRIPTION, userData,
                             subModule, game);
  m_RequestQueue.enqueue(requestInfo);

  connect(this, SIGNAL(nxmDescriptionAvailable(QString, int, QVariant, QVariant, int)),
          receiver,
          SLOT(nxmDescriptionAvailable(QString, int, QVariant, QVariant, int)),
          Qt::UniqueConnection);

  connect(
      this, SIGNAL(nxmRequestFailed(QString, int, int, QVariant, int, int, QString)),
      receiver, SLOT(nxmRequestFailed(QString, int, int, QVariant, int, int, QString)),
      Qt::UniqueConnection);

  nextRequest();
  return requestInfo.m_ID;
}

int NexusInterface::requestModInfo(QString gameName, int modID, QObject* receiver,
                                   QVariant userData, const QString& subModule,
                                   MOBase::IPluginGame const* game)
{
  if (game == nullptr) {
    // MO2 Revamped: checked for every mod of a game with no plugin: only
    // logged, as requestUpdates() does, not one message per mod
    log::warn("no game plugin for '{}'; mod {} isn't looked up on Nexus", gameName, modID);
    return -1;
  }

  if (m_User.shouldThrottle()) {
    throttledWarning(m_User);
    return -1;
  }

  NXMRequestInfo requestInfo(modID, NXMRequestInfo::TYPE_MODINFO, userData, subModule,
                             game);
  m_RequestQueue.enqueue(requestInfo);

  connect(this, SIGNAL(nxmModInfoAvailable(QString, int, QVariant, QVariant, int)),
          receiver, SLOT(nxmModInfoAvailable(QString, int, QVariant, QVariant, int)),
          Qt::UniqueConnection);

  connect(
      this, SIGNAL(nxmRequestFailed(QString, int, int, QVariant, int, int, QString)),
      receiver, SLOT(nxmRequestFailed(QString, int, int, QVariant, int, int, QString)),
      Qt::UniqueConnection);

  nextRequest();
  return requestInfo.m_ID;
}

int NexusInterface::requestUpdateInfo(QString gameName,
                                      NexusInterface::UpdatePeriod period,
                                      QObject* receiver, QVariant userData,
                                      const QString& subModule,
                                      const MOBase::IPluginGame* game)
{
  if (game == nullptr) {
    return failNoGamePlugin(gameName, 0, 0, receiver, userData, subModule);
  }

  if (m_User.shouldThrottle()) {
    throttledWarning(m_User);
    return -1;
  }

  NXMRequestInfo requestInfo(period, NXMRequestInfo::TYPE_CHECKUPDATES, userData,
                             subModule, game);
  m_RequestQueue.enqueue(requestInfo);

  connect(this, SIGNAL(nxmUpdateInfoAvailable(QString, QVariant, QVariant, int)),
          receiver, SLOT(nxmUpdateInfoAvailable(QString, QVariant, QVariant, int)),
          Qt::UniqueConnection);

  connect(
      this, SIGNAL(nxmRequestFailed(QString, int, int, QVariant, int, int, QString)),
      receiver, SLOT(nxmRequestFailed(QString, int, int, QVariant, int, int, QString)),
      Qt::UniqueConnection);

  nextRequest();
  return requestInfo.m_ID;
}

int NexusInterface::requestUpdates(const int& modID, QObject* receiver,
                                   QVariant userData, QString gameName,
                                   const QString& subModule)
{
  if (m_User.shouldThrottle()) {
    throttledWarning(m_User);
    return -1;
  }

  IPluginGame* game = getGame(gameName);
  if (game == nullptr) {
    log::error("requestUpdates can't find plugin for {}", gameName);
    return -1;
  }

  NXMRequestInfo requestInfo(modID, NXMRequestInfo::TYPE_GETUPDATES, userData,
                             subModule, game);
  m_RequestQueue.enqueue(requestInfo);

  connect(this, SIGNAL(nxmUpdatesAvailable(QString, int, QVariant, QVariant, int)),
          receiver, SLOT(nxmUpdatesAvailable(QString, int, QVariant, QVariant, int)),
          Qt::UniqueConnection);

  connect(
      this, SIGNAL(nxmRequestFailed(QString, int, int, QVariant, int, int, QString)),
      receiver, SLOT(nxmRequestFailed(QString, int, int, QVariant, int, int, QString)),
      Qt::UniqueConnection);

  nextRequest();
  return requestInfo.m_ID;
}

int NexusInterface::requestFiles(QString gameName, int modID, QObject* receiver,
                                 QVariant userData, const QString& subModule,
                                 MOBase::IPluginGame const* game)
{
  if (game == nullptr) {
    return failNoGamePlugin(gameName, modID, 0, receiver, userData, subModule);
  }

  NXMRequestInfo requestInfo(modID, NXMRequestInfo::TYPE_FILES, userData, subModule,
                             game);
  m_RequestQueue.enqueue(requestInfo);
  connect(this, SIGNAL(nxmFilesAvailable(QString, int, QVariant, QVariant, int)),
          receiver, SLOT(nxmFilesAvailable(QString, int, QVariant, QVariant, int)),
          Qt::UniqueConnection);

  connect(
      this, SIGNAL(nxmRequestFailed(QString, int, int, QVariant, int, int, QString)),
      receiver, SLOT(nxmRequestFailed(QString, int, int, QVariant, int, int, QString)),
      Qt::UniqueConnection);

  nextRequest();
  return requestInfo.m_ID;
}

int NexusInterface::requestFileInfo(QString gameName, int modID, int fileID,
                                    QObject* receiver, QVariant userData,
                                    const QString& subModule)
{
  // MO2 Revamped: strict, the answer goes into a download's .meta
  IPluginGame* gamePlugin = findGamePlugin(gameName);
  if (gamePlugin == nullptr) {
    return failNoGamePlugin(gameName, modID, fileID, receiver, userData, subModule);
  }

  NXMRequestInfo requestInfo(modID, fileID, NXMRequestInfo::TYPE_FILEINFO, userData,
                             subModule, gamePlugin);
  m_RequestQueue.enqueue(requestInfo);

  connect(
      this, SIGNAL(nxmFileInfoAvailable(QString, int, int, QVariant, QVariant, int)),
      receiver, SLOT(nxmFileInfoAvailable(QString, int, int, QVariant, QVariant, int)),
      Qt::UniqueConnection);

  connect(
      this, SIGNAL(nxmRequestFailed(QString, int, int, QVariant, int, int, QString)),
      receiver, SLOT(nxmRequestFailed(QString, int, int, QVariant, int, int, QString)),
      Qt::UniqueConnection);

  nextRequest();
  return requestInfo.m_ID;
}

int NexusInterface::requestDownloadURL(QString gameName, int modID, int fileID,
                                       QObject* receiver, QVariant userData,
                                       const QString& subModule,
                                       MOBase::IPluginGame const* game)
{
  if (game == nullptr) {
    return failNoGamePlugin(gameName, modID, fileID, receiver, userData, subModule);
  }

  NXMRequestInfo requestInfo(modID, fileID, NXMRequestInfo::TYPE_DOWNLOADURL, userData,
                             subModule, game);
  m_RequestQueue.enqueue(requestInfo);

  connect(this,
          SIGNAL(nxmDownloadURLsAvailable(QString, int, int, QVariant, QVariant, int)),
          receiver,
          SLOT(nxmDownloadURLsAvailable(QString, int, int, QVariant, QVariant, int)),
          Qt::UniqueConnection);

  connect(
      this, SIGNAL(nxmRequestFailed(QString, int, int, QVariant, int, int, QString)),
      receiver, SLOT(nxmRequestFailed(QString, int, int, QVariant, int, int, QString)),
      Qt::UniqueConnection);

  nextRequest();
  return requestInfo.m_ID;
}

int NexusInterface::requestEndorsementInfo(QObject* receiver, QVariant userData,
                                           const QString& subModule)
{
  NXMRequestInfo requestInfo(NXMRequestInfo::TYPE_ENDORSEMENTS, userData, subModule);
  m_RequestQueue.enqueue(requestInfo);

  connect(this, SIGNAL(nxmEndorsementsAvailable(QVariant, QVariant, int)), receiver,
          SLOT(nxmEndorsementsAvailable(QVariant, QVariant, int)),
          Qt::UniqueConnection);

  connect(
      this, SIGNAL(nxmRequestFailed(QString, int, int, QVariant, int, int, QString)),
      receiver, SLOT(nxmRequestFailed(QString, int, int, QVariant, int, int, QString)),
      Qt::UniqueConnection);

  nextRequest();
  return requestInfo.m_ID;
}

int NexusInterface::requestToggleEndorsement(QString gameName, int modID,
                                             QString modVersion, bool endorse,
                                             QObject* receiver, QVariant userData,
                                             const QString& subModule,
                                             MOBase::IPluginGame const* game)
{
  // MO2 Revamped: Nexus' Modding Tools section ("site", where MO2 Revamped
  // lives) has no game plugin; its domain goes as it is (getGame() would have
  // given the managed game for it)
  const bool site = gameName.compare(QStringLiteral("site"), Qt::CaseInsensitive) == 0;
  if (game == nullptr && !site) {
    return failNoGamePlugin(gameName, modID, 0, receiver, userData, subModule);
  }

  if (m_User.shouldThrottle()) {
    throttledWarning(m_User);
    return -1;
  }

  NXMRequestInfo requestInfo =
      site ? NXMRequestInfo(NXMRequestInfo::TYPE_TOGGLEENDORSEMENT, userData, subModule)
           : NXMRequestInfo(modID, modVersion, NXMRequestInfo::TYPE_TOGGLEENDORSEMENT,
                            userData, subModule, game);
  if (site) {
    requestInfo.m_ModID      = modID;
    requestInfo.m_ModVersion = modVersion;
    requestInfo.m_GameName   = QStringLiteral("site");
  }
  requestInfo.m_Endorse = endorse;
  m_RequestQueue.enqueue(requestInfo);

  connect(this, SIGNAL(nxmEndorsementToggled(QString, int, QVariant, QVariant, int)),
          receiver, SLOT(nxmEndorsementToggled(QString, int, QVariant, QVariant, int)),
          Qt::UniqueConnection);

  connect(
      this, SIGNAL(nxmRequestFailed(QString, int, int, QVariant, int, int, QString)),
      receiver, SLOT(nxmRequestFailed(QString, int, int, QVariant, int, int, QString)),
      Qt::UniqueConnection);

  nextRequest();
  return requestInfo.m_ID;
}

int NexusInterface::requestTrackingInfo(QObject* receiver, QVariant userData,
                                        const QString& subModule)
{
  NXMRequestInfo requestInfo(NXMRequestInfo::TYPE_TRACKEDMODS, userData, subModule);
  m_RequestQueue.enqueue(requestInfo);

  connect(this, SIGNAL(nxmTrackedModsAvailable(QVariant, QVariant, int)), receiver,
          SLOT(nxmTrackedModsAvailable(QVariant, QVariant, int)), Qt::UniqueConnection);

  connect(
      this, SIGNAL(nxmRequestFailed(QString, int, int, QVariant, int, int, QString)),
      receiver, SLOT(nxmRequestFailed(QString, int, int, QVariant, int, int, QString)),
      Qt::UniqueConnection);

  nextRequest();
  return requestInfo.m_ID;
}

int NexusInterface::requestToggleTracking(QString gameName, int modID, bool track,
                                          QObject* receiver, QVariant userData,
                                          const QString& subModule,
                                          MOBase::IPluginGame const* game)
{
  if (game == nullptr) {
    return failNoGamePlugin(gameName, modID, 0, receiver, userData, subModule);
  }

  if (m_User.shouldThrottle()) {
    throttledWarning(m_User);
    return -1;
  }

  NXMRequestInfo requestInfo(modID, NXMRequestInfo::TYPE_TOGGLETRACKING, userData,
                             subModule, game);
  requestInfo.m_Track = track;
  m_RequestQueue.enqueue(requestInfo);

  connect(this, SIGNAL(nxmTrackingToggled(QString, int, QVariant, bool, int)), receiver,
          SLOT(nxmTrackingToggled(QString, int, QVariant, bool, int)),
          Qt::UniqueConnection);

  connect(
      this, SIGNAL(nxmRequestFailed(QString, int, int, QVariant, int, int, QString)),
      receiver, SLOT(nxmRequestFailed(QString, int, int, QVariant, int, int, QString)),
      Qt::UniqueConnection);

  nextRequest();
  return requestInfo.m_ID;
}

int NexusInterface::requestGameInfo(QString gameName, QObject* receiver,
                                    QVariant userData, const QString& subModule,
                                    MOBase::IPluginGame const* game)
{
  if (game == nullptr) {
    return failNoGamePlugin(gameName, 0, 0, receiver, userData, subModule);
  }

  if (m_User.shouldThrottle()) {
    throttledWarning(m_User);
    return -1;
  }

  NXMRequestInfo requestInfo(NXMRequestInfo::TYPE_GAMEINFO, userData, subModule, game);
  m_RequestQueue.enqueue(requestInfo);

  connect(this, SIGNAL(nxmGameInfoAvailable(QString, QVariant, QVariant, int)),
          receiver, SLOT(nxmGameInfoAvailable(QString, QVariant, QVariant, int)),
          Qt::UniqueConnection);

  connect(
      this, SIGNAL(nxmRequestFailed(QString, int, int, QVariant, int, int, QString)),
      receiver, SLOT(nxmRequestFailed(QString, int, int, QVariant, int, int, QString)),
      Qt::UniqueConnection);

  nextRequest();
  return requestInfo.m_ID;
}

int NexusInterface::requestInfoFromMd5(QString gameName, QByteArray& hash,
                                       QObject* receiver, QVariant userData,
                                       const QString& subModule,
                                       MOBase::IPluginGame const* game)
{
  if (game == nullptr) {
    return failNoGamePlugin(gameName, 0, 0, receiver, userData, subModule);
  }

  NXMRequestInfo requestInfo(hash, NXMRequestInfo::TYPE_FILEINFO_MD5, userData,
                             subModule, game);
  requestInfo.m_Hash = hash;
  requestInfo.m_AllowedErrors[QNetworkReply::NetworkError::ContentNotFoundError].append(
      404);
  requestInfo.m_IgnoreGenericErrorHandler = true;
  m_RequestQueue.enqueue(requestInfo);

  connect(this, SIGNAL(nxmFileInfoFromMd5Available(QString, QVariant, QVariant, int)),
          receiver, SLOT(nxmFileInfoFromMd5Available(QString, QVariant, QVariant, int)),
          Qt::UniqueConnection);

  connect(
      this, SIGNAL(nxmRequestFailed(QString, int, int, QVariant, int, int, QString)),
      receiver, SLOT(nxmRequestFailed(QString, int, int, QVariant, int, int, QString)),
      Qt::UniqueConnection);

  nextRequest();
  return requestInfo.m_ID;
}

int NexusInterface::requestGraphQL(const QString& query, const QJsonObject& variables,
                                   QVariant userData, const QString& subModule)
{
  if (m_User.shouldThrottle()) {
    throttledWarning(m_User);
    return -1;
  }

  NXMRequestInfo requestInfo(NXMRequestInfo::TYPE_GRAPHQL, userData, subModule);
  QJsonObject body;
  body.insert("query", query);
  body.insert("variables", variables);
  requestInfo.m_Body = QJsonDocument(body).toJson(QJsonDocument::Compact);
  m_RequestQueue.enqueue(requestInfo);

  nextRequest();
  return requestInfo.m_ID;
}

int NexusInterface::requestApiPath(const QString& path, QVariant userData,
                                   const QString& subModule)
{
  // only the API's own paths: the key goes with the request
  if (!path.startsWith('/') || path.startsWith(QStringLiteral("//"))) {
    return -1;
  }

  if (m_User.shouldThrottle()) {
    throttledWarning(m_User);
    return -1;
  }

  NXMRequestInfo requestInfo(NXMRequestInfo::TYPE_APIPATH, userData, subModule);
  requestInfo.m_Path = path;
  m_RequestQueue.enqueue(requestInfo);

  nextRequest();
  return requestInfo.m_ID;
}

IPluginGame* NexusInterface::getGame(QString gameName) const
{
  // mod-level requests: a name no plugin has is taken for the managed game, as
  // the mod list does for a meta file's game name
  IPluginGame* gamePlugin = findGamePlugin(gameName);
  if (gamePlugin == nullptr) {
    gamePlugin = qApp->property("managed_game").value<IPluginGame*>();
  }
  return gamePlugin;
}

IPluginGame* NexusInterface::findGamePlugin(QString gameName) const
{
  // MO2 Revamped: no plugin, no game: the requests that write what Nexus says
  // into a download's .meta (FileInfo, InfoFromMd5, DownloadURL) fail naming it
  // (see failNoGamePlugin()) rather than ask about another game's mod. No name
  // at all still means the managed game
  if (gameName.isEmpty()) {
    return qApp->property("managed_game").value<IPluginGame*>();
  }
  for (auto plugin : gamePlugins()) {
    if (plugin != nullptr &&
        plugin->gameShortName().compare(gameName, Qt::CaseInsensitive) == 0) {
      return plugin;
    }
  }
  return nullptr;
}

int NexusInterface::failNoGamePlugin(const QString& gameName, int modID, int fileID,
                                     QObject* receiver, QVariant userData,
                                     const QString& subModule)
{
  const QString message = tr("No game plugin for %1.").arg(gameName);
  log::error("{}", message);

  // an id like any request's; the receiver is told on the next turn of the
  // event loop, once it has the id (as for the premium-only links)
  NXMRequestInfo info(NXMRequestInfo::TYPE_GAMEINFO, userData, subModule);
  connect(
      this, SIGNAL(nxmRequestFailed(QString, int, int, QVariant, int, int, QString)),
      receiver, SLOT(nxmRequestFailed(QString, int, int, QVariant, int, int, QString)),
      Qt::UniqueConnection);
  const int id = info.m_ID;
  QTimer::singleShot(0, this, [this, gameName, modID, fileID, userData, id, message] {
    emit nxmRequestFailed(gameName, modID, fileID, userData, id, 0, message);
  });
  return id;
}

void NexusInterface::cleanup()
{
  m_AccessManager = nullptr;
  m_DiskCache     = nullptr;
}

void NexusInterface::clearCache()
{
  m_DiskCache->clear();
  m_AccessManager->clearCookies();
}

void NexusInterface::nextRequest()
{
  if ((m_ActiveRequest.size() >= MAX_ACTIVE_DOWNLOADS) || m_RequestQueue.isEmpty()) {
    return;
  }

  if (!getAccessManager()->validated()) {
    if (!getAccessManager()->validateAttempted()) {
      emit needLogin();
      return;
    } else if (getAccessManager()->validateWaiting()) {
      return;
    } else {
      log::error(
          "{}",
          tr("You must authorize MO2 in Settings > Nexus to use the Nexus API."));
    }
  }

  // MO2 Revamped: after a 429 the queue waits; the timer goes on
  if (m_PausedUntil.isValid()) {
    if (QDateTime::currentDateTimeUtc() < m_PausedUntil) {
      // a timer may come a moment early: it is set again for what is left
      if (m_ResumeTimer != nullptr && !m_ResumeTimer->isActive()) {
        m_ResumeTimer->start(static_cast<int>(qMax<qint64>(
            200, QDateTime::currentDateTimeUtc().msecsTo(m_PausedUntil) + 200)));
      }
      return;
    }
    m_PausedUntil = QDateTime();
    // the counts are the ones from before the wait: one request asks again,
    // alone, until Nexus answers it (six at once would each get a 429 again)
    m_User.limits(APILimits{m_User.limits().maxDailyRequests, 1,
                            m_User.limits().maxHourlyRequests, 1});
    m_Probing = true;
  }
  if (m_Probing && !m_ActiveRequest.empty()) {
    return;
  }

  // MO2 Revamped: signed in with Nexus Mods (OAuth): the access token is
  // renewed before it expires; the queue goes on once it is
  NexusOAuth* oauth = m_AccessManager->oauth();
  if (oauth->hasSession() && !oauth->tokenFresh()) {
    if (!m_WaitingForToken) {
      m_WaitingForToken = true;
      oauth->ensureFreshToken([this](bool ok, const QString& message) {
        m_WaitingForToken = false;
        // once for each reason, not every 30 s while Nexus can't be reached
        static QString lastProblem;
        if (!ok && message != lastProblem) {
          log::warn("{}", message);
        }
        lastProblem = ok ? QString() : message;
        // with the session gone, the requests go through the usual checks
        // (not signed in) instead of waiting
        QTimer::singleShot(ok ? 0 : 30000, this, [this] {
          for (int i = 0; i < MAX_ACTIVE_DOWNLOADS; ++i) {
            nextRequest();
          }
        });
      });
    }
    return;
  }

  if (m_User.exhausted()) {
    // MO2 Revamped: the queue waits for the next hourly batch instead of
    // dropping every request (each a failed download, a failed collection mod)
    // until the time Nexus gave for its next hourly count, else its daily
    // one, else five minutes past the next full hour (UTC, as Nexus counts)
    const QDateTime now    = QDateTime::currentDateTimeUtc();
    const QDateTime target = resumeTimeWhenUsedUp(m_HourlyReset, m_DailyReset, now);
    log::warn("All Nexus API requests have been used up; the {} queued ones wait "
              "until {}.",
              m_RequestQueue.size(),
              target.toLocalTime().toString(QStringLiteral("HH:mm")));
    pauseRequests(target);
    return;
  }

  NXMRequestInfo info = m_RequestQueue.dequeue();
  info.m_Timeout      = new QTimer(this);
  info.m_Timeout->setInterval(60000);

  QJsonObject postObject;
  QJsonDocument postData(postObject);
  bool requestIsDelete = false;

  QString url;
  if (!info.m_Reroute) {
    bool hasParams = false;
    switch (info.m_Type) {
    case NXMRequestInfo::TYPE_DESCRIPTION:
    case NXMRequestInfo::TYPE_MODINFO: {
      url = QString("%1/games/%2/mods/%3")
                .arg(info.m_URL)
                .arg(info.m_GameName)
                .arg(info.m_ModID);
    } break;
    case NXMRequestInfo::TYPE_CHECKUPDATES: {
      QString period;
      switch (info.m_UpdatePeriod) {
      case UpdatePeriod::DAY:
        period = "1d";
        break;
      case UpdatePeriod::WEEK:
        period = "1w";
        break;
      case UpdatePeriod::MONTH:
        period = "1m";
        break;
      }
      url = QString("%1/games/%2/mods/updated?period=%3")
                .arg(info.m_URL)
                .arg(info.m_GameName)
                .arg(period);
    } break;
    case NXMRequestInfo::TYPE_FILES:
    case NXMRequestInfo::TYPE_GETUPDATES: {
      url = QString("%1/games/%2/mods/%3/files")
                .arg(info.m_URL)
                .arg(info.m_GameName)
                .arg(info.m_ModID);
    } break;
    case NXMRequestInfo::TYPE_FILEINFO: {
      url = QString("%1/games/%2/mods/%3/files/%4")
                .arg(info.m_URL)
                .arg(info.m_GameName)
                .arg(info.m_ModID)
                .arg(info.m_FileID);
    } break;
    case NXMRequestInfo::TYPE_DOWNLOADURL: {
      ModRepositoryFileInfo* fileInfo = qobject_cast<ModRepositoryFileInfo*>(
          qvariant_cast<QObject*>(info.m_UserData));
      if (m_User.type() == APIUserAccountTypes::Premium) {
        url = QString("%1/games/%2/mods/%3/files/%4/download_link")
                  .arg(info.m_URL)
                  .arg(info.m_GameName)
                  .arg(info.m_ModID)
                  .arg(info.m_FileID);
      } else if (fileInfo != nullptr && !fileInfo->nexusKey.isEmpty() &&
                 fileInfo->nexusExpires &&
                 fileInfo->nexusDownloadUser == m_User.id().toInt()) {
        url = QString("%1/games/%2/mods/%3/files/%4/download_link?key=%5&expires=%6")
                  .arg(info.m_URL)
                  .arg(info.m_GameName)
                  .arg(info.m_ModID)
                  .arg(info.m_FileID)
                  .arg(fileInfo->nexusKey)
                  .arg(fileInfo->nexusExpires);
      } else {
        const QString message =
            tr("This link was made for another Nexus account, or it needs Premium. "
               "Sign in with the account that clicked it.");
        log::warn("{}", message);

        // the request is out of the queue: its pending download goes, and the
        // requests after it still run. Told on the next turn of the event loop:
        // requestDownloadURL() gets here before its caller has the request id
        delete info.m_Timeout;
        info.m_Timeout = nullptr;
        QTimer::singleShot(0, this, [this, info, message] {
          emit nxmRequestFailed(info.m_GameName, info.m_ModID, info.m_FileID,
                                info.m_UserData, info.m_ID,
                                QNetworkReply::ContentOperationNotPermittedError,
                                message);
          nextRequest();
        });
        return;
      }
    } break;
    case NXMRequestInfo::TYPE_ENDORSEMENTS: {
      url = QString("%1/user/endorsements").arg(info.m_URL);
    } break;
    case NXMRequestInfo::TYPE_TOGGLEENDORSEMENT: {
      QString endorse = info.m_Endorse ? "endorse" : "abstain";
      url             = QString("%1/games/%2/mods/%3/%4")
                .arg(info.m_URL)
                .arg(info.m_GameName)
                .arg(info.m_ModID)
                .arg(endorse);
      postObject.insert("Version", info.m_ModVersion);
      postData.setObject(postObject);
    } break;
    case NXMRequestInfo::TYPE_TOGGLETRACKING: {
      url = QStringLiteral("%1/user/tracked_mods?domain_name=%2")
                .arg(info.m_URL)
                .arg(info.m_GameName);
      postObject.insert("mod_id", info.m_ModID);
      postData.setObject(postObject);
      requestIsDelete = !info.m_Track;
    } break;
    case NXMRequestInfo::TYPE_TRACKEDMODS: {
      url = QStringLiteral("%1/user/tracked_mods").arg(info.m_URL);
    } break;
    case NXMRequestInfo::TYPE_FILEINFO_MD5: {
      url = QStringLiteral("%1/games/%2/mods/md5_search/%3")
                .arg(info.m_URL)
                .arg(info.m_GameName)
                .arg(QString(info.m_Hash.toHex()));
    } break;
    case NXMRequestInfo::TYPE_GAMEINFO: {
      url = QStringLiteral("%1/games/%2").arg(info.m_URL).arg(info.m_GameName);
    } break;
    case NXMRequestInfo::TYPE_GRAPHQL: {
      url = NexusInterface::apiBase() + QStringLiteral("/v2/graphql");
    } break;
    case NXMRequestInfo::TYPE_APIPATH: {
      url = NexusInterface::apiBase() + info.m_Path;
    } break;
    }
  } else {
    url = info.m_URL;  // cov-exclude: only after the 301 below, which doesn't come
  }
  QNetworkRequest request(url);
  request.setAttribute(QNetworkRequest::CacheSaveControlAttribute, false);
  request.setAttribute(QNetworkRequest::CacheLoadControlAttribute,
                       QNetworkRequest::AlwaysNetwork);
  // MO2 Revamped: signed in with Nexus Mods (OAuth), the request carries the
  // access token as a bearer token in place of the API key (as Vortex and
  // node-nexus-api do, for REST v1 and GraphQL v2 alike)
  if (oauth->hasSession()) {
    request.setRawHeader("Authorization", "Bearer " + oauth->accessToken().toUtf8());
    info.m_TokenGeneration = oauth->tokenGeneration();
  } else {
    request.setRawHeader("APIKEY", m_User.apiKey().toUtf8());
  }
  // MO2 Revamped: Qt follows redirects by itself and keeps the headers; the
  // key never goes to an address other than the API's
  request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                       QNetworkRequest::SameOriginRedirectPolicy);
  request.setHeader(QNetworkRequest::KnownHeaders::UserAgentHeader,
                    m_AccessManager->userAgent(info.m_SubModule));
  request.setHeader(QNetworkRequest::KnownHeaders::ContentTypeHeader,
                    "application/json");
  request.setRawHeader("Protocol-Version", "1.0.0");
  request.setRawHeader("Application-Name", "MO2 Revamped");
  request.setRawHeader("Application-Version",
                       SelfUpdater::revampedVersionString().toUtf8());

  if (info.m_Type == NXMRequestInfo::TYPE_GRAPHQL) {
    info.m_Reply = m_AccessManager->post(request, info.m_Body);
  } else if (postData.object().isEmpty()) {
    // (a DELETE always has a body: only un-tracking deletes, and it names the mod)
    info.m_Reply = m_AccessManager->get(request);
  } else if (!requestIsDelete) {
    info.m_Reply = m_AccessManager->post(request, postData.toJson());
  } else {
    // Qt doesn't support DELETE with a payload as that's technically against the HTTP
    // standard...
    info.m_Reply =
        m_AccessManager->sendCustomRequest(request, "DELETE", postData.toJson());
  }

  connect(info.m_Reply, SIGNAL(finished()), this, SLOT(requestFinished()));
  if (!info.m_IgnoreGenericErrorHandler)
    connect(info.m_Reply, SIGNAL(errorOccurred(QNetworkReply::NetworkError)), this,
            SLOT(requestError(QNetworkReply::NetworkError)));
  connect(info.m_Timeout, SIGNAL(timeout()), this, SLOT(requestTimeout()));
  info.m_Timeout->start();
  m_ActiveRequest.push_back(info);
}

QDateTime NexusInterface::resumeTimeWhenUsedUp(const QDateTime& hourlyReset,
                                               const QDateTime& dailyReset,
                                               const QDateTime& now)
{
  if (hourlyReset.isValid() && hourlyReset > now) {
    return hourlyReset.addSecs(5);
  }
  if (dailyReset.isValid() && dailyReset > now) {
    return dailyReset.addSecs(5);
  }
  QDateTime target = now;
  target.setTime(QTime(now.time().hour(), 5, 0));
  if (target <= now) {
    target = target.addSecs(3600);
  }
  return target;
}

QDateTime NexusInterface::pausedUntil() const
{
  return m_PausedUntil.isValid() && QDateTime::currentDateTimeUtc() < m_PausedUntil
             ? m_PausedUntil
             : QDateTime();
}

void NexusInterface::pauseRequests(const QDateTime& until)
{
  const bool already = pausedUntil().isValid();
  if (!already || until > m_PausedUntil) {
    m_PausedUntil = until;
  }
  if (m_ResumeTimer == nullptr) {
    m_ResumeTimer = new QTimer(this);
    m_ResumeTimer->setSingleShot(true);
    // a coarse timer may fire before the time: the queue would stay waiting
    m_ResumeTimer->setTimerType(Qt::PreciseTimer);
    connect(m_ResumeTimer, &QTimer::timeout, this, [this] {
      log::info("Nexus requests go on ({} waiting).", m_RequestQueue.size());
      // as many as may run at once
      for (int i = 0; i < MAX_ACTIVE_DOWNLOADS; ++i) {
        nextRequest();
      }
    });
  }
  const qint64 ms =
      qMax<qint64>(1000, QDateTime::currentDateTimeUtc().msecsTo(m_PausedUntil) + 500);
  m_ResumeTimer->start(static_cast<int>(qMin<qint64>(ms, 3 * 3600 * 1000)));
  // one notice for a pause, not one for each request in it
  if (!already) {
    emit requestsPaused(m_PausedUntil);
  }
}

QDateTime
NexusInterface::resumeTimeAfter429(const QList<QNetworkReply::RawHeaderPair>& headers,
                                   bool exhausted, int attempt, const QDateTime& now)
{
  QDateTime until;
  QDateTime hourlyReset, dailyReset;
  readResetTimes(headers, hourlyReset, dailyReset);
  for (const auto& pair : headers) {
    const QByteArray name  = pair.first.toLower();
    const QString value    = QString::fromLatin1(pair.second).trimmed();
    if (name == "retry-after") {
      bool number = false;
      const int seconds = value.toInt(&number);
      if (number) {
        until = now.addSecs(seconds);
      } else {
        // an HTTP date ends in "GMT", which Qt's RFC 2822 reader doesn't take
        // (only a numeric offset): it read none and the wait fell back to 15 s
        QString text = value;
        if (text.endsWith(QLatin1String(" GMT"), Qt::CaseInsensitive)) {
          text = text.chopped(4) + QLatin1String(" +0000");
        }
        const QDateTime date = QDateTime::fromString(text, Qt::RFC2822Date);
        if (date.isValid()) {
          until = date.toUTC();
        }
      }
    }
  }

  if (!until.isValid() && exhausted) {
    until = hourlyReset.isValid() && hourlyReset > now ? hourlyReset : dailyReset;
  }
  if (!until.isValid() || until <= now) {
    // a short limit (requests too close together): 15 s, 30 s, 1 min... up to 5
    const int step = qBound(1, attempt, 6);
    until          = now.addSecs(qMin(15 << (step - 1), 300));
  }
  // never past two hours: the next request asks again
  return qMin(until, now.addSecs(2 * 3600));
}

void NexusInterface::readResetTimes(const QList<QNetworkReply::RawHeaderPair>& headers,
                                    QDateTime& hourly, QDateTime& daily)
{
  for (const auto& pair : headers) {
    const QByteArray name = pair.first.toLower();
    if (name != "x-rl-hourly-reset" && name != "x-rl-daily-reset") {
      continue;
    }
    // "2026-11-18T02:00:00+00:00" or "2026-11-18 02:00:00 +0000"
    QString iso = QString::fromLatin1(pair.second).trimmed();
    iso.replace(QLatin1Char(' '), QLatin1Char('T'));
    static const QRegularExpression offset(QStringLiteral("T?([+-]\\d\\d):?(\\d\\d)$"));
    iso.replace(offset, QStringLiteral("\\1:\\2"));
    const QDateTime date = QDateTime::fromString(iso, Qt::ISODate);
    if (date.isValid()) {
      (name == "x-rl-hourly-reset" ? hourly : daily) = date.toUTC();
    }
  }
}

void NexusInterface::downloadRequestedNXM(const QString& url)
{
  emit requestNXMDownload(url);
}

void NexusInterface::requestFinished(std::list<NXMRequestInfo>::iterator iter)
{
  QNetworkReply* reply = iter->m_Reply;

  // MO2 Revamped: when Nexus counts again, for a wait when the requests are
  // used up
  {
    QDateTime hourly, daily;
    readResetTimes(reply->rawHeaderPairs(), hourly, daily);
    if (hourly.isValid()) {
      m_HourlyReset = hourly;
    }
    if (daily.isValid()) {
      m_DailyReset = daily;
    }
  }
  // the request sent alone after a pause was answered: the others may go
  const int answer = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
  if (m_Probing && answer != 429) {
    m_Probing = false;
    QTimer::singleShot(0, this, [this] {
      for (int i = 0; i < MAX_ACTIVE_DOWNLOADS; ++i) {
        nextRequest();
      }
    });
  }

  auto error = reply->error();
  if (error != QNetworkReply::NoError) {
    int statusCode = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    QString errorMsg = withoutQuery(reply->errorString());

    if (statusCode == 401 && !iter->m_AuthRetried &&
        m_AccessManager->oauth()->hasSession()) {
      // MO2 Revamped: the sign-in's access token was refused (expired early,
      // revoked): it is renewed and the request goes again, once, at the front
      // of the queue. When Nexus refuses the renewal too, the session ends
      log::debug("Nexus refused the sign-in's token for {}; renewing it",
                 withoutQuery(reply->url().toString()));
      // a token renewed since this request went out isn't dropped again
      m_AccessManager->oauth()->invalidateAccessToken(iter->m_TokenGeneration);
      NXMRequestInfo again = *iter;
      again.m_AuthRetried  = true;
      again.m_Reply        = nullptr;
      again.m_Timeout      = nullptr;
      m_RequestQueue.prepend(again);
      return;
    } else if (iter->m_AllowedErrors.contains(error) &&
        iter->m_AllowedErrors[error].contains(statusCode)) {
      // These errors are allows to silently happen.  They should be handled in
      // nxmRequestFailed below.
    } else if (statusCode == 429 && iter->m_RateLimited < 6) {
      // MO2 Revamped: too many requests: this one goes back to the front of
      // the queue and the queue waits until Nexus takes requests again; the
      // receiver isn't told (it would show one error, fail one download, for
      // each request in the queue)
      m_User.limits(parseLimits(reply, m_User.limits()));
      emit requestsChanged(getAPIStats(), m_User);
      NXMRequestInfo again = *iter;
      ++again.m_RateLimited;
      again.m_Reply   = nullptr;
      again.m_Timeout = nullptr;
      m_RequestQueue.prepend(again);
      const QDateTime until = resumeTimeAfter429(
          reply->rawHeaderPairs(), m_User.exhausted(), again.m_RateLimited,
          QDateTime::currentDateTimeUtc());
      log::warn("Nexus answered 429 (too many requests) for {}; {} requests wait "
                "until {}.",
                withoutQuery(reply->url().toString()), m_RequestQueue.size(),
                until.toLocalTime().toString(QStringLiteral("HH:mm:ss")));
      pauseRequests(until);
      return;
    } else if (statusCode == 429) {
      m_User.limits(parseLimits(reply, m_User.limits()));

      if (!m_User.exhausted()) {
        log::warn("You appear to be making requests to the Nexus API too quickly and "
                  "are being throttled. Please inform the MO2 team.");
      } else {
        log::warn("All API requests have been consumed and are now being denied.");
      }

      emit requestsChanged(getAPIStats(), m_User);
      log::warn("Error: {}", errorMsg);
    } else {
      QByteArray data = reply->readAll();
      if (!data.isEmpty()) {
        // MO2 Revamped: what Nexus said, for the log (its answers carry no key)
        log::warn("Nexus answered {} for {}: {}", statusCode,
                   withoutQuery(reply->url().toString()),
                   QString::fromUtf8(data.left(500)).simplified());
        QJsonDocument responseDoc = QJsonDocument::fromJson(data);
        if (!responseDoc.isNull()) {
          auto result = responseDoc.toVariant().toMap();
          auto error  = result.find("error");
          if (error != result.end())
            errorMsg = result.value("error").toString();
          // MO2 Revamped: refusals such as endorsing one's own mod come as a
          // code in "message" (NOT_DOWNLOADED_MOD, IS_OWN_MOD...)
          const QString known = knownProblem(result.value("message").toString());
          if (!known.isEmpty()) {
            errorMsg = known;
          }
        }
      }
    }
    // MO2 Revamped: Qt ends a redirect to another address (not followed, the
    // request carries the key) with an error that has no text
    if (statusCode >= 300 && statusCode < 400) {
      errorMsg = tr("Nexus redirected the request to another address.");
      log::warn("Nexus redirected a request to another address; it wasn't followed");
    }
    emit nxmRequestFailed(iter->m_GameName, iter->m_ModID, iter->m_FileID,
                          iter->m_UserData, iter->m_ID, statusCode, errorMsg);
  } else {
    int statusCode = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    // cov-exclude-begin: Qt follows a redirect within the API itself (RedirectPolicyAttribute) and ends one to another address with an error, so no reply comes back finished with 301 and no error
    if (statusCode == 301) {
      // redirect request, return request to queue
      const QUrl target = reply->url().resolved(
          reply->attribute(QNetworkRequest::RedirectionTargetAttribute).toUrl());
      // MO2 Revamped: the request carries the API key, so it only follows a
      // redirect within the API's own address
      if (target.scheme() != reply->url().scheme() ||
          target.host().compare(reply->url().host(), Qt::CaseInsensitive) != 0) {
        log::warn("Nexus redirected a request to another address; it wasn't followed");
        emit nxmRequestFailed(iter->m_GameName, iter->m_ModID, iter->m_FileID,
                              iter->m_UserData, iter->m_ID, statusCode,
                              tr("Nexus redirected the request to another address."));
        return;
      }
      iter->m_URL = target.toString();
      iter->m_Reroute = true;
      m_RequestQueue.enqueue(*iter);
      // nextRequest();
      return;
    }
    // cov-exclude-end
    QByteArray data = reply->readAll();
    if (data.isNull() || data.isEmpty() || (strcmp(data.constData(), "null") == 0)) {
      QString nexusError(reply->rawHeader("NexusErrorInfo"));
      if (nexusError.length() == 0) {
        nexusError = tr("empty response");
      }
      log::debug("nexus error: {}", nexusError);
      emit nxmRequestFailed(iter->m_GameName, iter->m_ModID, iter->m_FileID,
                            iter->m_UserData, iter->m_ID, reply->error(), nexusError);
    } else {
      QJsonDocument responseDoc = QJsonDocument::fromJson(data);
      if (!responseDoc.isNull()) {
        QVariant result = responseDoc.toVariant();
        switch (iter->m_Type) {
        case NXMRequestInfo::TYPE_DESCRIPTION: {
          emit nxmDescriptionAvailable(iter->m_GameName, iter->m_ModID,
                                       iter->m_UserData, result, iter->m_ID);
        } break;
        case NXMRequestInfo::TYPE_MODINFO: {
          emit nxmModInfoAvailable(iter->m_GameName, iter->m_ModID, iter->m_UserData,
                                   result, iter->m_ID);
        } break;
        case NXMRequestInfo::TYPE_CHECKUPDATES: {
          emit nxmUpdateInfoAvailable(iter->m_GameName, iter->m_UserData, result,
                                      iter->m_ID);
        } break;
        case NXMRequestInfo::TYPE_FILES: {
          emit nxmFilesAvailable(iter->m_GameName, iter->m_ModID, iter->m_UserData,
                                 result, iter->m_ID);
        } break;
        case NXMRequestInfo::TYPE_GETUPDATES: {
          emit nxmUpdatesAvailable(iter->m_GameName, iter->m_ModID, iter->m_UserData,
                                   result, iter->m_ID);
        } break;
        case NXMRequestInfo::TYPE_FILEINFO: {
          emit nxmFileInfoAvailable(iter->m_GameName, iter->m_ModID, iter->m_FileID,
                                    iter->m_UserData, result, iter->m_ID);
        } break;
        case NXMRequestInfo::TYPE_DOWNLOADURL: {
          emit nxmDownloadURLsAvailable(iter->m_GameName, iter->m_ModID, iter->m_FileID,
                                        iter->m_UserData, result, iter->m_ID);
        } break;
        case NXMRequestInfo::TYPE_ENDORSEMENTS: {
          emit nxmEndorsementsAvailable(iter->m_UserData, result, iter->m_ID);
        } break;
        case NXMRequestInfo::TYPE_TOGGLEENDORSEMENT: {
          emit nxmEndorsementToggled(iter->m_GameName, iter->m_ModID, iter->m_UserData,
                                     result, iter->m_ID);
        } break;
        case NXMRequestInfo::TYPE_TOGGLETRACKING: {
          auto results = result.toMap();
          auto message = results["message"].toString();
          if (message.contains(
                  QRegularExpression("User [0-9]+ is already Tracking Mod: [0-9]+")) ||
              message.contains(
                  QRegularExpression("User [0-9]+ is now Tracking Mod: [0-9]+"))) {
            emit nxmTrackingToggled(iter->m_GameName, iter->m_ModID, iter->m_UserData,
                                    true, iter->m_ID);
          } else if (message.contains(QRegularExpression(
                         "User [0-9]+ is no longer tracking [0-9]+")) ||
                     message.contains(QRegularExpression(
                         "Users is not tracking mod. Unable to untrack."))) {
            emit nxmTrackingToggled(iter->m_GameName, iter->m_ModID, iter->m_UserData,
                                    false, iter->m_ID);
          }
        } break;
        case NXMRequestInfo::TYPE_TRACKEDMODS: {
          emit nxmTrackedModsAvailable(iter->m_UserData, result, iter->m_ID);
        } break;
        case NXMRequestInfo::TYPE_FILEINFO_MD5: {
          emit nxmFileInfoFromMd5Available(iter->m_GameName, iter->m_UserData, result,
                                           iter->m_ID);
        } break;
        case NXMRequestInfo::TYPE_GAMEINFO: {
          emit nxmGameInfoAvailable(iter->m_GameName, iter->m_UserData, result,
                                    iter->m_ID);
        } break;
        case NXMRequestInfo::TYPE_GRAPHQL:
        case NXMRequestInfo::TYPE_APIPATH: {
          emit nxmApiV2Available(iter->m_UserData, result, iter->m_ID);
        } break;
        }

        m_User.limits(parseLimits(reply, m_User.limits()));
        emit requestsChanged(getAPIStats(), m_User);
      } else {
        emit nxmRequestFailed(iter->m_GameName, iter->m_ModID, iter->m_FileID,
                              iter->m_UserData, iter->m_ID, reply->error(),
                              tr("invalid response"));
      }
    }
  }
}

void NexusInterface::requestFinished()
{
  QNetworkReply* reply = static_cast<QNetworkReply*>(sender());
  for (std::list<NXMRequestInfo>::iterator iter = m_ActiveRequest.begin();
       iter != m_ActiveRequest.end(); ++iter) {
    if (iter->m_Reply == reply) {
      iter->m_Timeout->stop();
      iter->m_Timeout->deleteLater();
      requestFinished(iter);
      iter->m_Reply->deleteLater();
      m_ActiveRequest.erase(iter);
      nextRequest();
      return;
    }
  }
}

void NexusInterface::requestError(QNetworkReply::NetworkError)
{
  QNetworkReply* reply = qobject_cast<QNetworkReply*>(sender());
  if (reply == nullptr) {
    log::warn("invalid sender type");
    return;
  }

  log::error("request ({}) error: {} ({})", withoutQuery(reply->url().toString()),
             withoutQuery(reply->errorString()), reply->error());
}

void NexusInterface::requestTimeout()
{
  QTimer* timer = qobject_cast<QTimer*>(sender());
  if (timer == nullptr) {
    log::warn("invalid sender type");
    return;
  }
  for (std::list<NXMRequestInfo>::iterator iter = m_ActiveRequest.begin();
       iter != m_ActiveRequest.end(); ++iter) {
    if (iter->m_Timeout == timer) {
      // this abort causes a "request failed" which cleans up the rest
      iter->m_Reply->abort();
      return;
    }
  }
}

APIUserAccount NexusInterface::getAPIUserAccount() const
{
  return m_User;
}

APIStats NexusInterface::getAPIStats() const
{
  APIStats stats;
  stats.requestsQueued = m_RequestQueue.size();

  return stats;
}

// MO2 Revamped: the API's address; MO2R_NEXUS_API_BASE replaces it for tests
// against a local stub (a fake 429), only in a dev build (a version on the dev
// channel: alpha, dev...) and only with an address on this computer, so the
// API key never goes anywhere else. A release build ignores it
QString NexusInterface::apiBaseFor(const QString& value, bool devBuild)
{
  const QString test = NexusOAuthCore::apiBaseOverride(value, devBuild);
  if (!test.isEmpty()) {
    log::warn("Nexus API requests go to the test address {}", test);
    return test;
  }
  if (!value.isEmpty()) {
    log::warn("MO2R_NEXUS_API_BASE is ignored: {}",
              devBuild ? "only an http address on 127.0.0.1 or localhost is taken"
                       : "only a dev build takes it");
  }
  return QStringLiteral("https://api.nexusmods.com");
}

QString NexusInterface::apiBase()
{
  // a test server (NexusOAuthCore::setTestServer) comes first
  if (const QString test = NexusOAuthCore::testServer(); !test.isEmpty()) {
    return test;
  }
  static const QString base = apiBaseFor(
      qEnvironmentVariable("MO2R_NEXUS_API_BASE").trimmed(),
      SelfUpdater::buildChannel() == SelfUpdater::UpdateChannel::Dev);
  return base;
}

namespace
{
QString get_management_url()
{
  return NexusInterface::apiBase() + QStringLiteral("/v1");
}
}  // namespace

NexusInterface::NXMRequestInfo::NXMRequestInfo(
    int modID, NexusInterface::NXMRequestInfo::Type type, QVariant userData,
    const QString& subModule, MOBase::IPluginGame const* game)
    : m_ModID(modID), m_ModVersion("0"), m_FileID(0), m_Reply(nullptr), m_Type(type),
      m_UpdatePeriod(UpdatePeriod::NONE), m_UserData(userData), m_Timeout(nullptr),
      m_Reroute(false), m_ID(s_NextID.fetchAndAddAcquire(1)),
      m_URL(get_management_url()), m_SubModule(subModule),
      m_GameName(game->gameNexusName()),
      m_Endorse(false), m_Track(false), m_Hash(QByteArray())
{}

NexusInterface::NXMRequestInfo::NXMRequestInfo(
    int modID, QString modVersion, NexusInterface::NXMRequestInfo::Type type,
    QVariant userData, const QString& subModule, MOBase::IPluginGame const* game)
    : m_ModID(modID), m_ModVersion(modVersion), m_FileID(0), m_Reply(nullptr),
      m_Type(type), m_UpdatePeriod(UpdatePeriod::NONE), m_UserData(userData),
      m_Timeout(nullptr), m_Reroute(false), m_ID(s_NextID.fetchAndAddAcquire(1)),
      m_URL(get_management_url()), m_SubModule(subModule),
      m_GameName(game->gameNexusName()),
      m_Endorse(false), m_Track(false), m_Hash(QByteArray())
{}

NexusInterface::NXMRequestInfo::NXMRequestInfo(Type type, QVariant userData,
                                               const QString& subModule,
                                               MOBase::IPluginGame const* game)
    : m_ModID(0), m_ModVersion("0"), m_FileID(0), m_Reply(nullptr), m_Type(type),
      m_UpdatePeriod(UpdatePeriod::NONE), m_UserData(userData), m_Timeout(nullptr),
      m_Reroute(false), m_ID(s_NextID.fetchAndAddAcquire(1)),
      m_URL(get_management_url()), m_SubModule(subModule),
      m_GameName(game->gameNexusName()),
      m_Endorse(false), m_Track(false), m_Hash(QByteArray())
{}

NexusInterface::NXMRequestInfo::NXMRequestInfo(
    int modID, int fileID, NexusInterface::NXMRequestInfo::Type type, QVariant userData,
    const QString& subModule, MOBase::IPluginGame const* game)
    : m_ModID(modID), m_ModVersion("0"), m_FileID(fileID), m_Reply(nullptr),
      m_Type(type), m_UpdatePeriod(UpdatePeriod::NONE), m_UserData(userData),
      m_Timeout(nullptr), m_Reroute(false), m_ID(s_NextID.fetchAndAddAcquire(1)),
      m_URL(get_management_url()), m_SubModule(subModule),
      m_GameName(game->gameNexusName()),
      m_Endorse(false), m_Track(false), m_Hash(QByteArray())
{}

NexusInterface::NXMRequestInfo::NXMRequestInfo(Type type, QVariant userData,
                                               const QString& subModule)
    : m_ModID(0), m_ModVersion("0"), m_FileID(0), m_Reply(nullptr), m_Type(type),
      m_UpdatePeriod(UpdatePeriod::NONE), m_UserData(userData), m_Timeout(nullptr),
      m_Reroute(false), m_ID(s_NextID.fetchAndAddAcquire(1)),
      m_URL(get_management_url()), m_SubModule(subModule),
      m_GameName(""), m_Endorse(false), m_Track(false), m_Hash(QByteArray())
{}

NexusInterface::NXMRequestInfo::NXMRequestInfo(
    UpdatePeriod period, NexusInterface::NXMRequestInfo::Type type, QVariant userData,
    const QString& subModule, MOBase::IPluginGame const* game)
    : m_ModID(0), m_ModVersion("0"), m_FileID(0), m_Reply(nullptr), m_Type(type),
      m_UpdatePeriod(period), m_UserData(userData), m_Timeout(nullptr),
      m_Reroute(false), m_ID(s_NextID.fetchAndAddAcquire(1)),
      m_URL(get_management_url()), m_SubModule(subModule),
      m_GameName(game->gameNexusName()),
      m_Endorse(false), m_Track(false), m_Hash(QByteArray())
{}

NexusInterface::NXMRequestInfo::NXMRequestInfo(
    QByteArray& hash, NexusInterface::NXMRequestInfo::Type type, QVariant userData,
    const QString& subModule, MOBase::IPluginGame const* game)
    : m_ModID(0), m_ModVersion("0"), m_FileID(0), m_Reply(nullptr), m_Type(type),
      m_UpdatePeriod(UpdatePeriod::NONE), m_UserData(userData), m_Timeout(nullptr),
      m_Reroute(false), m_ID(s_NextID.fetchAndAddAcquire(1)),
      m_URL(get_management_url()), m_SubModule(subModule),
      m_GameName(game->gameNexusName()),
      m_Endorse(false), m_Track(false), m_Hash(hash)
{}
