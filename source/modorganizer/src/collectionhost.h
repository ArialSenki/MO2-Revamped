// MO2 Revamped: what a collection's install asks of the rest of the program (OrganizerCore,
// the download and install managers, Nexus, the mod list, the profile, the plugin list, the
// categories, the instance manager and the windows), as one interface. OrganizerCollectionHost
// implements it by forwarding to them; the tests of collectionsession.cpp implement it with a
// fake, so the session compiles and runs without OrganizerCore or MainWindow.
//
// What the session keeps (settings and the folders it reads and writes) comes through
// ICollectionStore, which the static functions of the session use too, as they run before
// a session exists.
#pragma once

#include "downloadmanager.h"

#include <QDir>
#include <QJsonObject>
#include <QNetworkRequest>
#include <QString>
#include <QStringList>
#include <QUrl>
#include <QVariant>

#include <functional>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

class CollectionSession;
class QNetworkReply;

namespace MOBase
{
class IPluginGame;
class ScriptExtender;
}  // namespace MOBase

class ICollectionStore
{
public:
  virtual ~ICollectionStore() = default;

  // the instance's folder, and the folders of its paths
  virtual QString basePath() const      = 0;
  virtual QString downloadsPath() const = 0;
  virtual QString modsPath() const      = 0;
  virtual QString profilesPath() const  = 0;

  // a setting of the instance (the global one under globalKey is the older home of it)
  virtual QVariant instanceValue(const QString& iniKey, const QString& globalKey) = 0;
  virtual void setInstanceValue(const QString& iniKey, const QVariant& value)     = 0;
  // a setting shared by every instance
  virtual QVariant globalValue(const QString& key, const QVariant& fallback) = 0;
  virtual void setGlobalValue(const QString& key, const QVariant& value)     = 0;
};

// the store of the running program (the settings), defined in organizercollectionhost.cpp
ICollectionStore& defaultCollectionStore();

class ICollectionHost
{
public:
  // one download of the download manager, as the session reads it
  struct DownloadInfo
  {
    bool known = false;  // it has the Nexus file's information
    int fileId = 0;
    int modId  = 0;
    DownloadManager::DownloadState state = DownloadManager::STATE_READY;
    QString fileName;
    qint64 size = 0;
    QString path;
    QString lastError;
    int progress = -1;  // percent
  };

  // a mod of the instance
  struct ModRow
  {
    QString name;
    bool regular           = false;
    bool separator         = false;
    bool automaticPriority = false;
    // enabled in the current profile
    bool enabled = false;
    // its priority in the current profile
    int priority = 0;
  };

  // a mod made by createMod()
  struct CreatedMod
  {
    QString name;  // the name it got (a merge or a rename may change it)
    QString path;
    bool isNew = false;  // its folder was made by this call
  };

  enum class InstanceResult
  {
    Created,
    NoGame,
    Failed
  };
  struct NewInstance
  {
    QString dataPath;
    QString iniPath;
  };

  enum class Answer
  {
    Yes,
    No,
    Cancel
  };

  // what the user chose for the mods that are installed already
  enum class ExistingChoice
  {
    Replace,
    Keep,
    Cancel
  };

  // what the user chose for the mods the collection installed and they deleted since
  enum class DeletedChoice
  {
    Reinstall,
    LeaveOut,
    Cancel
  };

  virtual ~ICollectionHost() = default;

  // the session takes the notices of the host (the answers of Nexus, the downloads, the
  // extraction's progress, the account's sign-in) until it detaches; see the "host
  // notices" of CollectionSession
  virtual void attach(CollectionSession* session) = 0;
  virtual void detach()                           = 0;

  // the game
  virtual MOBase::IPluginGame* managedGame() const                             = 0;
  virtual MOBase::IPluginGame* game(const QString& name) const                 = 0;
  virtual std::vector<MOBase::IPluginGame*> allGames() const                   = 0;
  virtual bool isBethesda() const                                              = 0;
  virtual std::shared_ptr<const MOBase::ScriptExtender> scriptExtender() const = 0;
  // Mod Organizer's version
  virtual QString version() const = 0;

  // Nexus: GraphQL and API requests (the answers come to the session's notices; a request
  // refused at once returns -1), the account, and the network of the archive's download
  virtual int requestGraphQL(const QString& query, const QJsonObject& variables) = 0;
  virtual int requestApiPath(const QString& path)                                = 0;
  virtual bool accountKnown() const                                              = 0;
  virtual bool accountPremium() const                                            = 0;
  // offline mode: Nexus isn't asked anything
  virtual bool offlineMode() const                                               = 0;
  virtual QString userAgent()                                                    = 0;
  virtual QNetworkReply* get(const QNetworkRequest& request)                     = 0;

  // the download manager
  virtual QString downloadOutputDirectory() const = 0;
  virtual int downloadCount() const               = 0;
  virtual DownloadInfo download(int index) const  = 0;
  // the files being asked a link for: (mod id, file id)
  virtual std::vector<std::pair<int, int>> pendingDownloads() const = 0;
  virtual void queueNxmDownload(const QString& url)                 = 0;

  // the installation manager and the core's installs
  virtual bool installRunning() const = 0;
  // installs the archive as mod modName (the folders in approvedReplacements may be
  // replaced without asking); the mod's name, empty when it was cancelled or failed; throws
  // when the install does
  virtual QString installArchive(const QString& archive, const QString& modName,
                                 const QStringList& approvedReplacements) = 0;
  // cuts the extraction of the archive being installed, if one is under way; the install
  // then undoes what it made and ends as cancelled; whether there was one
  virtual bool cancelInstall() = 0;
  // none when the mod couldn't be made
  virtual std::optional<CreatedMod> createMod(const QString& name,
                                              const QStringList& approvedReplacements,
                                              bool finishReplace) = 0;
  virtual void finishCreatedMod(bool filled)                      = 0;
  virtual void refresh()                                          = 0;
  virtual void refreshInstalledMod(const QString& name)           = 0;
  virtual void setDirectoryRefreshDeferred(bool deferred)         = 0;
  // runs func after the next refresh, or at once when none is under way
  virtual void onNextRefresh(std::function<void()> func) = 0;

  // the mods
  virtual std::vector<ModRow> modRows() const       = 0;
  virtual bool modExists(const QString& name) const = 0;
  // the folder of a mod, empty when there is no such mod
  virtual QString modPath(const QString& name) const                      = 0;
  virtual int modPriority(const QString& name) const                      = 0;
  virtual void setModVersion(const QString& name, const QString& version) = 0;
  virtual void setModCategory(const QString& name, int category)          = 0;
  virtual int modPrimaryCategory(const QString& name) const               = 0;
  virtual void setModActive(const QString& name, bool active)             = 0;
  virtual void setModsActive(const QStringList& names, bool active)       = 0;
  // the mods go to the Recycle Bin
  virtual void removeMods(const QStringList& names) = 0;
  // each of the mods, in turn, to the end of the order
  virtual void moveModsToEnd(const QStringList& names) = 0;
  virtual void writeModlistNow()                       = 0;

  // the profiles; the current one's name is empty when there is none
  virtual QString currentProfileName() const                        = 0;
  virtual bool createProfile(const QString& name, QString* problem) = 0;
  virtual bool profileLocalSettings() const                         = 0;
  virtual void enableProfileLocalSettings()                         = 0;
  virtual QString profilePath() const                               = 0;
  virtual QString profileIniPath(const QString& iniName) const      = 0;

  // the plugins
  virtual bool pluginMissing(const QString& name) const            = 0;
  virtual void setPluginEnabled(const QString& name, bool enabled) = 0;
  virtual QStringList pluginNames() const                = 0;
  virtual int pluginPriority(const QString& name) const  = 0;
  virtual bool pluginIsMaster(const QString& name) const = 0;
  virtual void setPluginOrder(const QStringList& order)  = 0;
  virtual void savePluginList()                          = 0;

  // the categories (ids; 0 is none)
  virtual int categoryOfNexus(int nexusId) const        = 0;
  virtual int categoryByName(const QString& name) const = 0;
  virtual int addCategory(const QString& name, const QString& nexusName,
                          int nexusId)                  = 0;
  virtual QString categoryName(int id) const            = 0;

  // the instances
  virtual bool canChangeInstance() const                  = 0;
  virtual QString instancePath(const QString& name) const = 0;
  virtual QStringList globalInstancePaths() const         = 0;
  virtual QString globalInstancesRootPath() const         = 0;
  // an instance for the same game, folder and edition as this one
  virtual InstanceResult createInstance(const QString& name, NewInstance& created,
                                        QStringList& log) = 0;
  // what this instance already settled, for the new one
  virtual QDir instanceDir() const                 = 0;
  virtual bool themeChoiceCompleted() const        = 0;
  virtual std::optional<QString> styleName() const = 0;
  // closes and starts again in the instance; false when closing isn't possible now
  virtual bool restartInto(const NewInstance& created) = 0;

  // the user
  virtual void warn(const QString& title, const QString& text)             = 0;
  virtual void inform(const QString& title, const QString& text)           = 0;
  virtual bool confirm(const QString& title, const QString& text)          = 0;
  virtual Answer askYesNoCancel(const QString& title, const QString& text) = 0;
  // a notice with Ok and Cancel
  virtual bool confirmRestart(const QString& title, const QString& text)  = 0;
  virtual ExistingChoice askExisting(const QStringList& names, int count) = 0;
  virtual DeletedChoice askDeleted(const QStringList& names, int count)   = 0;
  virtual bool confirmLowSpace(const QStringList& lines)                  = 0;
  virtual bool confirmIssues(const QStringList& issues)                   = 0;
  // a notice that goes away by itself
  virtual void status(const QString& text) = 0;
  virtual void beep()                      = 0;
  virtual void openUrl(const QUrl& url)    = 0;
};
