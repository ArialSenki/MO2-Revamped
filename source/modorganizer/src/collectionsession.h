#ifndef COLLECTIONSESSION_H
#define COLLECTIONSESSION_H

// MO2 Revamped: installing a Nexus collection, from its link to the summary.
// Reads the collection from Nexus (GraphQL v2 through NexusInterface), fetches
// its archive, follows the downloads of its mods (Premium queues them, a free
// account clicks each one on the website), installs them by phase and orders
// them. Its progress is kept in <instance>/collections/<slug>-<rev>.json, so
// the user can close MO2 and continue later.

#include "collectionhost.h"
#include "collectionmanifest.h"

#include <QElapsedTimer>
#include <QJsonObject>
#include <QFile>
#include <QHash>
#include <QObject>
#include <QSet>
#include <QPointer>

class QThread;
#include <QTimer>
#include <functional>
#include <memory>
#include <optional>
#include <map>
#include <vector>

class Archive;
class OrganizerCore;
class QNetworkReply;

class CollectionSession : public QObject
{
  Q_OBJECT

public:
  enum class Stage
  {
    Loading,  // asking Nexus, fetching and reading the archive
    Ready,    // shown, not started
    Running,  // downloading and installing
    Paused,   // started before, stopped
    Done,     // everything selected was handled
    Error     // can't go on (wrong game, not found...)
  };

  enum class Status
  {
    Pending,
    WaitingForClick,
    Downloading,
    Downloaded,
    Installed,
    Skipped,
    Failed
  };

  // where the collection goes
  enum class Target
  {
    NewInstance,  // an instance of its own; MO2 restarts in it
    NewProfile,   // a new profile in this instance
    CurrentProfile
  };

  struct Entry
  {
    int mod = -1;  // index in the manifest's mods
    Status status = Status::Pending;
    QString reason;     // why it failed, or a note
    QString archive;    // the downloaded file (or the one the user chose)
    QString modName;    // the mod in MO2
    int categoryId = 0;  // the Nexus mod's category
    QString category;
    bool selected = true;
    QString presetResult;  // applied, partial or none, for FOMOD choices
    bool keptExisting = false;
    // the user said they installed it themselves: done, but not by us
    bool markedDone = false;
    // installed for the game's folder (Root/): the collection's paths are
    // the game folder's
    bool rootLayout = false;
    // patches and exact file lists: what was done, what wasn't and why
    QStringList notes;
    // the folder as installed, so an update knows it is still this one
    QString fingerprint;
    // MO2 Revamped: installed by the collection and deleted by the user since;
    // the next start asks whether to install it again (see askAboutDeleted)
    bool deletedByUser = false;
    // the user chose to leave it out after deleting it: skipped, until Try again
    bool leftOut = false;

    // a Nexus file of another game than the instance's: never queued, the
    // user installs it by hand
    bool byHand = false;

    // from Nexus
    QString fileName;
    QString fileVersion;
    qint64 size     = 0;
    int progress    = -1;  // percent while downloading
    bool queuedByUs = false;
    // the collection's own retries of a download that stopped
    int retries       = 0;
    bool retryPending = false;
    quint64 retryRequest = 0;  // distinguishes delayed callbacks across manual retries
    bool awaitingClick = false;  // a free account's retry: the user clicks again
    QElapsedTimer retryAt;
    QElapsedTimer errorSeen;
    QElapsedTimer queuedAt;
  };

  // the running program's host is made here, and goes with the session
  CollectionSession(OrganizerCore& core, const Collections::CollectionLink& link,
                    QObject* parent = nullptr);
  // the host outlives the session
  CollectionSession(ICollectionHost& host, const Collections::CollectionLink& link,
                    QObject* parent = nullptr);
  ~CollectionSession() override;

  // for the tests only: the waits and the size limits divided by this
  static void setScaleForTest(int divisor);
  // Only reduces the free space seen by an extraction. Called on its worker.
  void setExtractionSpaceLimitForTest(std::function<qint64()> limit);

  // the main window switches profiles and runs LOOT
  void setSwitchProfile(std::function<bool(const QString&)> f);

  void load();

  const Collections::CollectionLink& link() const { return m_link; }
  int revision() const { return m_revision; }
  Stage stage() const { return m_stage; }

  // MO2 Revamped: inside a wait that runs events (hashing a mod's files); the
  // session mustn't be deleted until it returns
  bool waiting() const { return m_waiting > 0; }
  QString loadingText() const { return m_loadingText; }
  QString errorText() const { return m_error; }
  const Collections::CollectionManifest& manifest() const { return m_manifest; }
  QString displayName() const;
  QString author() const;
  QString gameName() const;
  bool isPremium() const;
  bool isBethesda() const;

  const std::vector<Entry>& entries() const { return m_entries; }
  const Collections::CollectionMod& modOf(const Entry& e) const;

  // the selected mods, and what of them is still to download
  qint64 totalSize() const;
  qint64 remainingSize() const;
  int count(Status s) const;
  bool started() const { return m_started; }
  bool finalizing() const { return m_finalizing; }
  // MO2 Revamped: the row being installed (-1: none) and how far its files
  // are extracted, in percent (-1: not known yet)
  int installingRow() const { return m_installRow; }
  int installPercent() const { return m_installPercent; }
  // where it installs can no longer change: started, or in the instance made for it
  bool placeFixed() const { return m_started || m_profileMade || m_placeFixed; }

  // options
  Target target() const { return m_target; }
  void setTarget(Target t);
  // whether this instance may make another one and switch to it
  bool canMakeInstance() const;
  QString instanceName() const { return m_instanceName; }
  void setInstanceName(const QString& name);
  // why the name can't be used, empty when it can
  QString instanceNameProblem(const QString& name) const;
  // the window was opened by the restart into a new instance: Start goes on
  // by itself once the collection is read
  void setAutoStart(bool b) { m_autoStart = b; }
  // a link from the browser for one of the files waited for: its download
  // gives no notice of its own
  bool claims(const QString& nxmUrl) const;

  // the last place chosen, for the next collection
  static Target lastTarget();

  // the note a new instance finds at its start, see startInNewInstance();
  // empty when there is none. It is removed as it is read
  static QString takePendingCollection();

  // a collection started in this instance and not finished: MO2 was closed,
  // or crashed, midway. The newest one the user hasn't turned down
  struct Unfinished
  {
    QString link;  // nxm://<game>/collections/<slug>/revisions/<n>
    QString name;
    QString statePath;
    int done  = 0;
    int total = 0;
  };
  static std::optional<Unfinished> findUnfinished();
  // not offered again at start, until the collection is opened again
  static void stopOfferingResume(const QString& statePath);
  QString profileName() const { return m_profileName; }
  void setProfileName(const QString& name);
  QString separatorName() const { return m_separatorName; }
  void setSeparatorName(const QString& name);
  // Premium: everything downloads after Start (the default), or page by page
  // as a free account does
  // the mods go under a separator per category, when the order allows it
  bool categorySeparators() const { return m_categorySeparators; }
  void setCategorySeparators(bool b);
  static bool lastCategorySeparators();
  bool autoDownloadChosen() const { return m_autoDownload; }
  void setAutoDownload(bool b);
  // whether downloads are queued without clicks: chosen, and the account is
  // Premium or not known yet (the sign-in after a restart)
  bool downloadsAutomatically() const;
  static bool lastAutoDownload();
  bool autoOpenNext() const { return m_autoOpen; }
  void setAutoOpenNext(bool b);
  void setSelected(int row, bool selected);

  // Start and Continue
  void start();
  void pause();

  // free accounts: opens the next file's page on Nexus; false when none is left
  bool openNext();
  void openPage(int row);
  void chooseFile(int row, const QString& path);
  void markDone(int row);
  // every failed file again, and the collection goes on
  void retryFailed();
  void retry(int row);
  void skip(int row);

  // after Done
  QString summary() const;
  bool shouldOfferLoot() const { return m_offerLoot; }

  // the archive couldn't be read: no installer choices, order or bundled mods
  bool isReduced() const { return m_reduced; }

  // the latest published revision Nexus has, -1 when not known
  int latestRevision() const { return m_latestRevision; }
  // this window updates from an earlier revision's state
  void setUpdateFrom(int revision);
  QString revisionLink(int revision) const;
  QString updateNote() const { return m_updateNote; }

  static QString statePath(const QString& slug, int revision);

  // pairs of mods (indexes of mods[]) that have a file in common; public for the tests
  static std::vector<std::pair<int, int>>
  sharedFilePairs(const std::vector<std::pair<int, QString>>& folders);

  // the notices of the host (see ICollectionHost::attach)
  void onApiResult(QVariant userData, QVariant result, int id);
  void onApiFailed(QString, int, int, QVariant, int id, int code, const QString& error);
  // the Nexus account became known
  void onCredentialsReceived();
  // how far the extraction of the mod being installed is, in percent
  void onExtractionProgress(int percent);
  // a download changed: a running one's progress, or anything else
  void onDownloadUpdate(int index);
  // looks at the downloads soon, once for many changes
  void scheduleScan();

signals:
  void changed();
  void entryChanged(int row);
  void finished();

private:
  CollectionSession(std::unique_ptr<ICollectionHost> host,
                    const Collections::CollectionLink& link, QObject* parent);

  // mutable: a const step (extractArchiveFiles) waits on a worker too
  mutable int m_waiting = 0;
  // the worker reading the mods' folders for the grouping (finalize): told to
  // stop and waited for when the session goes (MO2 closing meanwhile)
  QPointer<QThread> m_conflictWorker;
  std::unique_ptr<ICollectionHost> m_ownedHost;
  ICollectionHost& m_host;
  Collections::CollectionLink m_link;
  int m_revision = -1;
  Stage m_stage  = Stage::Loading;
  QString m_loadingText;
  QString m_error;

  // from GraphQL
  QString m_name;
  QString m_author;
  QString m_domain;
  QString m_downloadLink;
  struct NexusFile
  {
    int modId = 0;
    QString name;
    QString modName;
    QString version;
    QString uri;
    qint64 size   = 0;
    bool optional = false;
    int categoryId = 0;
    QString category;
    // Nexus' file category (MAIN, ARCHIVED, REMOVED...) and the mod's status
    // (published, hidden, removed...), for the checks before the start
    QString fileCategory;
    QString modStatus;
  };
  std::map<int, NexusFile> m_files;  // by file id
  // the game versions the revision was made with, as Nexus has them
  QStringList m_gameVersions;

  QJsonObject m_saved;  // the state file, until the entries take it
  Collections::CollectionManifest m_manifest;
  bool m_haveManifest = false;
  QString m_archivePath;
  std::vector<Entry> m_entries;

  bool m_started       = false;
  Target m_target      = Target::NewInstance;
  QString m_instanceName;
  bool m_autoStart     = false;
  // the checks before the start were shown (or the restart into the new
  // instance follows a go given before it)
  bool m_preflightDone = false;
  bool m_placeFixed    = false;
  int m_latestRevision = -1;
  int m_updateFrom     = -1;
  QString m_updateNote;
  QStringList m_toRemove;      // earlier revision's mods no longer in this one
  QStringList m_removedNotes;  // moved to the Recycle Bin
  QStringList m_keptNotes;     // left installed
  QStringList m_overrideNotes;
  QStringList m_iniNotes;
  mutable QStringList m_createdCategories;  // categoryFor() is const
  QStringList m_movedOwn;
  QString m_archiveProblem;
  bool m_profileCreatedHere = false;
  bool m_autoDownload  = true;
  bool m_categorySeparators = true;
  // the category separators made for this collection: category to name
  QJsonObject m_categorySeparatorNames;
  int m_overflowCount = 0;  // mods put in the group at the end
  mutable bool m_stateDirty = false;
  mutable QTimer m_saveTimer;
  QHash<int, int> m_rowByFileId;
  QSet<QString> m_modFolders;  // the mods folder's folders, lowercase
  bool m_modFoldersRead = false;
  std::vector<std::pair<int, int>> m_conflictPairs;
  bool m_conflictsReady = false;
  QString m_profileName;
  QString m_separatorName;
  bool m_autoOpen      = true;
  // the installed folders the user said may be replaced: lowercase name to
  // what the folder was when they said so (see folderFingerprint())
  QJsonObject m_approved;
  bool m_profileMade   = false;
  bool m_installing    = false;
  bool m_unpacking     = false;  // a mod's archive is being installed
  bool m_unpackStopped = false;  // and Pause was pressed: what it extracts is cut
  bool m_unpackCut     = false;  // and something was: it installs again later
  bool m_scanning      = false;
  bool m_pumping       = false;
  bool m_refetched     = false;  // a damaged archive was fetched again
  bool m_reduced       = false;  // read from the Nexus list, without the archive
  bool m_finalizing    = false;
  int m_installRow     = -1;
  int m_installPercent = -1;
  bool m_offerLoot     = false;
  QStringList m_modCycles;
  QStringList m_pluginCycles;

  int m_metaRequest  = -1;
  int m_filesRequest = -1;
  int m_linkRequest  = -1;
  QPointer<QNetworkReply> m_archiveReply;
  QFile m_archiveFile;

  QTimer m_scanTimer;
  QTimer m_watchdog;
  std::function<bool(const QString&)> m_switchProfile;
  std::function<qint64()> m_extractionSpaceLimit;

  void setStage(Stage s);
  void fail(const QString& message);
  void setLoading(const QString& text);

  void requestMetadata();
  void requestFiles();
  bool checkGame(const QString& domain);
  bool gameMatches(const QString& domain) const;
  QString folderFingerprint(const QString& modName) const;
  // two fingerprints of the same folder; never when one of them is empty
  static bool sameFolder(const QString& before, const QString& now);
  // the mod's version, in its meta.ini at once (path: the mod's folder)
  void setInstalledVersion(const QString& modName, const QString& path,
                           const QString& version);
  // the folder this install writes to, when the user said it may be replaced
  // and it is still that folder; empty otherwise
  QStringList approvedFor(const QString& modName) const;
  void findOrFetchArchive();
  void downloadArchive(const QString& url);
  void archiveDownloaded();
  void readManifest();
  void buildEntries();
  void refreshEntryCategories();
  // the rows installed before whose folder is gone: followed to its new name, or to
  // be asked about. claimed: lowercase names of the folders other rows installed
  void followInstalled(const std::vector<int>& rows, QSet<QString> claimed);

  void loadState();
  void saveState() const;
  void flushState() const;
  void writeState() const;
  std::vector<QStringList> otherProfileModLists() const;
  QJsonObject stateObject() const;

  void scanDownloads();
  void pumpDownloads();
  void handleStalled(int row, int download);
  void retryDownload(int row, int fileId, quint64 request);
  int stalledDownload(const Entry& e) const;
  bool separatorEmptyEverywhere(const QString& internalName,
                                const std::vector<QStringList>& otherProfiles) const;
  void pumpInstall();
  bool installEntry(int row);
  bool installBundle(int row);
  bool extractModFiles(Archive& archive, const QString& target, QString& error);
  // a mod Vortex puts in the game's folder (script extender, ENB): its files
  // into Root/, its data folder's into the mod's own folder
  bool installRootMod(int row, bool* handled);
  // the game's data folder name ("Data") when the collection's mod is one of
  // those and this game has a data folder of its own; empty otherwise
  QString rootLayoutData(const Collections::CollectionMod& mod) const;
  bool prepareProfile();
  void startInNewInstance();
  bool askAboutExisting();
  // the mods the user deleted since the collection installed them: installed
  // again or left out, asked once; false when cancelled
  bool askAboutDeleted();
  // enough free space for what's left to download and install, or the user's go
  bool confirmSpace();
  // what is likely to go wrong with this collection here (game version and
  // edition, script extender, DLC, mods gone from Nexus, a profile with mods),
  // each with what to do; empty when nothing is
  QStringList preflightIssues() const;
  // the issues above, if any, and the user's go
  bool preflight();
  void finalize();
  // still running in the collection's profile; pauses when not
  bool finalizeCanGoOn();
  void applyModOrder();
  void postInstall(int row);
  void applyFileOverrides();
  void applyIniTweaks();
  void finalizeFailed(const QString& why);
  void prepareUpdate();
  bool removeDropped();
  bool extractArchiveFiles(const std::function<bool(const QString& path)>& wanted,
                           const QString& dir,
                           std::vector<std::pair<QString, QString>>* found) const;
  // the MO2 category for an entry, 0 for none; made when it doesn't exist
  int categoryFor(const Entry& e, const QHash<QString, int>& nexusNames) const;
  // a separator for a category, made the way MO2 makes them
  QString categorySeparator(const QString& category);
  void applyPlugins();

  void setStatus(int row, Status s, const QString& reason = {});
  QString uniqueModName(int row, const QSet<QString>& taken) const;
  QString nexusPage(const Entry& e) const;
  QString domainOf(const Entry& e) const;
  bool isFinished(const Entry& e) const;
};

#endif  // COLLECTIONSESSION_H
