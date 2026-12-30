// MO2 Revamped: stand-ins for everything the organizer*host.cpp forwarders talk to (not
// shipped): the core and what it holds, Nexus, the settings, the instances, the windows and
// the helpers they call. coverage.ps1 force-includes this into every translation unit of
// organizerhosts_test (moc runs on it), and the include guards below keep the real headers
// out. Each call is written to hosts::calls with its arguments, so the test can check that a
// host passes on what it was given, and answers with what the test set.
#pragma once

#define ORGANIZERCORE_H
#define SETTINGS_H
#define MODINFO_H
#define CATEGORIES_H
#define NEXUSINTERFACE_H
#define NXMACCESSMANAGER_H
#define DOWNLOADMANAGER_H
#define INSTALLATIONMANAGER_H
#define MODLIST_H
#define PLUGINLIST_H
#define PROFILE_H
#define PLUGINCONTAINER_H
#define MO2_GAME_FEATURES_H
#define MODORGANIZER_INSTANCEMANAGER_INCLUDED
#define MODORGANIZER_CREATEINSTANCEDIALOG_INCLUDED
#define QUERYOVERWRITEDIALOG_H
#define SELECTIONDIALOG_H
#define MESSAGEDIALOG_H
#define MO_TEXTEDITOR_H
#define FLUENTDIALOGS_H
#define FLUENTICONS_H
#define MO2R_USERTHEME_H
#define PROCESSRUNNER_H
#define BORDERLESSWINDOW_H
#define WABBAJACKINSTANCE_H
#define WABBAJACKDOWNLOADS_H
#define MODORGANIZER_LOOT_H
#define COLLECTIONSESSION_H

#include "apiuseraccount.h"
#include "rootcopy.h"
#include "rootlaunch.h"
#include "serverinfo.h"

#include <archive.h>
#include <executableinfo.h>
#include <gameplugins.h>
#include <guessedvalue.h>
#include <iinstallationmanager.h>
#include <imodinterface.h>
#include <imoinfo.h>
#include <iplugingame.h>
#include <iplugininstaller.h>
#include <ipluginlist.h>
#include <iprofile.h>
#include <log.h>
#include <modrepositoryfileinfo.h>
#include <scriptextender.h>
#include <versioninfo.h>
#include <lootcli/lootcli.h>

#include <QDialog>
#include <QDir>
#include <QHash>
#include <QJsonObject>
#include <QLabel>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QObject>
#include <QPushButton>
#include <QSharedPointer>
#include <QString>
#include <QStringList>
#include <QUrl>
#include <QVBoxLayout>
#include <QVariant>

#include <boost/signals2.hpp>

#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <typeindex>
#include <utility>
#include <vector>

class OrganizerCore;
class PluginContainer;
class Profile;
class IUserInterface;
class IProcessHost;
class ILootHost;
class ICollectionHost;
class ExecutablesList;
class IWabbajackDownloadHost;
class IWabbajackInstanceHost;

namespace hosts
{
inline QStringList calls;
inline void note(const QString& what)
{
  calls << what;
}
inline QStringList take()
{
  QStringList result = calls;
  calls.clear();
  return result;
}
// an address that stands for an object the host only passes on
template <class T>
T* token(quintptr n)
{
  return reinterpret_cast<T*>(n * 16);
}
template <class T>
std::shared_ptr<T> shared(quintptr n)
{
  return std::shared_ptr<T>(std::shared_ptr<void>(), token<T>(n));
}
inline QString num(const void* p)
{
  return QString::number(reinterpret_cast<quintptr>(p) / 16);
}
}  // namespace hosts

// ---- Nexus

class NXMAccessManager : public QObject
{
  Q_OBJECT

public:
  QNetworkAccessManager network;
  QStringList got;

  QString userAgent(const QString& subModule = {}) const
  {
    return "agent/" + subModule;
  }
  QNetworkReply* get(const QNetworkRequest& request)
  {
    got << request.url().toString();
    return network.get(request);
  }

signals:
  void credentialsReceived(const APIUserAccount& user);
};

class NexusInterface : public QObject
{
  Q_OBJECT

public:
  enum Status
  {
    REMOVED  = 6,
    ARCHIVED = 7
  };

  NXMAccessManager access;
  APIUserAccount account;
  int nextId = 100;

  static NexusInterface& instance()
  {
    static NexusInterface n;
    return n;
  }

  NXMAccessManager* getAccessManager() { return &access; }
  static void parseCurrentNexusFileName(const QString& file, QString& modName, int& modID,
                                        QString& version)
  {
    hosts::note("nexus.parse " + file);
    modName = "parsed";
    modID   = 5;
    version = "1.5";
  }
  static void interpretNexusFileName(const QString& file, QString& modName, int& modID,
                                     bool query)
  {
    hosts::note(QString("nexus.interpret %1 %2").arg(file).arg(query));
    modName = "interpreted";
    modID   = 6;
  }

  int requestDescription(const QString& game, int mod, QObject* receiver,
                         const QVariant& data, const QString& sub)
  {
    return request("description", game, mod, 0, receiver, data, sub);
  }
  int requestFiles(const QString& game, int mod, QObject* receiver, const QVariant& data,
                   const QString& sub)
  {
    return request("files", game, mod, 0, receiver, data, sub);
  }
  int requestFileInfo(const QString& game, int mod, int file, QObject* receiver,
                      const QVariant& data, const QString& sub)
  {
    return request("fileInfo", game, mod, file, receiver, data, sub);
  }
  int requestDownloadURL(const QString& game, int mod, int file, QObject* receiver,
                         const QVariant& data, const QString& sub)
  {
    return request("url", game, mod, file, receiver, data, sub);
  }
  int requestInfoFromMd5(const QString& game, QByteArray& hash, QObject* receiver,
                         const QVariant& data, const QString& sub)
  {
    return request("md5 " + hash.toHex(), game, 0, 0, receiver, data, sub);
  }
  int requestApiPath(const QString& path, const QVariant& data, const QString& sub)
  {
    hosts::note(QString("nexus.api %1 %2 %3").arg(path, data.toString(), sub));
    return nextId++;
  }
  int requestGraphQL(const QString& query, const QJsonObject& variables,
                     const QVariant& data, const QString& sub)
  {
    hosts::note(QString("nexus.graphql %1 %2 %3 %4")
                    .arg(query)
                    .arg(variables.size())
                    .arg(data.isValid())
                    .arg(sub));
    return nextId++;
  }
  std::vector<std::pair<QString, QString>> getGameChoices(const MOBase::IPluginGame* g)
  {
    return {{"choice", hosts::num(g)}};
  }
  QString getModURL(int mod, const QString& game) const
  {
    return QString("url %1 %2").arg(mod).arg(game);
  }
  void setPluginContainer(PluginContainer* c)
  {
    hosts::note("nexus.container " + hosts::num(c));
  }
  APIUserAccount getAPIUserAccount() const { return account; }

signals:
  void nxmApiV2Available(QVariant userData, QVariant resultData, int requestID);
  void nxmRequestFailed(QString gameName, int modID, int fileID, QVariant userData,
                        int requestID, int errorCode, const QString& errorMessage);
  void nxmRequestDropped(QString gameName, int modID, int fileID, QVariant userData,
                         int requestID, int errorCode, const QString& errorMessage);

private:
  int request(const QString& what, const QString& game, int mod, int file,
              QObject* receiver, const QVariant& data, const QString& sub)
  {
    hosts::note(QString("nexus.%1 %2 %3 %4 %5 %6 [%7]")
                    .arg(what, game)
                    .arg(mod)
                    .arg(file)
                    .arg(hosts::num(receiver), data.toString(), sub));
    return nextId++;
  }
};

// ---- the managers and lists

class DownloadManager : public QObject
{
  Q_OBJECT

public:
  enum DownloadState
  {
    STATE_STARTED,
    STATE_DOWNLOADING,
    STATE_READY,
    STATE_ERROR
  };

  using SignalDownloadCallback = boost::signals2::signal<void(int)>;
  SignalDownloadCallback complete, failed, removed;

  std::unique_ptr<MOBase::ModRepositoryFileInfo> info;

  boost::signals2::connection onDownloadComplete(const std::function<void(int)>& f)
  {
    return complete.connect(f);
  }
  boost::signals2::connection onDownloadFailed(const std::function<void(int)>& f)
  {
    return failed.connect(f);
  }
  boost::signals2::connection onDownloadRemoved(const std::function<void(int)>& f)
  {
    return removed.connect(f);
  }
  QString getOutputDirectory() const { return "downloads here"; }
  int numTotalDownloads() const { return 2; }
  const MOBase::ModRepositoryFileInfo* getFileInfo(int i) const
  {
    return i == 0 ? info.get() : nullptr;
  }
  DownloadState getState(int i) const { return i == 0 ? STATE_READY : STATE_ERROR; }
  QString getFileName(int i) const { return QString("file %1").arg(i); }
  qint64 getFileSize(int i) const { return 1000 + i; }
  QString getFilePath(int i) const { return QString("path %1").arg(i); }
  QString getLastError(int i) const { return QString("error %1").arg(i); }
  std::pair<int, QString> getProgress(int i) const { return {50 + i, "speed"}; }
  int numPendingDownloads() const { return 2; }
  std::tuple<QString, int, int> getPendingDownload(int i) const
  {
    return {"game", 10 + i, 20 + i};
  }
  bool addNXMDownload(const QString& url, bool x)
  {
    hosts::note(QString("dm.nxm %1 %2").arg(url).arg(x));
    return true;
  }

signals:
  void update(int row);
  void stateChanged(int row, DownloadManager::DownloadState state);
  void downloadAdded();
};

class InstallationManager : public QObject
{
  Q_OBJECT

public:
  bool running = false;
  // the folders approved when the install ran
  QStringList approved;

  QStringList getSupportedExtensions() const { return {"zip", "7z"}; }
  void setApprovedReplacements(const QStringList& list)
  {
    hosts::note("im.approved " + list.join(","));
    approved = list;
  }
  bool isRunning() const { return running; }
  bool extracting = false;
  bool cancelExtraction()
  {
    hosts::note("im.cancel");
    return extracting;
  }

signals:
  void extractionProgress(int percent);
};

class ModList : public QObject
{
  Q_OBJECT

public:
  int priority(const QString& name) const { return static_cast<int>(name.size()); }
  bool setActive(const QString& name, bool active)
  {
    hosts::note(QString("ml.active %1 %2").arg(name).arg(active));
    return true;
  }
  int setActive(const QStringList& names, bool active)
  {
    hosts::note(QString("ml.actives %1 %2").arg(names.join(",")).arg(active));
    return 0;
  }
  void removeModsForce(const QStringList& names)
  {
    hosts::note("ml.remove " + names.join(","));
  }

signals:
  void layoutAboutToBeChanged();
  void layoutChanged();
};

class PluginList
{
public:
  std::vector<std::pair<QString, bool>> plugins;

  int rowCount() const { return static_cast<int>(plugins.size()); }
  bool isEnabled(int row) const { return plugins.at(row).second; }
  QString getName(int row) const { return plugins.at(row).first; }
  MOBase::IPluginList::PluginStates state(const QString& name) const
  {
    return name == "gone.esp" ? MOBase::IPluginList::STATE_MISSING
                              : MOBase::IPluginList::STATE_ACTIVE;
  }
  void setState(const QString& name, MOBase::IPluginList::PluginStates s)
  {
    hosts::note(QString("pl.state %1 %2").arg(name).arg(static_cast<int>(s)));
  }
  QStringList pluginNames() const { return {"a.esp", "b.esm"}; }
  int priority(const QString& name) const { return static_cast<int>(name.size()); }
  bool isMasterFlagged(const QString& name) const { return name.endsWith(".esm"); }
  void setLoadOrder(const QStringList& order)
  {
    hosts::note("pl.order " + order.join(","));
  }
  void refreshLoadOrder() { hosts::note("pl.refresh"); }
};

// ---- the profile

class GameFeatures;

class Profile : public QObject, public MOBase::IProfile
{
  Q_OBJECT

public:
  QString m_name = "Default";
  bool m_local   = false;
  std::vector<std::pair<QString, int>> m_enabled;  // by index: name, priority

  Profile() = default;
  // making a profile: a name "bad" can't be made
  Profile(const QString& name, const MOBase::IPluginGame* game, GameFeatures&,
          bool defaults)
      : m_name(name)
  {
    if (name == "bad") {
      throw std::runtime_error("that name is taken");
    }
    hosts::note(QString("profile.new %1 %2 %3")
                    .arg(name, hosts::num(game))
                    .arg(defaults));
  }

  // IProfile
  QString name() const override { return m_name; }
  QString absolutePath() const override { return "profile folder"; }
  bool localSavesEnabled() const override { return false; }
  bool localSettingsEnabled() const override { return m_local; }
  bool invalidationActive(bool*) const override { return false; }
  QString absoluteIniFilePath(QString ini) const override { return "ini " + ini; }

  bool modEnabled(unsigned int i) const { return i % 2 == 0; }
  int getModPriority(unsigned int i) const { return 10 + static_cast<int>(i); }
  bool setModPriority(unsigned int i, int& priority)
  {
    hosts::note(QString("profile.priority %1 %2").arg(i).arg(priority));
    priority = 99;
    return true;
  }
  void setModEnabled(unsigned int i, bool enabled)
  {
    hosts::note(QString("profile.enable %1 %2").arg(i).arg(enabled));
  }
  void setModsEnabled(const QList<unsigned int>& on, const QList<unsigned int>& off)
  {
    hosts::note(QString("profile.enables %1 %2").arg(on.size()).arg(off.size()));
  }
  void cancelModlistWrite() { hosts::note("profile.cancelWrite"); }
  void writeModlist() { hosts::note("profile.write"); }
  bool writeWorks = true;
  bool writeModlistNow(bool onlyIfPending = false)
  {
    hosts::note(QString("profile.writeNow %1").arg(onlyIfPending));
    return writeWorks;
  }
  void refreshModStatus() { hosts::note("profile.refresh"); }
  const std::map<int, unsigned int>& getAllIndexesByPriority() const
  {
    static const std::map<int, unsigned int> m{{0, 2u}, {1, 0u}};
    return m;
  }
  std::vector<std::tuple<QString, QString, int>> getActiveMods() const
  {
    return {{"mod", "folder", 1}};
  }
  void moveModsToEnd(const std::vector<unsigned int>& mods)
  {
    QStringList l;
    for (unsigned int m : mods) {
      l << QString::number(m);
    }
    hosts::note("profile.toEnd " + l.join(","));
  }
  void enableLocalSettings(bool on)
  {
    m_local = on;
    hosts::note(QString("profile.localSettings %1").arg(on));
  }

signals:
  void modStatusChanged(const QList<unsigned int>& indices);
};

// ---- mods

class ModInfo
{
public:
  using Ptr = QSharedPointer<ModInfo>;

  static inline std::vector<Ptr> all;
  static inline Ptr overwrite;

  QString m_name, m_installationFile, m_repository, m_version;
  bool m_regular = true, m_separator = false, m_automatic = false;
  int m_primary = 0;

  static unsigned int getNumMods() { return static_cast<unsigned int>(all.size()); }
  static Ptr getByIndex(unsigned int i) { return i < all.size() ? all[i] : Ptr(); }
  static unsigned int getIndex(const QString& name)
  {
    for (unsigned int i = 0; i < all.size(); ++i) {
      if (all[i]->m_name == name) {
        return i;
      }
    }
    return UINT_MAX;
  }
  static Ptr getOverwrite() { return overwrite; }

  QString name() const { return m_name; }
  QString internalName() const { return "internal " + m_name; }
  QString absolutePath() const { return "mods/" + m_name; }
  QString installationFile() const { return m_installationFile; }
  void setRepository(const QString& r) { m_repository = r; }
  bool isRegular() const { return m_regular; }
  bool isSeparator() const { return m_separator; }
  bool hasAutomaticPriority() const { return m_automatic; }
  void setVersion(const MOBase::VersionInfo& v) { m_version = v.canonicalString(); }
  void setCategory(int id, bool active)
  {
    hosts::note(QString("mod.category %1 %2 %3").arg(m_name).arg(id).arg(active));
  }
  void setPrimaryCategory(int id) { m_primary = id; }
  int primaryCategory() const { return m_primary; }
  void saveMeta() { hosts::note("mod.save " + m_name); }
};

// ---- categories: index 0 is "none"

class CategoryFactory
{
public:
  struct NexusCategory
  {
    NexusCategory(const QString& name, int id) : name(name), id(id) {}
    QString name;
    int id;
  };

  // the ids and names, by index
  std::vector<std::pair<int, QString>> categories{{0, "None"}, {11, "Armour"}, {12, "Weapons"}};
  int added = 13;  // what addCategory() answers
  bool readable = true;
  bool categoriesReadable() const { return readable; }

  static CategoryFactory& instance()
  {
    static CategoryFactory f;
    return f;
  }
  // Nexus ids 100+i are the category of index i; 900 is past the list
  unsigned int resolveNexusID(int nexusID) const
  {
    if (nexusID == 900) {
      return 50;
    }
    return nexusID >= 100 ? static_cast<unsigned int>(nexusID - 100) : 0;
  }
  int getCategoryID(unsigned int index) const { return categories.at(index).first; }
  size_t numCategories() const { return categories.size(); }
  QString getCategoryName(unsigned int index) const
  {
    return categories.at(index).second;
  }
  QString getCategoryNameByID(int id) const { return QString("name of %1").arg(id); }
  int addCategory(const QString& name, const std::vector<NexusCategory>& nexus, int parent)
  {
    hosts::note(QString("categories.add %1 %2 %3 %4")
                    .arg(name)
                    .arg(nexus.size())
                    .arg(nexus.empty() ? QString()
                                       : nexus[0].name + QString::number(nexus[0].id))
                    .arg(parent));
    return added;
  }
};

// ---- the settings

// settings.h undefines Windows' `interface`; the headers of the env sources that need it
// come first, as this header is in every translation unit
#include <Wbemidl.h>
#include <comdef.h>
#include <netfw.h>
#include <wscapi.h>
#ifdef interface
#undef interface
#endif

class Settings
{
public:
  struct Nexus
  {
    bool mappings = true;
    bool categoryMappings() const { return mappings; }
  };
  struct Network
  {
    ServerList list;
    bool offline = false;
    ServerList servers() const { return list; }
    bool offlineMode() const { return offline; }
  };
  struct Game
  {
    bool forced = false;
    std::optional<QString> ed;
    bool forceEnableCoreFiles() const { return forced; }
    std::optional<QString> edition() const { return ed; }
  };
  struct Paths
  {
    QString mods() const { return "mods folder"; }
    QString overwrite() const { return "overwrite folder"; }
    QString base() const { return "base folder"; }
    QString downloads() const { return "downloads folder"; }
    QString profiles() const { return "profiles folder"; }
  };
  struct Diagnostics
  {
    lootcli::LogLevels lootLogLevel() const { return lootcli::LogLevels::Warning; }
  };
  struct Interface
  {
    bool themeDone = true;
    QString language() const { return "es"; }
    bool themeChoicePromptCompleted() const { return themeDone; }
    std::optional<QString> styleName() const { return QString("style"); }
  };
  struct Colors
  {
    bool colorSeparatorScrollbar() const { return true; }
    QColor pluginListContained() const;
  };

  Nexus m_nexus;
  Network m_network;
  Game m_game;
  Paths m_paths;
  Diagnostics m_diagnostics;
  Interface m_interface;
  Colors m_colors;
  bool keepBackup = false;
  QString file    = "c:/instance/ModOrganizer.ini";
  QHash<QString, QVariant> values;

  static Settings& instance()
  {
    static Settings s;
    return s;
  }

  bool keepBackupOnInstall() const { return keepBackup; }
  void setKeepBackupOnInstall(bool b) { keepBackup = b; }
  const Nexus& nexus() const { return m_nexus; }
  const Network& network() const { return m_network; }
  const Game& game() const { return m_game; }
  const Paths& paths() const { return m_paths; }
  const Diagnostics& diagnostics() const { return m_diagnostics; }
  const Interface& interface() const { return m_interface; }
  const Colors& colors() const { return m_colors; }
  QString filename() const { return file; }
  bool profileLocalInis() const { return true; }
  bool profileLocalSaves() const { return false; }
  bool profileArchiveInvalidation() const { return true; }
  QString eldenRingDefaultSaveMode() const { return "global"; }
  QVariant instanceValue(const QString& ini, const QString& global) const
  {
    return global.isEmpty() ? values.value(ini) : values.value(ini, "from " + global);
  }
  void setInstanceValue(const QString& ini, const QVariant& v) { values[ini] = v; }
};

class GlobalSettings
{
public:
  static inline QHash<QString, QVariant> values;
  static QVariant value(const QString& key, const QVariant& fallback = {})
  {
    return values.value(key, fallback);
  }
  static void setValue(const QString& key, const QVariant& v) { values[key] = v; }
};

// ---- the plugins and the game's features

class PluginContainer
{
public:
  std::vector<MOBase::IPluginInstaller*> installerList;
  std::vector<MOBase::IPluginGame*> games;
  std::set<const MOBase::IPluginInstaller*> disabled;

  bool isEnabled(MOBase::IPluginInstaller* i) const { return !disabled.count(i); }
  template <class T>
  const std::vector<T*>& plugins() const
  {
    if constexpr (std::is_same_v<T, MOBase::IPluginInstaller>) {
      return installerList;
    } else {
      return games;
    }
  }
};

class GameFeatures
{
public:
  std::map<std::type_index, std::shared_ptr<void>> features;

  template <class T>
  std::shared_ptr<T> gameFeature() const
  {
    const auto it = features.find(typeid(T));
    return it == features.end() ? nullptr : std::static_pointer_cast<T>(it->second);
  }
};

// ---- the windows

class MessageDialog
{
public:
  static void showMessage(const QString& text, QWidget* reference, bool toFront = true)
  {
    hosts::note(QString("message %1 %2 %3")
                    .arg(text)
                    .arg(reference != nullptr)
                    .arg(toFront));
  }
  static void showStatus(const QString& text) { hosts::note("status " + text); }
};

class SelectionDialog
{
public:
  static inline bool accept = true;
  static inline int pick    = 0;
  std::vector<std::pair<QString, QVariant>> choices;

  explicit SelectionDialog(const QString& question)
  {
    hosts::note("selection " + question);
  }
  void addChoice(const QString& text, const QString& description, const QVariant& data)
  {
    hosts::note("choice " + text + " " + description);
    choices.push_back({text, data});
  }
  int exec() { return accept ? QDialog::Accepted : QDialog::Rejected; }
  QVariant getChoiceData() const { return choices.at(pick).second; }
};

class QueryOverwriteDialog
{
public:
  enum Action
  {
    ACT_NONE,
    ACT_MERGE,
    ACT_REPLACE,
    ACT_RENAME
  };
  enum Backup
  {
    BACKUP_NO,
    BACKUP_YES
  };

  static inline bool accept   = true;
  static inline Action chosen = ACT_MERGE;
  Backup start;

  QueryOverwriteDialog(QWidget*, Backup b) : start(b) {}
  void setModName(const QString& n)
  {
    hosts::note(QString("overwrite %1 %2").arg(n).arg(static_cast<int>(start)));
  }
  int exec() { return accept; }
  Action action() const { return chosen; }
  bool backup() const { return start == BACKUP_YES; }
};

class FluentContentDialog : public QDialog
{
public:
  FluentContentDialog(QWidget* parent, const QString& objectName, const QString& title,
                      const QString& text)
      : QDialog(parent)
  {
    setObjectName(objectName);
    setWindowTitle(title);
    m_body = new QVBoxLayout(this);
    m_body->addWidget(new QLabel(text, this));
  }
  QVBoxLayout* body() const { return m_body; }
  QPushButton* addButton(const QString& text, bool primary = false)
  {
    auto* button = new QPushButton(text, this);
    button->setDefault(primary);
    m_body->addWidget(button);
    return button;
  }
  void askFirst(QPushButton* button) { button->setFocus(); }

private:
  QVBoxLayout* m_body;
};

QString offlineNotesHtml(const QString& notes);

namespace FluentIcons
{
enum class Tone
{
  Normal,
  Muted
};
QColor color(Tone tone);
}  // namespace FluentIcons

namespace UserTheme
{
QColor highlight(const QColor& color);
}

// ---- the instances

class Instance
{
public:
  Instance(const QString& dir, bool portable) : directory(dir), portable(portable) {}
  QString directory;
  bool portable;
};

class InstanceManager
{
public:
  bool allowed = true;

  static InstanceManager& singleton()
  {
    static InstanceManager m;
    return m;
  }
  bool allowedToChangeInstance() const { return allowed; }
  QString instancePath(const QString& name) const { return "instances/" + name; }
  std::vector<QString> globalInstancePaths() const { return {"one", "two"}; }
  QString globalInstancesRootPath() const { return "root"; }
  void setCurrentInstance(const Instance& i)
  {
    hosts::note(QString("instances.current %1 %2").arg(i.directory).arg(i.portable));
  }
};

class CreateInstanceDialog
{
public:
  struct ProfileSettings
  {
    bool localInis;
    bool localSaves;
    bool archiveInvalidation;
    QString eldenRingSaveMode = QStringLiteral("profile");
  };

  struct CreationInfo
  {
    QString dataPath;
    QString iniPath;
  };

  static inline bool works = true;

  static CreationInfo globalCreationInfo(const QString& name,
                                         const MOBase::IPluginGame* game,
                                         const QString& gamePath, const QString& edition,
                                         const ProfileSettings& p)
  {
    hosts::note(QString("instance.info %1 %2 %3 [%4] %5%6%7 %8")
                    .arg(name, hosts::num(game), gamePath, edition)
                    .arg(p.localInis)
                    .arg(p.localSaves)
                    .arg(p.archiveInvalidation)
                    .arg(p.eldenRingSaveMode));
    return {"data of " + name, "ini of " + name};
  }
  static bool createInstance(const CreationInfo&, std::function<void(QString)> log)
  {
    log("making it");
    log(works ? "made" : "failed");
    return works;
  }
};

// ---- the core

class FakeContents
{
public:
  struct Content
  {
    QString i, n;
    QString icon() const { return i; }
    QString name() const { return n; }
  };
  template <class Fn>
  void forEachContent(const Fn& fn) const
  {
    fn(Content{"i1", "n1"});
    fn(Content{"i2", "n2"});
  }
};

struct FakeGameOrganizer
{
  MOBase::IPluginList* pluginList() const
  {
    return hosts::token<MOBase::IPluginList>(31);
  }
};

class OrganizerCore
{
public:
  enum class RefreshCallbackMode : int
  {
    RUN_NOW_IF_POSSIBLE    = 0,
    FORCE_WAIT_FOR_REFRESH = 1
  };
  enum class RefreshCallbackGroup : int
  {
    CORE     = 0,
    INTERNAL = 1,
    EXTERNAL = 2
  };

  MOBase::IPluginGame* game    = nullptr;
  Profile* profile             = nullptr;
  MOBase::IModInterface* made  = nullptr;
  ModInfo::Ptr installed;
  bool newMod = true;
  GameFeatures features;
  PluginContainer container;
  FakeContents contents;
  InstallationManager installer;
  DownloadManager downloads;
  ModList mods;
  PluginList plugins;
  FakeGameOrganizer gameOrganizer;
  std::function<void()> refreshCallback;

  const MOBase::IPluginGame* managedGame() const { return game; }
  MOBase::IPluginGame* getGame(const QString& name) const
  {
    for (auto* g : container.games) {
      if (g->gameShortName() == name || g->gameName() == name) {
        return g;
      }
    }
    return nullptr;
  }
  GameFeatures& gameFeatures() { return features; }
  PluginContainer& pluginContainer() { return container; }
  const FakeContents& modDataContents() const { return contents; }
  InstallationManager* installationManager() { return &installer; }
  DownloadManager* downloadManager() { return &downloads; }
  ModList* modList() { return &mods; }
  PluginList* pluginList() { return &plugins; }
  Settings& settings() { return Settings::instance(); }
  Profile* currentProfile() const { return profile; }
  FakeGameOrganizer* managedGameOrganizer() { return &gameOrganizer; }
  ExecutablesList* executablesList() { return hosts::token<ExecutablesList>(32); }
  MOBase::VersionInfo getVersion() const { return MOBase::VersionInfo(2, 5, 4); }

  void requestCollection(const QString& url) { hosts::note("core.collection " + url); }
  ModInfo::Ptr installArchive(const QString& archive, int priority, bool reinstall,
                              void* mod, const QString& name)
  {
    hosts::note(QString("core.installArchive %1 %2 %3 %4 %5 approved=%6")
                    .arg(archive)
                    .arg(priority)
                    .arg(reinstall)
                    .arg(mod != nullptr)
                    .arg(name, installer.approved.join(",")));
    return installed;
  }
  MOBase::IModInterface* createMod(MOBase::GuessedValue<QString>& name,
                                   bool finishReplace = true)
  {
    hosts::note(QString("core.createMod %1 %2 approved=%3")
                    .arg(static_cast<const QString&>(name))
                    .arg(finishReplace)
                    .arg(installer.approved.join(",")));
    name.update("renamed", MOBase::GUESS_USER);
    return made;
  }
  bool createdModIsNew() const { return newMod; }
  void finishCreatedMod(bool filled)
  {
    hosts::note(QString("core.finishMod %1").arg(filled));
  }
  void refresh() { hosts::note("core.refresh"); }
  void refreshInstalledMod(const QString& n) { hosts::note("core.refreshMod " + n); }
  void setDirectoryRefreshDeferred(bool d)
  {
    hosts::note(QString("core.deferred %1").arg(d));
  }
  void onNextRefresh(const std::function<void()>& f, RefreshCallbackGroup group,
                     RefreshCallbackMode mode)
  {
    hosts::note(QString("core.onNextRefresh %1 %2")
                    .arg(static_cast<int>(group))
                    .arg(static_cast<int>(mode)));
    refreshCallback = f;
  }
  void profileCreated(Profile* p) { hosts::note("core.profileCreated " + p->name()); }
  void savePluginList() { hosts::note("core.savePlugins"); }
  QString profilePath() const { return "core profile path"; }
  void prepareVFS() { hosts::note("core.vfs"); }
  void waitForDirectoryRefresh() { hosts::note("core.waitRefresh"); }
  RootLaunch::Plan planRootLaunch(const QString& profile, const QFileInfo& binary,
                                  const QString& args,
                                  const QList<MOBase::ExecutableForcedLoadSetting>& libs)
  {
    hosts::note(QString("core.plan %1 %2 %3 %4")
                    .arg(profile, binary.fileName(), args)
                    .arg(libs.size()));
    RootLaunch::Plan plan;
    return plan;
  }
  RootCopy::Result deployRootCopies(const std::vector<RootCopy::File>& files)
  {
    hosts::note(QString("core.deploy %1").arg(files.size()));
    return {};
  }
  void restoreRootCopies() { hosts::note("core.restore"); }
  bool deploymentMarks(const QString& profile, const QFileInfo& binary)
  {
    hosts::note(QString("core.marks %1 %2").arg(profile, binary.fileName()));
    return false;
  }
  bool beforeDeployedRun(const QFileInfo& binary, const QDir& cwd, const QString& args)
  {
    hosts::note(QString("core.beforeDeployed %1 %2 %3")
                    .arg(binary.fileName(), cwd.dirName(), args));
    return true;
  }
  bool deployForRun(QWidget*, const QString& profile, const QFileInfo& binary)
  {
    hosts::note(QString("core.deployForRun %1 %2").arg(profile, binary.fileName()));
    return true;
  }
  void deployedProcessStarted(HANDLE h)
  {
    hosts::note(QString("core.deployedStarted %1").arg(reinterpret_cast<quintptr>(h)));
  }
  void beginRootRun() { hosts::note("core.beginRoot"); }
  void endRootRun(HANDLE h)
  {
    hosts::note(QString("core.endRoot %1").arg(reinterpret_cast<quintptr>(h)));
  }
  bool beforeRun(const QFileInfo& binary, const QDir& cwd, const QString& args,
                 const QString& profile, const QString& overwrite,
                 const QList<MOBase::ExecutableForcedLoadSetting>& libs)
  {
    hosts::note(QString("core.beforeRun %1 %2 %3 %4 %5 %6")
                    .arg(binary.fileName(), cwd.dirName(), args, profile, overwrite)
                    .arg(libs.size()));
    return false;
  }
  void afterRun(const QFileInfo& binary, DWORD code)
  {
    hosts::note(QString("core.afterRun %1 %2").arg(binary.fileName()).arg(code));
  }
  void setLogLevel(MOBase::log::Levels level)
  {
    hosts::note(QString("core.logLevel %1").arg(static_cast<int>(level)));
  }
};

// ---- the process runner, LOOT and the collection session: the hosts make them

class ProcessRunner
{
public:
  ProcessRunner(OrganizerCore& core, IUserInterface* ui);
  ProcessRunner(std::unique_ptr<IProcessHost> host, IUserInterface* ui);
  IProcessHost* host = nullptr;
  IUserInterface* ui = nullptr;
};

class Loot
{
public:
  explicit Loot(OrganizerCore& core);
  explicit Loot(std::unique_ptr<ILootHost> host);
  ILootHost* host = nullptr;
};

namespace Collections
{
struct CollectionLink
{
  QString slug;
};
}  // namespace Collections

class CollectionSession : public QObject
{
  Q_OBJECT

public:
  CollectionSession(OrganizerCore& core, const Collections::CollectionLink& link,
                    QObject* parent = nullptr);
  CollectionSession(ICollectionHost& host, const Collections::CollectionLink& link,
                    QObject* parent = nullptr);
  ~CollectionSession() override;

  ICollectionHost* host = nullptr;
  QString slug;

public slots:
  void onApiResult(QVariant userData, QVariant result, int id)
  {
    hosts::note(QString("session.result %1 %2 %3")
                    .arg(userData.toString(), result.toString())
                    .arg(id));
  }
  void onApiFailed(QString, int, int, QVariant, int id, int code, const QString& error)
  {
    hosts::note(QString("session.failed %1 %2 %3").arg(id).arg(code).arg(error));
  }
  void onCredentialsReceived() { hosts::note("session.credentials"); }
  void onExtractionProgress(int percent)
  {
    hosts::note(QString("session.extraction %1").arg(percent));
  }
  void onDownloadUpdate(int index)
  {
    hosts::note(QString("session.update %1").arg(index));
  }
  void scheduleScan() { hosts::note("session.scan"); }

private:
  CollectionSession(std::unique_ptr<ICollectionHost> host,
                    const Collections::CollectionLink& link, QObject* parent);
  std::unique_ptr<ICollectionHost> m_ownedHost;
};

namespace BorderlessWindow
{
bool prepareLaunch(OrganizerCore& core, const QFileInfo& binary);
}

namespace Wabbajack
{
// This host test exercises only delegation. The network policy has its
// own offline tests, and the adapter must never contact a server.
inline int verifiedRequests = 0;
inline QNetworkReply* verifiedGet(QNetworkAccessManager& network,
                                  const QNetworkRequest& request)
{
  ++verifiedRequests;
  if (request.url().scheme() != QStringLiteral("data")) {
    return nullptr;
  }
  return network.get(request);
}

void showListNotice(QWidget* parent, IWabbajackInstanceHost& host);
bool confirmGameVersion(QWidget* parent, IWabbajackInstanceHost& host,
                        const QFileInfo& binary);
bool hasManualSteps(IWabbajackInstanceHost& host);
void showManualSteps(QWidget* parent, IWabbajackInstanceHost& host);
int manualFilesReminder(IWabbajackInstanceHost& host);
QString manualFilesDescription(IWabbajackInstanceHost& host);

void showListNotice(QWidget* parent, OrganizerCore& core);
bool confirmGameVersion(QWidget* parent, OrganizerCore& core, const QFileInfo& binary);
bool hasManualSteps(OrganizerCore& core);
void showManualSteps(QWidget* parent, OrganizerCore& core);
int manualFilesReminder(OrganizerCore& core);
QString manualFilesDescription(OrganizerCore& core);

class ModList;

class DownloadQueue
{
public:
  DownloadQueue(std::shared_ptr<const ModList> list, QString gameDirectory,
                QObject* parent = nullptr);
  DownloadQueue(std::shared_ptr<const ModList> list, QString gameDirectory,
                IWabbajackDownloadHost* host, QObject* parent = nullptr);
  ~DownloadQueue();

  IWabbajackDownloadHost* m_host = nullptr;
  std::unique_ptr<IWabbajackDownloadHost> m_ownedHost;
  QString directory;
};
}  // namespace Wabbajack

// the answers of the QDesktopServices handler the test sets
class UrlReceiver : public QObject
{
  Q_OBJECT

public slots:
  void open(const QUrl& url) { hosts::note("desktop " + url.toString()); }
};
