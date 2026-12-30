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

#ifndef DOWNLOADMANAGER_H
#define DOWNLOADMANAGER_H

#include "downloadbudget.h"
#include "downloadmeta.h"
#include "serverinfo.h"
#include <QElapsedTimer>
#include <QFile>
#include <QFileSystemWatcher>
#include <QMap>
#include <QSet>
#include <QNetworkReply>
#include <QObject>
#include <QQueue>
#include <QSettings>
#include <QStringList>
#include <QTime>
#include <QTimer>
#include <QUrl>
#include <QVector>
#include <boost/accumulators/accumulators.hpp>
#include <boost/accumulators/statistics.hpp>
#include <boost/accumulators/statistics/rolling_mean.hpp>
#include <boost/signals2.hpp>
#include <idownloadmanager.h>
#include <modrepositoryfileinfo.h>
#include <optional>
#include <set>
#include <utility>
#include <vector>
using namespace boost::accumulators;

namespace MOBase
{
class IPluginGame;
}

class IDownloadHost;
class PluginContainer;

/*!
 * \brief manages downloading of files and provides progress information for gui
 *elements
 **/
class DownloadManager : public QObject
{
  Q_OBJECT

public:
  enum DownloadState
  {
    STATE_STARTED = 0,
    STATE_DOWNLOADING,
    STATE_CANCELING,
    STATE_PAUSING,
    STATE_CANCELED,
    STATE_PAUSED,
    STATE_ERROR,
    STATE_FETCHINGMODINFO,
    STATE_FETCHINGFILEINFO,
    STATE_FETCHINGMODINFO_MD5,
    STATE_NOFETCH,
    STATE_READY,
    STATE_INSTALLED,
    STATE_UNINSTALLED
  };

private:
  struct DownloadInfo
  {
    ~DownloadInfo() { delete m_FileInfo; }
    accumulator_set<qint64, stats<tag::rolling_mean>> m_DownloadAcc;
    accumulator_set<qint64, stats<tag::rolling_mean>> m_DownloadTimeAcc;
    qint64 m_DownloadLast;
    qint64 m_DownloadTimeLast;
    unsigned int m_DownloadID;
    QString m_FileName;
    // MO2 Revamped: m_FileName is the "unknown" stand-in (neither the link nor
    // the server named the file yet): the answer's Content-Disposition replaces it
    bool m_NameIsFallback = false;
    bool m_AwaitingDuplicateChoice = false;
    QFile m_Output;
    QNetworkReply* m_Reply;
    QElapsedTimer m_StartTime;
    // when the row last showed new progress (ms since m_StartTime)
    qint64 m_ProgressShownAt = -1000;
    // MO2 Revamped: when data last came (ms since m_StartTime), and whether the
    // reply was stopped for sending none for too long (see checkStalledDownloads())
    qint64 m_LastDataAt = 0;
    bool m_Stalled      = false;
    qint64 m_PreResumeSize;
    std::pair<int, QString> m_Progress;
    bool m_HasData;
    DownloadState m_State;
    int m_CurrentUrl;
    QStringList m_Urls;
    qint64 m_ResumePos;
    qint64 m_TotalSize;
    QDateTime m_Created;  // used as a cache in DownloadManager::getFileTime, may not be
                          // valid elsewhere
    QByteArray m_Hash;
    QStringList m_GamesToQuery;
    QString m_RemoteFileName;
    // MO2 Revamped: why it last failed, shown on an "Error" row
    QString m_LastError;

    int m_Tries;
    // A user lookup temporarily borrows the row for several Nexus requests.
    // Restore its original installed/uninstalled state, including on failure.
    std::optional<DownloadState> m_PreQueryState;

    void endQuery()
    {
      m_State = m_PreQueryState.value_or(STATE_READY);
      m_PreQueryState.reset();
    }

    quint32 m_TaskProgressId;

    MOBase::ModRepositoryFileInfo* m_FileInfo{nullptr};

    bool m_Hidden;

    // MO2 Revamped: the list (a Wabbajack list, a collection) this archive was
    // downloaded for, when its .meta names one ("sourceList")
    QString m_SourceList;

    // MO2 Revamped: an archive of a read-only source (the Nolvus archives):
    // listed and installable, but nothing is written, renamed or deleted
    // beside it
    bool m_ReadOnly = false;

    // MO2 Revamped: an empty entry with its id, filled by the caller
    static DownloadInfo* createBlank();

    static DownloadInfo* createNew(const MOBase::ModRepositoryFileInfo* fileInfo,
                                   const QStringList& URLs);
    // MO2 Revamped: what an archive's .meta holds and when the archive was
    // made (downloadlogic.cpp)
    using MetaData = DownloadLogic::MetaData;
    static MetaData readMeta(const QString& filePath);

    // meta: what readMeta() read for this file already, if it did
    static DownloadInfo* createFromMeta(const QString& filePath, bool showHidden,
                                        const QString outputDirectory,
                                        std::optional<uint64_t> fileSize = {},
                                        const MetaData* meta = nullptr);

    /**
     * @brief rename the file
     * this will change the file name as well as the display name. It will automatically
     * append .unfinished to the name if this file is still being downloaded
     * @param newName the new name to setName
     * @param renameFile if true, the file is assumed to exist and renamed. If the file
     *does not yet exist, set this to false
     **/
    void setName(QString newName, bool renameFile);

    bool isPausedState();

    QString currentURL();

  private:
    static unsigned int s_NextDownloadID;

  private:
    DownloadInfo()
        : m_TotalSize(0), m_Hidden(false), m_HasData(false),
          m_DownloadTimeLast(0), m_DownloadLast(0),
          m_DownloadAcc(tag::rolling_window::window_size = 200),
          m_DownloadTimeAcc(tag::rolling_window::window_size = 200)
    {}
  };

  friend class DownloadManagerProxy;

  using SignalDownloadCallback = boost::signals2::signal<void(int)>;

public:
  /**
   * @brief constructor
   *
   * @param host what the manager asks of the rest of the program: the network, Nexus,
   *the games, the questions to the user (see downloadhost.h)
   * @param parent parent object
   **/
  explicit DownloadManager(IDownloadHost* host, QObject* parent);

  ~DownloadManager();

  void setParentWidget(QWidget* w);

  /**
   * @brief determine if a download is currently in progress
   *
   * @return true if there is currently a download in progress
   **/
  bool downloadsInProgress();

  /**
   * @brief determine if a download is currently in progress, does not count paused
   *ones.
   *
   * @return true if there is currently a download in progress (that is not paused
   *already).
   **/
  bool downloadsInProgressNoPause();

  /**
   * @brief set the output directory to write to
   *
   * @param outputDirectory the new output directory
   **/
  void setOutputDirectory(const QString& outputDirectory, const bool refresh = true);

  // MO2 Revamped: folders whose archives are listed too, read-only, each in
  // the group named with it (Nolvus' archives); applied at the next refresh
  void setReadOnlySources(std::vector<std::pair<QString, QString>> sources);

  // whether the download comes from a read-only source
  bool isReadOnly(int index) const;

  /**
   * @brief disables feedback from the downloads file system watcher until
   *endDisableDirWatcher() is called
   *
   **/
  static void startDisableDirWatcher();

  /**
   * @brief re-enables feedback from the downloads file system watcher after
   *startDisableDirWatcher() was called
   **/
  static void endDisableDirWatcher();

  /**
   * @return current download directory
   **/
  QString getOutputDirectory() const { return m_OutputDirectory; }

  /**
   * @brief sets whether hidden files are to be shown after all
   */
  void setShowHidden(bool showHidden);
  // whether the hidden downloads are listed (they aren't loaded otherwise)
  bool showsHidden() const { return m_ShowHidden; }

  void setPluginContainer(PluginContainer* pluginContainer);

  /**
   * @brief download from an already open network connection
   *
   * @param reply the network reply to download from
   * @param fileName the name to use for the file. This may be overridden by the name in
   *the fileInfo-structure or if the http stream specifies a name
   * @param fileInfo information previously retrieved from the nexus network
   * @return true if the download was started, false if it wasn't. The latter currently
   *only happens if there is a duplicate and the user decides not to download again
   **/
  bool addDownload(QNetworkReply* reply, const QStringList& URLs,
                   const QString& fileName, QString gameName, int modID, int fileID = 0,
                   const MOBase::ModRepositoryFileInfo* fileInfo =
                       new MOBase::ModRepositoryFileInfo());

  /**
   * @brief start a download using a nxm-link
   *
   * starts a download using a nxm-link. The download manager will first query the nexus
   * page for file information.
   * @param url a nxm link looking like this: nxm://skyrim/mods/1234/files/4711
   * @todo the game name encoded into the link is currently ignored, all downloads are
   *incorrectly assumed to be for the identified game
   **/
  // MO2 Revamped: announce shows "Download started" once the link is accepted
  // (right game, not already queued or running); off for plugin requests
  void addNXMDownload(const QString& url, bool announce = true);

  /**
   * @brief retrieve the total number of downloads, both finished and unfinished
   *including downloads from previous sessions
   *
   * @return total number of downloads
   **/
  int numTotalDownloads() const;

  /**
   * @brief retrieve number of pending downloads (nexus downloads for which we don't
   * know the name and url yet)
   * @return  number of pending downloads
   */
  int numPendingDownloads() const;

  /**
   * @brief retrieve the info of a pending download
   * @param index index of the pending download (index in the range [0,
   * numPendingDownloads()[)
   * @return pair of modid, fileid
   */
  std::tuple<QString, int, int> getPendingDownload(int index);

  // MO2 Revamped: takes a pending download off the list; the Nexus answers
  // still on their way for it are dropped
  void removePendingDownload(const std::tuple<QString, int, int>& pending);

  /**
   * @brief retrieve the full path to the download specified by index
   *
   * @param index the index to look up
   * @return absolute path of the file
   **/
  QString getFilePath(int index) const;

  /**
   * @brief retrieve a descriptive name of the download specified by index
   *
   * @param index index of the file to look up
   * @return display name of the file
   **/
  QString getDisplayName(int index) const;

  /**
   * @brief retrieve the filename of the download specified by index
   *
   * @param index index of the file to look up
   * @return name of the file
   **/
  QString getFileName(int index) const;

  /**
   * @brief retrieve the file size of the download specified by index
   *
   * @param index index of the file to look up
   * @return size of the file (total size during download)
   */
  qint64 getFileSize(int index) const;

  /**
   * @brief retrieve the creation time of the download specified by index
   * @param index index of the file to look up
   * @return size of the file (total size during download)
   */
  QDateTime getFileTime(int index) const;

  /**
   * @brief retrieve the current progress of the download specified by index
   *
   * @param index index of the file to look up
   * @return progress of the download in percent (integer)
   **/
  std::pair<int, QString> getProgress(int index) const;

  /**
   * @brief retrieve the current state of the download
   *
   * retrieve the current state of the download. A download usually goes through
   * the following states:
   *   started -> downloading -> fetching mod info -> fetching file info -> done
   * in case of downloads started via nxm-link, file information is fetched first
   *
   * @param index index of the file to look up
   * @return the download state
   **/
  DownloadState getState(int index) const;

  // MO2 Revamped: why the download last failed; empty when unknown
  QString getLastError(int index) const;

  /**
   * @param index index of the file to look up
   * @return true if the nexus information for this download is not complete
   **/
  bool isInfoIncomplete(int index) const;

  /**
   * @brief retrieve the nexus mod id of the download specified by index
   *
   * @param index index of the file to look up
   * @return the nexus mod id
   **/
  int getModID(int index) const;

  /**
   * @brief retrieve the displayable game name of the download specified by the index
   *
   * @param index index of the file to look up
   * @return the displayable game name
   **/
  QString getDisplayGameName(int index) const;

  /**
   * @brief retrieve the game name of the downlaod specified by the index
   *
   * @param index index of the file to look up
   * @return the game name
   **/
  QString getGameName(int index) const;

  /**
   * @brief determine if the specified file is supposed to be hidden
   * @param index index of the file to look up
   * @return true if the specified file is supposed to be hidden
   */
  bool isHidden(int index) const;

  /**
   * @brief the list (a Wabbajack list or a collection) the download was made
   *        for, as its .meta names it ("sourceList"), or empty
   */
  QString getSourceList(int index) const;

  /**
   * @brief retrieve all nexus info of the download specified by index
   *
   * @param index index of the file to look up
   * @return the nexus mod information
   **/
  const MOBase::ModRepositoryFileInfo* getFileInfo(int index) const;

  /**
   * @brief mark a download as installed
   *
   * @param index index of the file to mark installed
   */
  void markInstalled(int index);

  void markInstalled(QString download);

  /**
   * @brief mark a download as uninstalled
   *
   * @param index index of the file to mark uninstalled
   */
  void markUninstalled(int index);

  void markUninstalled(QString download);

  /**
   * @brief refreshes the list of downloads
   */
  void refreshList();

public:  // IDownloadManager interface:
  int startDownloadURLs(const QStringList& urls);
  int startDownloadNexusFile(int modID, int fileID);
  QString downloadPath(int id);

  boost::signals2::connection
  onDownloadComplete(const std::function<void(int)>& callback);
  boost::signals2::connection
  onDownloadPaused(const std::function<void(int)>& callback);
  boost::signals2::connection
  onDownloadFailed(const std::function<void(int)>& callback);
  boost::signals2::connection
  onDownloadRemoved(const std::function<void(int)>& callback);

  /**
   * @brief retrieve a download index from the filename
   * @param fileName file to look up
   * @return index of that download or -1 if it wasn't found
   */
  int indexByName(const QString& fileName) const;
  // MO2 Revamped: the archive's own file (with ".unfinished" while it isn't
  // done, and its folder): unlike the name it tells apart two downloads of
  // the same name, and unlike the id it outlives a refresh of the list
  QString getArchivePath(int index) const;
  // the download whose archive is exactly that file, or -1
  int indexByArchive(const QString& archivePath) const;
  int indexByInfo(const DownloadInfo* info) const;

  void pauseAll();

Q_SIGNALS:

  void aboutToUpdate();

  /**
   * @brief signals that the specified download has changed
   *
   * @param row the row that changed. This corresponds to the download index
   **/
  void update(int row);

  /**
   * @brief signals the ui that a message should be displayed
   *
   * @param message the message to display
   **/
  void showMessage(const QString& message);

  /**
   * @brief emitted whenever the state of a download changes
   * @param row the row that changed
   * @param state the new state
   */
  void stateChanged(int row, DownloadManager::DownloadState state);

  /**
   * @brief emitted whenever a download completes successfully, reporting the download
   * speed for the server used
   */
  void downloadSpeed(const QString& serverName, int bytesPerSecond);

  /**
   * @brief emitted whenever a new download is added to the list
   */
  void downloadAdded();

  // MO2 Revamped: a download's file went to the Recycle Bin (not when hidden)
  void downloadDeleted(const QString& fileName);

public slots:

  /**
   * @brief removes the specified download
   *
   * @param index index of the download to remove
   * @param deleteFile if true, the file will also be deleted from disc, otherwise it is
   *only marked as hidden.
   **/
  void removeDownload(int index, bool deleteFile);

  // MO2 Revamped: several downloads, by their archives (getArchivePath()), with
  // one refresh of the list at the end instead of one per download; read-only
  // sources' archives and unfinished downloads are left alone
  void removeDownloads(const QStringList& archivePaths, bool deleteFile);

  /**
   * @brief restores the specified download to view (which was previously hidden
   * @param index index of the download to restore
   */
  void restoreDownload(int index);

  /**
   * @brief cancel the specified download. This will lead to the corresponding file to
   *be deleted
   *
   * @param index index of the download to cancel
   **/
  void cancelDownload(int index);

  void pauseDownload(int index);

  void resumeDownload(int index);

  void queryInfo(int index);

  void queryInfoMd5(int index);

  void visitOnNexus(int index);

  void openFile(int index);

  void openMetaFile(int index);

  void openInDownloadsFolder(int index);

  void nxmDescriptionAvailable(QString gameName, int modID, QVariant userData,
                               QVariant resultData, int requestID);

  void nxmFilesAvailable(QString gameName, int modID, QVariant userData,
                         QVariant resultData, int requestID);

  void nxmFileInfoAvailable(QString gameName, int modID, int fileID, QVariant userData,
                            QVariant resultData, int requestID);

  void nxmDownloadURLsAvailable(QString gameName, int modID, int fileID,
                                QVariant userData, QVariant resultData, int requestID);

  void nxmFileInfoFromMd5Available(QString gameName, QVariant userData,
                                   QVariant resultData, int requestID);

  void nxmRequestFailed(QString gameName, int modID, int fileID, QVariant userData,
                        int requestID, int errorCode, const QString& errorString);

  void managedGameChanged(MOBase::IPluginGame const* gamePlugin);

private slots:

  void downloadProgress(qint64 bytesReceived, qint64 bytesTotal);
  void downloadReadyRead();
  // the finished() of a download's reply
  void replyFinished();
  void downloadFinished(int index);
  void downloadError(QNetworkReply::NetworkError error);
  void metaDataChanged();
  void directoryChanged(const QString& dirctory);
private:
  void createMetaFile(DownloadInfo* info);
  DownloadManager::DownloadInfo* getDownloadInfo(QString fileName);

public:
  /** Get a unique filename for a download.
   *
   * This allows you multiple versions of download files, useful if the file
   * comes from a web site with no version control
   *
   * @param basename: Name of the file
   *
   * @return Unique(ish) name
   */
  QString getDownloadFileName(const QString& baseName, bool rename = false) const;

private:
  // MO2 Revamped: false when its file couldn't be opened (a new download is
  // gone then, a resumed one paused)
  bool startDownload(QNetworkReply* reply, DownloadInfo* newDownload, bool resume);
  void resumeDownloadInt(int index);
  // stops a pausing or canceling download's reply once the caller is done
  void stopReplySoon(DownloadInfo* info);
  // stops downloads whose server sent nothing for a while: they fail and are
  // retried from where they are, instead of "downloading" for good
  void checkStalledDownloads();

  /**
   * @brief start a download from a url
   *
   * @param url the url to download from
   * @param fileInfo information previously retrieved from the mod page
   * @return true if the download was started, false if it wasn't. The latter currently
   *only happens if there is a duplicate and the user decides not to download again
   **/
  bool addDownload(const QStringList& URLs, QString gameName, int modID, int fileID,
                   const MOBase::ModRepositoryFileInfo* fileInfo,
                   unsigned int* createdID = nullptr);
  bool addDownloadReply(QNetworkReply* reply, const QStringList& URLs,
                        const QString& fileName, QString gameName, int modID, int fileID,
                        const MOBase::ModRepositoryFileInfo* fileInfo, unsigned int* createdID);

  // important: the caller has to lock the list-mutex, otherwise the
  // DownloadInfo-pointer might get invalidated at any time
  DownloadInfo* findDownload(QObject* reply, int* index = nullptr) const;

  bool removeFile(int index, bool deleteFile);

  // removes a download that is still listed, with its file if deleteFile;
  // false if it is gone or removeFile() failed
  bool removeListed(unsigned int downloadID, bool deleteFile);
  QStringList m_RemovalFailures;

  void refreshAlphabeticalTranslation();

  QString getFileNameFromNetworkReply(QNetworkReply* reply);
  // for a download still without a name: the server's (Content-Disposition), else the
  // file name of the address the reply ended at after its redirects
  QString nameForUnnamed(QNetworkReply* reply);

  void setState(DownloadInfo* info, DownloadManager::DownloadState state);

  DownloadInfo* downloadInfoByID(unsigned int id);

  void removePending(QString gameName, int modID, int fileID);
  bool isPending(QString gameName, int modID, int fileID) const;

  // MO2 Revamped: a name is taken by a finished file (unless inProgressOnly),
  // by a download's .unfinished file, or by a download still in the list
  bool isDownloadNameTaken(const QString& fileName, bool inProgressOnly) const;

  static QString getFileTypeString(int fileType);

  void writeData(DownloadInfo* info);

  // MO2 Revamped: whether the reply's bytes belong in the file (its HTTP status
  // is 200 or 206); a server that ignored the Range of a resume empties it first
  bool acceptReplyData(DownloadInfo* info, QNetworkReply* reply);

  // MO2 Revamped: a resume answered 200 with a text/* page (a captive portal,
  // a block page): not the file; the partial stays and the download pauses
  static bool isWebPageOnResume(const DownloadInfo* info, QNetworkReply* reply);

  // MO2 Revamped: the listed download of an archive path: by its full path
  // when it is in the downloads folder (by name after that), none outside it;
  // a bare name is looked up by name
  int indexByArchivePath(const QString& path) const;

  // the downloads' files and names, for DownloadLogic's searches
  std::vector<DownloadLogic::ArchiveEntry> archiveEntries() const;

private:
  static const int AUTOMATIC_RETRIES = 3;

private:
  IDownloadHost* m_Host;
  QWidget* m_ParentWidget;

  QVector<std::tuple<QString, int, int>> m_PendingDownloads;

  Revamped::DownloadBudget m_DownloadBudget;
  QVector<DownloadInfo*> m_ActiveDownloads;
  // MO2 Revamped: names (lower case) of downloads between addDownload() and
  // their place in m_ActiveDownloads: events run in between, and a second
  // download started then took the same name and wrote into the same file
  QSet<QString> m_StartingNames;

  // lists the archives of m_ReadOnlySources not seen yet (refreshList())
  void addReadOnlySources(std::set<std::wstring>& seen,
                          const std::vector<std::wstring>& extensions);

  QString m_OutputDirectory;
  std::vector<std::pair<QString, QString>> m_ReadOnlySources;
  std::set<int> m_RequestIDs;
  QVector<int> m_AlphabeticalTranslation;

  QFileSystemWatcher m_DirWatcher;

  SignalDownloadCallback m_DownloadComplete;
  SignalDownloadCallback m_DownloadPaused;
  SignalDownloadCallback m_DownloadFailed;
  SignalDownloadCallback m_DownloadRemoved;

  // The dirWatcher is actually triggering off normal Mo operations such as deleting
  // downloads or editing .meta files so it needs to be disabled during operations that
  // are known to cause the creation or deletion of files in the Downloads folder.
  // Notably using QSettings to edit a file creates a temporarily .lock file that causes
  // the Watcher to trigger multiple listRefreshes freezing the ui.
  static int m_DirWatcherDisabler;


  bool m_ShowHidden;

  MOBase::IPluginGame const* m_ManagedGame;

  QTimer m_TimeoutTimer;
};

class ScopedDisableDirWatcher
{
public:
  ScopedDisableDirWatcher(DownloadManager* downloadManager);
  ~ScopedDisableDirWatcher();

private:
  DownloadManager* m_downloadManager;
};

#endif  // DOWNLOADMANAGER_H
