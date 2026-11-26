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

#ifndef NEXUSINTERFACE_H
#define NEXUSINTERFACE_H

#include "apiuseraccount.h"
#include "plugincontainer.h"

#include <imodrepositorybridge.h>
#include <utility.h>
#include <versioninfo.h>

#include <QJsonObject>
#include <QNetworkDiskCache>
#include <QNetworkReply>
#include <QDateTime>
#include <QQueue>
#include <QTimer>
#include <QVariant>

#include <functional>
#include <list>
#include <set>
#include <vector>

namespace MOBase
{
class IPluginGame;
}

class NexusInterface;
class NXMAccessManager;
class Settings;

/**
 * @brief convenience class to make nxm requests easier
 * usually, all objects that started a nxm request will be signaled if one finished.
 * Therefore, the objects need to store the id of the requests they started and then
 *filter the result. NexusBridge does this automatically. Users connect to the signals
 *of NexusBridge they intend to handle and only receive the signals the caused
 **/
class NexusBridge : public MOBase::IModRepositoryBridge
{

  Q_OBJECT

public:
  NexusBridge(PluginContainer* pluginContainer, const QString& subModule = "");

  /**
   * @brief request description for a mod
   *
   * @param modID id of the mod caller is interested in
   * @param userData user data to be returned with the result
   * @param url the url to request from
   **/
  virtual void requestDescription(QString gameName, int modID, QVariant userData);

  /**
   * @brief request a list of the files belonging to a mod
   *
   * @param modID id of the mod caller is interested in
   * @param userData user data to be returned with the result
   **/
  virtual void requestFiles(QString gameName, int modID, QVariant userData);

  /**
   * @brief request info about a single file of a mod
   *
   * @param modID id of the mod caller is interested in
   * @param fileID id of the file the caller is interested in
   * @param userData user data to be returned with the result
   **/
  virtual void requestFileInfo(QString gameName, int modID, int fileID,
                               QVariant userData);

  /**
   * @brief request the download url of a file
   *
   * @param modID id of the mod caller is interested in
   * @param fileID id of the file the caller is interested in
   * @param userData user data to be returned with the result
   **/
  virtual void requestDownloadURL(QString gameName, int modID, int fileID,
                                  QVariant userData);

  /**
   * @brief requestToggleEndorsement
   * @param modID id of the mod caller is interested in
   * @param userData user data to be returned with the result
   */
  virtual void requestToggleEndorsement(QString gameName, int modID, QString modVersion,
                                        bool endorse, QVariant userData);

  /**
   * @brief requestToggleTracking
   * @param modID id of the mod caller is interested in
   * @param userData user data to be returned with the result
   */
  virtual void requestToggleTracking(QString gameName, int modID, bool track,
                                     QVariant userData);

  /**
   * @brief requestGameInfo
   * @param userData user data to be returned with the result
   */
  virtual void requestGameInfo(QString gameName, QVariant userData);

public slots:

  void nxmDescriptionAvailable(QString gameName, int modID, QVariant userData,
                               QVariant resultData, int requestID);
  void nxmFilesAvailable(QString gameName, int modID, QVariant userData,
                         QVariant resultData, int requestID);
  void nxmFileInfoAvailable(QString gameName, int modID, int fileID, QVariant userData,
                            QVariant resultData, int requestID);
  void nxmDownloadURLsAvailable(QString gameName, int modID, int fileID,
                                QVariant userData, QVariant resultData, int requestID);
  void nxmEndorsementsAvailable(QVariant userData, QVariant resultData, int requestID);
  void nxmEndorsementToggled(QString gameName, int modID, QVariant userData,
                             QVariant resultData, int requestID);
  void nxmTrackedModsAvailable(QVariant userData, QVariant resultData, int requestID);
  void nxmTrackingToggled(QString gameName, int modID, QVariant userData, bool tracked,
                          int requestID);
  void nxmGameInfoAvailable(QString gameName, QVariant userData, QVariant resultData,
                            int requestID);
  void nxmRequestFailed(QString gameName, int modID, int fileID, QVariant userData,
                        int requestID, int errorCode, const QString& errorMessage);

private:
  NexusInterface* m_Interface;
  QString m_SubModule;
  std::set<int> m_RequestIDs;
};

/**
 * @brief Makes asynchronous requests to the nexus API
 *
 * This class can be used to make asynchronous requests to the Nexus API.
 * Currently, responses are sent to all receivers that have sent a request of the
 *relevant type, so the recipient has to filter the response by the id returned when
 *making the request
 **/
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

  // Nexus file category IDs (MAIN, OLD etc), not to be confused with mod categories
  // (Armors, Texture etc).
  enum FileStatus
  {
    MAIN          = 1,
    UPDATE        = 2,
    OPTIONAL_FILE = 3,  // actual string version is "OPTIONAL", but that is already
                        // defined as a macro in minwindef.h
    OLD_VERSION     = 4,
    MISCELLANEOUS   = 5,
    REMOVED         = 6,
    ARCHIVED        = 7,
    ARCHIVED_HIDDEN = 1000  // Archived files can be hidden by authors so if they aren't
                            // listed we can assume they were hidden.
  };

public:
  static APILimits defaultAPILimits();

  // MO2 Revamped: a refusal code Nexus gives in an answer's "message"
  // (IS_OWN_MOD, NOT_DOWNLOADED_MOD...) as a sentence for the user; empty
  // for anything else
  static QString knownProblem(const QString& code);
  // the code behind a sentence knownProblem() gave, empty for any other text
  static QString problemCode(const QString& text);
  // MO2 Revamped: a header that isn't there keeps the value of base
  static APILimits parseLimits(const QNetworkReply* reply,
                               const APILimits& base = defaultAPILimits());
  static APILimits parseLimits(const QList<QNetworkReply::RawHeaderPair>& headers,
                               const APILimits& base = defaultAPILimits());

  NexusInterface(Settings* s);
  ~NexusInterface();

  static NexusInterface& instance();

  // the API's address ("https://api.nexusmods.com", no trailing slash); the
  // test server's (NexusOAuthCore::setTestServer) when one is set
  static QString apiBase();
  // MO2R_NEXUS_API_BASE: `value` replaces the API's address in a dev build when
  // it is http on this computer; public for the test
  static QString apiBaseFor(const QString& value, bool devBuild);

  // MO2 Revamped: whether instance() may be called (the instance wizard of a
  // first start runs before it exists)
  static bool exists();

  /**
   * @return the access manager object used to connect to nexus
   **/
  NXMAccessManager* getAccessManager();

  /**
   * @brief cleanup this interface. this is destructive, afterwards it can't be used
   * again
   */
  void cleanup();

  /**
   * @brief clear webcache and cookies associated with this access manager
   */
  void clearCache();

  /**
   * @brief request description for a mod
   *
   * @param gameName the game short name to support multiple game sources
   * @param modID id of the mod caller is interested in (assumed to be for the current
   *game)
   * @param receiver the object to receive the result asynchronously via a signal
   *(nxmDescriptionAvailable)
   * @param userData user data to be returned with the result
   * @return int an id to identify the request
   **/
  int requestDescription(QString gameName, int modID, QObject* receiver,
                         QVariant userData, const QString& subModule)
  {
    return requestDescription(gameName, modID, receiver, userData, subModule,
                              getGame(gameName));
  }

  /**
   * @brief request description for a mod
   *
   * @param gameName the game short name to support multiple game sources
   * @param modID id of the mod caller is interested in
   * @param receiver the object to receive the result asynchronously via a signal
   *(nxmDescriptionAvailable)
   * @param userData user data to be returned with the result
   * @param game Game with which the mod is associated
   * @return int an id to identify the request
   **/
  int requestDescription(QString gameName, int modID, QObject* receiver,
                         QVariant userData, const QString& subModule,
                         MOBase::IPluginGame const* game);

  /**
   * @brief request description for a mod
   *
   * @param gameName the game short name to support multiple game sources
   * @param modID id of the mod caller is interested in (assumed to be for the current
   *game)
   * @param receiver the object to receive the result asynchronously via a signal
   *(nxmModInfoAvailable)
   * @param userData user data to be returned with the result
   * @return int an id to identify the request
   **/
  int requestModInfo(QString gameName, int modID, QObject* receiver, QVariant userData,
                     const QString& subModule)
  {
    return requestModInfo(gameName, modID, receiver, userData, subModule,
                          getGame(gameName));
  }

  /**
   * @brief request mod info
   *
   * @param gameName the game short name to support multiple game sources
   * @param modID id of the mod caller is interested in
   * @param receiver the object to receive the result asynchronously via a signal
   *(nxmModInfoAvailable)
   * @param userData user data to be returned with the result
   * @param game Game with which the mod is associated
   * @return int an id to identify the request
   **/
  int requestModInfo(QString gameName, int modID, QObject* receiver, QVariant userData,
                     const QString& subModule, MOBase::IPluginGame const* game);

  int requestUpdateInfo(QString gameName, NexusInterface::UpdatePeriod period,
                        QObject* receiver, QVariant userData, const QString& subModule)
  {
    return requestUpdateInfo(gameName, period, receiver, userData, subModule,
                             getGame(gameName));
  }

  int requestUpdateInfo(QString gameName, NexusInterface::UpdatePeriod period,
                        QObject* receiver, QVariant userData, const QString& subModule,
                        const MOBase::IPluginGame* game);

  /**
   * @brief request nexus descriptions for multiple mods at once
   * @param modID id of the mod the caller is interested in
   * @param receiver the object to receive the result asynchronously via a signal
   * (nxmDescriptionAvailable)
   * @param userData user data to be returned with the result
   * @param gameName the game with which the mods are associated
   * @return int an id to identify the request
   */
  int requestUpdates(const int& modID, QObject* receiver, QVariant userData,
                     QString gameName, const QString& subModule);

  /**
   * @brief request a list of the files belonging to a mod
   *
   * @param gameName the game short name to support multiple game sources
   * @param modID id of the mod caller is interested in (assumed to be for the current
   *game)
   * @param receiver the object to receive the result asynchronously via a signal
   *(nxmFilesAvailable)
   * @param userData user data to be returned with the result
   * @return int an id to identify the request
   **/
  int requestFiles(QString gameName, int modID, QObject* receiver, QVariant userData,
                   const QString& subModule)
  {
    return requestFiles(gameName, modID, receiver, userData, subModule,
                        getGame(gameName));
  }

  /**
   * @brief request a list of the files belonging to a mod
   *
   * @param gameName the game short name to support multiple game sources
   * @param modID id of the mod caller is interested in
   * @param receiver the object to receive the result asynchronously via a signal
   *(nxmFilesAvailable)
   * @param userData user data to be returned with the result
   * @param game the game with which the mods are associated
   * @return int an id to identify the request
   **/
  int requestFiles(QString gameName, int modID, QObject* receiver, QVariant userData,
                   const QString& subModule, MOBase::IPluginGame const* game);

  /**
   * @brief request info about a single file of a mod
   *
   * @param gameName name of the game short name to request the download from
   * @param modID id of the mod caller is interested in (assumed to be for the current
   *game)
   * @param fileID id of the file the caller is interested in
   * @param receiver the object to receive the result asynchronously via a signal
   *(nxmFilesAvailable)
   * @param userData user data to be returned with the result
   * @return int an id to identify the request
   **/
  int requestFileInfo(QString gameName, int modID, int fileID, QObject* receiver,
                      QVariant userData, const QString& subModule);

  /**
   * @brief request the download url of a file
   *
   * @param gameName the game short name to support multiple game sources
   * @param modID id of the mod caller is interested in (assumed to be for the current
   *game)
   * @param fileID id of the file the caller is interested in
   * @param receiver the object to receive the result asynchronously via a signal
   *(nxmFilesAvailable)
   * @param userData user data to be returned with the result
   * @return int an id to identify the request
   **/
  int requestDownloadURL(QString gameName, int modID, int fileID, QObject* receiver,
                         QVariant userData, const QString& subModule)
  {
    // MO2 Revamped: strict (see findGamePlugin())
    return requestDownloadURL(gameName, modID, fileID, receiver, userData, subModule,
                              findGamePlugin(gameName));
  }

  /**
   * @brief request the download url of a file
   *
   * @param gameName the game short name to support multiple game sources
   * @param modID id of the mod caller is interested in
   * @param fileID id of the file the caller is interested in
   * @param receiver the object to receive the result asynchronously via a signal
   *(nxmFilesAvailable)
   * @param userData user data to be returned with the result
   * @param game the game with which the mods are associated
   * @return int an id to identify the request
   **/
  int requestDownloadURL(QString gameName, int modID, int fileID, QObject* receiver,
                         QVariant userData, const QString& subModule,
                         MOBase::IPluginGame const* game);

  int requestEndorsementInfo(QObject* receiver, QVariant userData,
                             const QString& subModule);

  /**
   * @param gameName the game short name to support multiple game sources
   * @brief toggle endorsement state of the mod
   * @param modID id of the mod (assumed to be for the current game)
   * @param endorse true if the mod should be endorsed, false for un-endorse
   * @param receiver the object to receive the result asynchronously via a signal
   * (nxmFilesAvailable)
   * @param userData user data to be returned with the result
   * @return int an id to identify the request
   */
  int requestToggleEndorsement(QString gameName, int modID, QString modVersion,
                               bool endorse, QObject* receiver, QVariant userData,
                               const QString& subModule)
  {
    return requestToggleEndorsement(gameName, modID, modVersion, endorse, receiver,
                                    userData, subModule, getGame(gameName));
  }

  /**
   * @param gameName the game short name to support multiple game sources
   * @brief toggle endorsement state of the mod
   * @param modID id of the mod
   * @param endorse true if the mod should be endorsed, false for un-endorse
   * @param receiver the object to receive the result asynchronously via a signal
   * (nxmFilesAvailable)
   * @param userData user data to be returned with the result
   * @param game the game with which the mods are associated
   * @return int an id to identify the request
   */
  int requestToggleEndorsement(QString gameName, int modID, QString modVersion,
                               bool endorse, QObject* receiver, QVariant userData,
                               const QString& subModule,
                               MOBase::IPluginGame const* game);

  int requestTrackingInfo(QObject* receiver, QVariant userData,
                          const QString& subModule);

  /**
   * @param gameName the game short name to support multiple game sources
   * @brief toggle tracking state of the mod
   * @param modID id of the mod
   * @param track true if the mod should be tracked, false for not tracked
   * @param receiver the object to receive the result asynchronously via a signal
   * (nxmFilesAvailable)
   * @param userData user data to be returned with the result
   * @param game the game with which the mods are associated
   * @return int an id to identify the request
   */
  int requestToggleTracking(QString gameName, int modID, bool track, QObject* receiver,
                            QVariant userData, const QString& subModule)
  {
    return requestToggleTracking(gameName, modID, track, receiver, userData, subModule,
                                 getGame(gameName));
  }

  /**
   * @param gameName the game short name to support multiple game sources
   * @brief toggle tracking state of the mod
   * @param modID id of the mod
   * @param track true if the mod should be tracked, false for not tracked
   * @param receiver the object to receive the result asynchronously via a signal
   * (nxmFilesAvailable)
   * @param userData user data to be returned with the result
   * @param game the game with which the mods are associated
   * @return int an id to identify the request
   */
  int requestToggleTracking(QString gameName, int modID, bool track, QObject* receiver,
                            QVariant userData, const QString& subModule,
                            MOBase::IPluginGame const* game);

  /**
   * @param gameName the game short name to support multiple game sources
   * @brief toggle tracking state of the mod
   * @param modID id of the mod
   * @param track true if the mod should be tracked, false for not tracked
   * @param receiver the object to receive the result asynchronously via a signal
   * (nxmFilesAvailable)
   * @param userData user data to be returned with the result
   * @param game the game with which the mods are associated
   * @return int an id to identify the request
   */
  int requestGameInfo(QString gameName, QObject* receiver, QVariant userData,
                      const QString& subModule)
  {
    return requestGameInfo(gameName, receiver, userData, subModule, getGame(gameName));
  }

  /**
   * @param gameName the game short name to support multiple game sources
   * @brief toggle tracking state of the mod
   * @param modID id of the mod
   * @param track true if the mod should be tracked, false for not tracked
   * @param receiver the object to receive the result asynchronously via a signal
   * (nxmFilesAvailable)
   * @param userData user data to be returned with the result
   * @param game the game with which the mods are associated
   * @return int an id to identify the request
   */
  int requestGameInfo(QString gameName, QObject* receiver, QVariant userData,
                      const QString& subModule, MOBase::IPluginGame const* game);

  /**
   *
   */
  int requestInfoFromMd5(QString gameName, QByteArray& hash, QObject* receiver,
                         QVariant userData, const QString& subModule)
  {
    // MO2 Revamped: strict (see findGamePlugin())
    return requestInfoFromMd5(gameName, hash, receiver, userData, subModule,
                              findGamePlugin(gameName));
  }

  /**
   *
   */
  int requestInfoFromMd5(QString gameName, QByteArray& hash, QObject* receiver,
                         QVariant userData, const QString& subModule,
                         MOBase::IPluginGame const* game);

  // MO2 Revamped: a query to the GraphQL API (v2), through the same queue,
  // key and limits as the other requests; the answer comes in
  // nxmApiV2Available() with the returned id, a failure in nxmRequestFailed()
  int requestGraphQL(const QString& query, const QJsonObject& variables,
                     QVariant userData, const QString& subModule);

  // MO2 Revamped: a GET of a path of the API ("/v2/collections/.../download_link"),
  // answered as requestGraphQL() is
  int requestApiPath(const QString& path, QVariant userData, const QString& subModule);

  /**
   * @param directory the directory to store cache files
   **/
  void setCacheDirectory(const QString& directory);

  /**
   * @brief called when the log-in completes. This was, requests waiting for the log-in
   * can be run
   */
  void loginCompleted();

  std::vector<std::pair<QString, QString>>
  getGameChoices(const MOBase::IPluginGame* game);

  APIUserAccount getAPIUserAccount() const;
  APIStats getAPIStats() const;

public:
  /**
   * @brief guess the mod id from a filename as delivered by Nexus
   * @param fileName name of the file
   * @return the guessed mod id
   * @note this currently doesn't fit well with the remaining interface but this is the
   * best place for the function
   */
  static void interpretNexusFileName(const QString& fileName, QString& modName,
                                     int& modID, bool query);

  /**
   * @brief reads a file name as Nexus names its downloads now:
   *        "Name 541 2.3.8.1 2026-10-30T02-01Z luvfLW3w9.zip"
   * @param month the month of the date in the name, if wanted
   * @return false if the file name has another form; nothing is changed then
   */
  static bool parseCurrentNexusFileName(const QString& fileName, QString& modName,
                                        int& modID, QString& version,
                                        int* month = nullptr);

  /**
   * @brief get the currently managed game
   */
  MOBase::IPluginGame const* managedGame() const;

  /**
   * @brief Get the nexus page for the current game
   *
   * Arguably, this should optionally take a gameplugin pointer
   */
  QString getGameURL(QString gameName) const;

  /**
   * @brief Get the URL for the mod web page
   * @param modID
   */
  QString getModURL(int modID, QString gameName) const;

  void setPluginContainer(PluginContainer* pluginContainer);

  // the plugin of gameName, or the managed game when no plugin has that name
  // (public: the inline requests above call it)
  MOBase::IPluginGame* getGame(QString gameName) const;
  // MO2 Revamped: the plugin of gameName, nullptr when no plugin has it (an
  // empty name is the managed game)
  MOBase::IPluginGame* findGamePlugin(QString gameName) const;

  // the game plugins a request's game name is matched against; the plugin
  // container's unless this is set (only the tests set it)
  void setGamePluginSource(std::function<std::vector<MOBase::IPluginGame*>()> source);

signals:

  void requestNXMDownload(const QString& url);

  void needLogin();

  void nxmDescriptionAvailable(QString gameName, int modID, QVariant userData,
                               QVariant resultData, int requestID);
  void nxmModInfoAvailable(QString gameName, int modID, QVariant userData,
                           QVariant resultData, int requestID);
  void nxmUpdateInfoAvailable(QString gameName, QVariant userData, QVariant resultData,
                              int requestID);
  void nxmUpdatesAvailable(QString gameName, int modID, QVariant userData,
                           QVariant resultData, int requestID);
  void nxmFilesAvailable(QString gameName, int modID, QVariant userData,
                         QVariant resultData, int requestID);
  void nxmFileInfoAvailable(QString gameName, int modID, int fileID, QVariant userData,
                            QVariant resultData, int requestID);
  void nxmFileInfoFromMd5Available(QString gameName, QVariant userData,
                                   QVariant resultData, int requestID);
  void nxmDownloadURLsAvailable(QString gameName, int modID, int fileID,
                                QVariant userData, QVariant resultData, int requestID);
  void nxmEndorsementsAvailable(QVariant userData, QVariant resultData, int requestID);
  void nxmEndorsementToggled(QString gameName, int modID, QVariant userData,
                             QVariant resultData, int requestID);
  void nxmTrackedModsAvailable(QVariant userData, QVariant resultData, int requestID);
  void nxmTrackingToggled(QString gameName, int modID, QVariant userData, bool tracked,
                          int requestID);
  void nxmGameInfoAvailable(QString gameName, QVariant userData, QVariant resultData,
                            int requestID);
  // the answer to requestGraphQL() or requestApiPath()
  void nxmApiV2Available(QVariant userData, QVariant resultData, int requestID);
  void nxmRequestFailed(QString gameName, int modID, int fileID, QVariant userData,
                        int requestID, int errorCode, const QString& errorString);
  // a queued request dropped at the rate limit: apart from nxmRequestFailed,
  // which shows a message for each one, and an update check can queue hundreds
  void nxmRequestDropped(QString gameName, int modID, int fileID, QVariant userData,
                         int requestID, int errorCode, const QString& errorString);
  void requestsChanged(const APIStats& stats, const APIUserAccount& user);
  // MO2 Revamped: Nexus answered 429 (too many requests); the queue waits
  // until `until` and goes on by itself. Emitted once per pause
  void requestsPaused(const QDateTime& until);

public slots:

  void setUserAccount(const APIUserAccount& user);

private slots:

  void requestFinished();
  void requestError(QNetworkReply::NetworkError error);
  void requestTimeout();

  void downloadRequestedNXM(const QString& url);

private:
  struct NXMRequestInfo
  {
    int m_ModID;
    QString m_ModVersion;
    int m_FileID;
    QNetworkReply* m_Reply;
    enum Type
    {
      TYPE_DESCRIPTION,
      TYPE_MODINFO,
      TYPE_FILES,
      TYPE_FILEINFO,
      TYPE_DOWNLOADURL,
      TYPE_ENDORSEMENTS,
      TYPE_TOGGLEENDORSEMENT,
      TYPE_GETUPDATES,
      TYPE_CHECKUPDATES,
      TYPE_TOGGLETRACKING,
      TYPE_TRACKEDMODS,
      TYPE_FILEINFO_MD5,
      TYPE_GAMEINFO,
      TYPE_GRAPHQL,
      TYPE_APIPATH,
    } m_Type;
    UpdatePeriod m_UpdatePeriod;
    QVariant m_UserData;
    QTimer* m_Timeout;
    QString m_URL;
    QString m_SubModule;
    QString m_GameName;
    bool m_Reroute;
    int m_ID;
    int m_Endorse;
    int m_Track;
    QByteArray m_Hash;
    // the body of a GraphQL request, the path of an API path request
    QByteArray m_Body;
    QString m_Path;
    QMap<QNetworkReply::NetworkError, QList<int>> m_AllowedErrors;
    // (MO2 Revamped: false until a request says otherwise; no constructor
    // set it, so the log of a request's error came and went with whatever
    // the memory held)
    bool m_IgnoreGenericErrorHandler = false;
    // MO2 Revamped: how many times Nexus answered 429 to this request
    int m_RateLimited = 0;
    // MO2 Revamped: sent again once after Nexus refused the sign-in's token
    bool m_AuthRetried = false;
    // MO2 Revamped: which of the sign-in's access tokens it was sent with
    quint64 m_TokenGeneration = 0;

    NXMRequestInfo(int modID, Type type, QVariant userData, const QString& subModule,
                   MOBase::IPluginGame const* game);
    NXMRequestInfo(int modID, QString modVersion, Type type, QVariant userData,
                   const QString& subModule, MOBase::IPluginGame const* game);
    NXMRequestInfo(int modID, int fileID, Type type, QVariant userData,
                   const QString& subModule, MOBase::IPluginGame const* game);
    NXMRequestInfo(Type type, QVariant userData, const QString& subModule,
                   MOBase::IPluginGame const* game);
    NXMRequestInfo(Type type, QVariant userData, const QString& subModule);
    NXMRequestInfo(UpdatePeriod period, Type type, QVariant userData,
                   const QString& subModule, MOBase::IPluginGame const* game);
    NXMRequestInfo(QByteArray& hash, Type type, QVariant userData,
                   const QString& subModule, MOBase::IPluginGame const* game);

  private:
    static QAtomicInt s_NextID;
  };

  static const int MAX_ACTIVE_DOWNLOADS = 6;

public:
  // MO2 Revamped: when the queue goes on after a 429; invalid when it isn't
  // waiting
  QDateTime pausedUntil() const;

  // when the queue may go on after a 429, from Retry-After or the X-RL reset
  // headers, else from a growing wait (`attempt` from 1); public for the test
  static QDateTime resumeTimeAfter429(const QList<QNetworkReply::RawHeaderPair>& headers,
                                      bool exhausted, int attempt,
                                      const QDateTime& now);

  // when the queue goes on after the requests are used up: the time Nexus gave
  // for its next hourly count (5 s later), else its daily one, else five minutes
  // past the next full hour (UTC, as Nexus counts); public for the test
  static QDateTime resumeTimeWhenUsedUp(const QDateTime& hourlyReset,
                                        const QDateTime& dailyReset,
                                        const QDateTime& now);

  // the X-RL-Hourly-Reset and X-RL-Daily-Reset times of a reply, invalid
  // when it has none; public for the test
  static void readResetTimes(const QList<QNetworkReply::RawHeaderPair>& headers,
                             QDateTime& hourly, QDateTime& daily);

private:
  // waits until `until` before sending anything more
  void pauseRequests(const QDateTime& until);
  QDateTime m_PausedUntil;
  QTimer* m_ResumeTimer = nullptr;
  // MO2 Revamped: after a pause one request goes alone; the others follow
  // once Nexus answers it with something other than 429
  bool m_Probing = false;
  // MO2 Revamped: the queue waits while the Nexus sign-in's access token is
  // renewed
  bool m_WaitingForToken = false;
  // when Nexus said its hourly and daily counts start again (last reply)
  QDateTime m_HourlyReset, m_DailyReset;

  void nextRequest();
  void requestFinished(std::list<NXMRequestInfo>::iterator iter);
  // MO2 Revamped: a request for a game no plugin has fails: the receiver's
  // nxmRequestFailed() gets the returned id with "No game plugin for <name>."
  int failNoGamePlugin(const QString& gameName, int modID, int fileID,
                       QObject* receiver, QVariant userData, const QString& subModule);
  std::vector<MOBase::IPluginGame*> gamePlugins() const;

private:
  QNetworkDiskCache* m_DiskCache;
  NXMAccessManager* m_AccessManager;
  std::list<NXMRequestInfo> m_ActiveRequest;
  QQueue<NXMRequestInfo> m_RequestQueue;
  MOBase::VersionInfo m_MOVersion;
  PluginContainer* m_PluginContainer;
  std::function<std::vector<MOBase::IPluginGame*>()> m_GamePluginSource;
  APIUserAccount m_User;
};

#endif  // NEXUSINTERFACE_H
