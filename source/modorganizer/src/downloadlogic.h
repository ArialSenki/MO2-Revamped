#ifndef MODORGANIZER_DOWNLOADLOGIC_H
#define MODORGANIZER_DOWNLOADLOGIC_H

#include <QDateTime>
#include <QFileInfo>
#include <QNetworkRequest>
#include <QString>
#include <QStringList>
#include <QUrl>
#include <QVector>
#include <QVariantList>
#include <QVariantMap>

#include <modrepositoryfileinfo.h>

#include <windows.h>

#include <functional>
#include <optional>
#include <set>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "downloadmanager.h"
#include "downloadmeta.h"
#include "downloadrules.h"
#include "serverinfo.h"

// MO2 Revamped: the decisions of the download manager that need no network, no
// OrganizerCore and no widgets, moved out of downloadmanager.cpp unchanged so they
// can be tested on their own: what a .meta file holds and how it is written, the
// answers of Nexus turned into file information, which download a link or an
// answer is about, what to do with a pause, a resume or a stall, and the texts
// of what went wrong. downloadrules.cpp has the smaller rules of names and replies.
namespace DownloadLogic
{

using State = DownloadManager::DownloadState;

// Nexus' file categories the manager tells apart (NexusInterface::FileStatus)
constexpr int FileRemoved  = 6;
constexpr int FileArchived = 7;

// ---- the .meta file

// when a file was made: its birth time, else the change time, else the write time
QDateTime fileCreated(const QFileInfo& fileInfo);

// reads <filePath>.meta, and the date of the file
MetaData readMeta(const QString& filePath);

// sets flags in a .meta ("installed", "uninstalled", "removed"...)
void setMetaFlags(const QString& metaPath,
                  const std::vector<std::pair<QString, bool>>& flags);

// everything createMetaFile() writes
struct MetaFields
{
  QString gameName;
  int modID  = 0;
  int fileID = 0;
  QStringList urls;
  QString name, description, modName, version, newestVersion;
  QDateTime fileTime;
  int fileCategory = 0;
  int category     = 0;
  QString repository;
  QVariantMap userData;
  State state = DownloadManager::STATE_STARTED;
  bool hidden = false;
};
void writeMeta(const QString& metaPath, const MetaFields& fields);

// the state a file of the downloads folder starts in
State stateForKind(DownloadRules::Kind kind);

// ---- rows of the list

// "Main", "Update"... for a Nexus file category
QString fileTypeString(int fileType);

// whether Nexus can be asked about the download again
bool isInfoIncomplete(bool readOnly, const QString& repository, int fileID, int modID);

// "<name> (<type>, v<version>)"
QString displayName(const QString& plainName, const QString& typeString,
                    const QString& version);

// what a link is for: a game's names
struct GameNames
{
  QString shortName;
  QString nexusName;
  QString displayName;
};
using GameLookup = std::function<std::optional<GameNames>(const QString&)>;

// the short name of the game in games whose Nexus name is gameName; the first
// match, or the last one with lastWins
std::optional<QString> matchGameByNexusName(const QString& gameName,
                                            const QStringList& games,
                                            const GameLookup& lookup, bool lastWins);

// the short name of the game an nxm link is for (its short or Nexus name); a game
// that has no plugin is logged and skipped
std::optional<QString> matchLinkGame(const QString& linkGame, const QStringList& games,
                                     const GameLookup& lookup);

// the name people know the link's game by, from the plugins there are
QString linkGameDisplayName(const QString& linkGame,
                            const std::vector<GameNames>& plugins);

using Pending = std::tuple<QString, int, int>;

// the first pending download of that game (ignoring case), mod and file; -1 for none
int findPending(const QVector<Pending>& pending, const QString& gameShortName,
                int modID, int fileID);

// the two texts of "a download of this file has already started"
std::pair<QString, QString> alreadyStartedTexts(const MOBase::ModRepositoryFileInfo& info,
                                                const QString& downloadFileName);

// the text of "a download is already queued for this file"
QString alreadyQueuedText(int modID, int fileID);

// ---- states

enum class PauseAction
{
  None,
  StartPausing,
  SetPaused,
  SetReady
};

// what pausing a download in that state does
PauseAction pauseAction(State state, bool replyRunning);

// a finished reply of a download that has all of its file
bool alreadyComplete(qint64 totalSize, qint64 outputSize, bool hasReply, bool replyFinished,
                     State state);

// whether the state is one before the download is complete
bool isInProgress(State state);

// whether the download is waiting on Nexus' answers
bool isFetching(State state);

enum class RemoveVerdict
{
  Ok,
  ReadOnly,
  Active
};

RemoveVerdict removeVerdict(bool readOnly, State state);

// the file removing a download deals with: a paused or failed one is its own file
QString removalPath(const QString& outputDirectory, const QString& fileName, State state,
                    const QString& outputFileName);

struct ListedDownload
{
  unsigned int id;
  State state;
};

// the downloads removeDownload(index) acts on: -1 all that are done, -2 the
// installed ones, anything else the uninstalled ones (index >= 0 is the caller's)
std::vector<unsigned int> chosenForRemoval(int index,
                                           const std::vector<ListedDownload>& downloads);

// ---- the list in the downloads folder

// the endings of the files the list shows (supported archives and .unfinished)
std::vector<std::wstring> nameFilters(const QStringList& supportedExtensions);

// the .meta files whose archive is gone
QStringList orphanedMetaFiles(const QString& directory);

// names listed already, plus those of .unfinished files without the ending (a
// read-only source's foo.7z is that archive too)
std::set<std::wstring> namesWithoutUnfinished(const std::set<std::wstring>& seen);

// a Nexus file name: <name>-<mod id>-<version>-<upload time>
struct NexusName
{
  bool matched = false;
  QString name;
  int modID = 0;
  QString version;
};
NexusName parseNexusName(const QString& completeBaseName);

// the date of a FILETIME
QDateTime fromFileTime(FILETIME time);

// ---- requests

// a download request: user agent, no cache, HTTP/2 with large windows
QNetworkRequest downloadRequest(const QUrl& url, const QVariant& userAgent);

// a resume from what is there: after a failure over HTTP/1.1
void addResumeHeaders(QNetworkRequest& request, bool afterError, qint64 resumePos);

// whether the address is http or https with a host
bool isWebAddress(const QUrl& url);

// the first of the links that is no web address, as its scheme ("?" for none)
std::optional<QString> firstNonWebScheme(const QStringList& urls);

enum class ResumeKind
{
  NoUrls,
  Web,
  NotWeb
};

struct ResumePlan
{
  ResumeKind kind = ResumeKind::NoUrls;
  int currentUrl  = 0;
  QUrl url;
};

// the link a paused or failed download goes on from: a failed one moves on to the
// next, and so does one that isn't a web address
ResumePlan planResume(const QStringList& urls, int currentUrl, bool errorState);

// ---- progress and stalls

int progressPercent(qint64 resumePos, qint64 bytesReceived, qint64 bytesTotal);
double speedOf(double meanBytes, double meanMs);
qint64 remainingMs(double speed, qint64 bytesTotal, qint64 bytesReceived);

// the row repaints when the percentage changes and otherwise about four times a second
bool progressShown(int oldPercent, int newPercent, qint64 elapsed, qint64 shownAt);

// "<percent>% - <speed> - ~<remaining>"
QString progressText(int percent, double speed, qint64 remaining);

struct StallEntry
{
  bool receiving  = false;  // downloading, a reply running and not stopped already
  bool hasHeaders = false;
  QString host;
  qint64 elapsed    = 0;
  qint64 lastDataAt = 0;
};

enum class StallAction
{
  None,
  Restart,  // waits in Qt's queue behind another download of the server: its clock starts again
  Stop      // no data for too long
};

struct StallVerdict
{
  StallAction action = StallAction::None;
  qint64 quiet       = 0;
};

// a server that keeps the connection open but sends nothing gets this long (ms)
constexpr qint64 StallLimit = 60 * 1000;

std::vector<StallVerdict> checkStalled(const std::vector<StallEntry>& entries);

// ---- Nexus' answers

// the name of a file as an earlier version of MO prefixed it: without "<digit>_"
QString alternativeLocalName(const QString& fileName);

// the file of Nexus' list that is this download (by its remote name, its name or
// the one without the prefix, also with spaces as "_"); -1 for none
int findRemoteFile(const QVariantList& files, const QString& remoteFileName,
                   const QString& fileName, const QString& alternativeName);

// the file of the list that matched, into the download's information
void applyMatchedFile(MOBase::ModRepositoryFileInfo& info, const QVariantMap& file);

// the file the user chose when none matched
void applyChosenFile(MOBase::ModRepositoryFileInfo& info, const QVariantMap& file);

// the files to choose from, the newest first; removed and archived ones are left out
struct FileChoice
{
  QString fileName;
  QVariant data;
};
std::vector<FileChoice> choosableFiles(QVariantList files);

// a mod's description answer
void applyDescription(MOBase::ModRepositoryFileInfo& info, const QVariantMap& result,
                      const std::function<QString(const QString&)>& htmlToPlainText);

// the answer for a file of a link (the game, mod and file are set by the caller)
void applyFileInfoResult(MOBase::ModRepositoryFileInfo& info, const QVariantMap& result);

// the result of an MD5 search to go on with, among those that came: the only one,
// the only one with the file's name, or the only active one; -1 for none
int chooseMd5Result(const QVariantList& results, const QString& fileName);

// the chosen result into the download's information; whether the file's description
// is still to be asked for (its name is the remote name then)
struct Md5Applied
{
  bool descriptionMissing = false;
  QString remoteFileName;
};
Md5Applied applyMd5Result(MOBase::ModRepositoryFileInfo& info, const QVariantMap& result,
                          const QString& gameShortName);

// the download servers, the preferred first
void sortServers(QVariantList& servers, const ServerList::container& preferred);

// the https links of the servers' answer; an other one is logged and left out
QStringList httpsLinks(const QVariantList& servers);

struct ResumableDownload
{
  int modID  = 0;
  int fileID = 0;
  QString gameName;
  State state = DownloadManager::STATE_STARTED;
};

// the download an answer's links resume instead of starting again: same file and game,
// not done and not canceled; -1 for none
int findResumable(const std::vector<ResumableDownload>& downloads, int modID, int fileID,
                  const QString& infoGameName, const QString& gameName);

enum class FailureReport
{
  Refused,
  AsGiven,
  Failed
};

// how a failed request is told: a refused link, Nexus' own words, or the error
FailureReport requestFailureReport(bool linkRequest, int errorCode);

enum class RequestFailed
{
  NextGame,    // an MD5 search goes on with the next game
  QueryByName, // or, with no game left, by name
  Remove,      // before its information was asked for: gone
  Ready,       // after it: done
  None         // another mod's
};

RequestFailed requestFailedAction(State state, int gamesToQuery, int downloadModID,
                                  int failedModID);

// ---- how a reply ended

struct Failure
{
  QString logged;     // what the log says: Qt's text, or the one for no error
  QString text;       // for the message: that, or "stopped sending data" when stalled
  QString lastError;  // for the row's tool tip
};

Failure describeFailure(bool replyNoError, bool shortRead, bool stalled, int status,
                        const QString& errorStringWithoutQuery, int errorCode);

// Nexus' servers get Nexus' text
bool isNexusHost(const QString& host);

// what a refused link tells
QString linkRefusedText(bool nexusServer);

// the speed of a finished download from one of Nexus' servers (bytes/s) with the
// short name of the server, when it is one of the answer's and the download was long
// enough to tell
struct ServerSpeed
{
  QString shortName;
  qint64 bytesPerSecond;
};
std::optional<ServerSpeed> serverSpeed(const QVariantList& downloadMap, const QString& url,
                                       qint64 elapsedSeconds, qint64 totalSize,
                                       qint64 preResumeSize);

// ---- the end of a reply

struct FinishFlags
{
  bool canceling        = false;  // canceled already (or being): no failure, nothing to tell
  bool pauseFirst       = false;  // a failed write, a refused link or a web page: pausing
  bool tellWriteFailed  = false;
  bool tellLinkRefused  = false;
  bool tellWebPage      = false;
};

FinishFlags finishFlags(State state, bool writeFailed, bool linkRefused, bool webPage);

// whether the end of the reply can count as a failure: not one canceled (canceling),
// pausing or paused, even with nothing written yet
bool endCanFail(State state, bool canceling);

enum class FinishPath
{
  Cancel,    // its row, .unfinished and .meta go
  Pause,     // it stays, with what it has
  Complete   // renamed, and its information asked for
};

FinishPath finishPath(State state);

// out of automatic retries, a download pauses with what it has
bool outOfRetries(bool error, int triesLeft);

// an error with retries left waits, then resumes
bool willRetry(bool error, int triesLeft);

// ---- renaming

// the path a download's file is renamed to: every state before the download is
// complete (pausing too) is still ".unfinished"
QString renameTarget(QString newName, State state);

// the .meta is next to the file as it is named now (X.unfinished.meta while it
// downloads, also when it is renamed on finishing): it follows the file; nothing
// when there is none or it already has the name
bool renameMetaFile(const QString& oldMetaPath, const QString& newName);

// ---- finding downloads

int indexByName(const std::vector<ArchiveEntry>& entries, const QString& fileName);
int indexByArchive(const std::vector<ArchiveEntry>& entries, const QString& archivePath);
int indexByArchivePath(const std::vector<ArchiveEntry>& entries,
                       const QString& outputDirectory, const QString& path);

}  // namespace DownloadLogic

#endif  // MODORGANIZER_DOWNLOADLOGIC_H
