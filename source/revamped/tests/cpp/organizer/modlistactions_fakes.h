// MO2 Revamped: what modlistviewactions.cpp asks of the rest of the program, for
// modlistactions_test (not shipped). Force-included by coverage.ps1; the include guards keep
// the real headers out. The stand-ins keep a list of what was asked of them (fake::calls).
#pragma once

#define CATEGORIES_H
#define DIRECTORYREFRESHER_H
#define DOWNLOADMANAGER_H
#define FILEDIALOGMEMORY_H
#define MODORGANIZER_CATEGORIESLIST_INCLUDED
#define LISTDIALOG_H
#define MESSAGEDIALOG_H
#define MODINFODIALOG_H
#define MODLIST_H
#define MODLISTVIEW_H
#define VIEWMARKINGSCROLLBAR_H
#define NEXUSINTERFACE_H
#define NXMACCESSMANAGER_H
#define FLUENTDIALOGS_H
#define ORGANIZERCORE_H
#define OVERWRITEINFODIALOG_H
#define PLUGINLISTVIEW_H
#define SAVETEXTASDIALOG_H
#define MODINFO_H
#define MODLISTSORTPROXY_H
#define PROFILE_H
#define INSTALLATIONMANAGER_H
#define SETTINGS_H
#define IMODINTERFACE_H
#define MO_REGISTER_DIRECTORYENTRY_INCLUDED
#define MO_REGISTER_FILESREGISTER_INCLUDED
#define MO_REGISTER_FILESORIGIN_INCLUDED
#define UTIL_H

#include <guessedvalue.h>
#include <log.h>
#include <report.h>
#include <utility.h>
#include <versioninfo.h>

#include <QColor>
#include <QDateTime>
#include <QDialog>
#include <QElapsedTimer>
#include <QHBoxLayout>
#include <QPushButton>
#include <QScrollBar>
#include <QSharedPointer>
#include <QStandardItemModel>
#include <QUrl>
#include <QVBoxLayout>
#include <QWidget>

#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <stdexcept>
#include <vector>

#include "modinfodialogfwd.h"

namespace fake
{
inline QStringList calls;
inline void call(const QString& what)
{
  calls << what;
}
}  // namespace fake

// ---- shared/

namespace MOShared
{
struct ShellRemoveResult
{
  int error    = 0;
  bool aborted = false;
  QStringList remaining;

  bool removed() const { return remaining.isEmpty(); }
};

// what the next removal does: all goes, or it stays (said by the user or not)
inline bool g_removeFails   = false;
inline bool g_removeAborted = false;

inline ShellRemoveResult shellRemove(const QStringList& paths, bool recycle, QWidget*)
{
  ShellRemoveResult result;
  for (const QString& path : paths) {
    fake::call(QString("remove%1 %2")
                   .arg(recycle ? "" : " for good")
                   .arg(QFileInfo(path).fileName()));
    if (g_removeFails) {
      result.remaining << path;
      result.aborted = g_removeAborted;
      result.error   = 32;
    } else if (QFileInfo(path).isDir()) {
      QDir(path).removeRecursively();
    } else {
      QFile::remove(path);
    }
  }
  return result;
}

class FilesOrigin
{
public:
  int m_id = 0;
  QString m_name;

  int getID() const { return m_id; }
  void enable(bool on)
  {
    fake::call(QString("origin %1 %2").arg(m_name).arg(on ? "on" : "off"));
  }
};

class FileRegister
{
public:
  void sortOrigins() { fake::call("sortOrigins"); }
};

class DirectoryEntry
{
public:
  std::map<std::wstring, FilesOrigin> origins;
  std::shared_ptr<FileRegister> files = std::make_shared<FileRegister>();

  void add(const QString& name, int id)
  {
    origins[name.toStdWString()] = {id, name};
  }
  bool originExists(const std::wstring& name) const { return origins.contains(name); }
  FilesOrigin& getOriginByName(const std::wstring& name)
  {
    const auto it = origins.find(name);
    if (it == origins.end()) {
      throw std::runtime_error("no such origin");
    }
    return it->second;
  }
  std::shared_ptr<FileRegister> getFileRegister() const { return files; }
};
}  // namespace MOShared

// ---- the mods

namespace MOBase
{
class IModInterface
{
public:
  QString m_path;
  QString absolutePath() const { return m_path; }
};
}  // namespace MOBase

class PluginContainer
{};

class ModInfo
{
public:
  using Ptr = QSharedPointer<ModInfo>;

  enum EFlag
  {
    FLAG_BACKUP,
    FLAG_SEPARATOR,
    FLAG_OVERWRITE,
    FLAG_FOREIGN,
    FLAG_HIDDEN_FILES
  };

  QString m_name;
  QString m_path;
  QString m_game = "skyrimse";
  QString m_repository;
  QString m_installationFile;
  QString m_comments;
  QUrl m_url;
  MOBase::VersionInfo m_version;
  MOBase::VersionInfo m_newest;
  QDateTime m_created{QDate(2026, 1, 2), QTime(3, 4, 5)};
  QColor m_color;
  std::set<EFlag> m_flags;
  std::set<unsigned int> m_overwrite;
  std::set<unsigned int> m_overwritten;
  std::set<int> m_categories;
  int m_primary       = -1;
  int m_nexusId       = 0;
  int m_nexusCategory = 0;
  bool m_update       = false;

  static inline std::vector<Ptr> all;
  static inline bool checkStarts = false;

  static Ptr getByIndex(unsigned int index)
  {
    if (index >= all.size()) {
      throw std::runtime_error("no mod at this index");
    }
    return all[index];
  }
  static unsigned int getIndex(const QString& name)
  {
    for (unsigned int i = 0; i < all.size(); ++i) {
      if (all[i]->m_name.compare(name, Qt::CaseInsensitive) == 0) {
        return i;
      }
    }
    return UINT_MAX;
  }
  static Ptr getByName(const QString& name)
  {
    const auto i = getIndex(name);
    return i == UINT_MAX ? Ptr() : all[i];
  }
  static unsigned int getNumMods() { return static_cast<unsigned int>(all.size()); }
  static Ptr getOverwrite()
  {
    for (const auto& mod : all) {
      if (mod->isOverwrite()) {
        return mod;
      }
    }
    return {};
  }
  static bool checkAllForUpdate(PluginContainer*, QObject*)
  {
    fake::call("checkAllForUpdate");
    return checkStarts;
  }
  static void manualUpdateCheck(QObject*, const std::multimap<QString, int>& ids)
  {
    QStringList list;
    for (const auto& [game, id] : ids) {
      list << game + ":" + QString::number(id);
    }
    fake::call("manualUpdateCheck " + list.join(","));
  }
  // the real rules are modinfo.cpp's, tested there
  static bool isReservedDeviceName(const QString& name)
  {
    // (a bare "CON" is already refused by the name filter)
    return name.startsWith("nul.", Qt::CaseInsensitive);
  }
  static bool isBackupName(const QString& name) { return name.endsWith("_backup"); }
  static bool isSeparatorName(const QString& name)
  {
    return name.endsWith("_separator");
  }
  static bool isReservedModName(const QString& name)
  {
    return name.compare("data", Qt::CaseInsensitive) == 0;
  }
  static QString reservedModNameMessage(const QString& name)
  {
    return "reserved name " + name;
  }

  bool has(EFlag f) const { return m_flags.contains(f); }
  bool isSeparator() const { return has(FLAG_SEPARATOR); }
  bool isOverwrite() const { return has(FLAG_OVERWRITE); }
  bool isForeign() const { return has(FLAG_FOREIGN); }
  bool isBackup() const { return has(FLAG_BACKUP); }
  // backups are regular mods too, as in the program
  bool isRegular() const
  {
    return !isSeparator() && !isOverwrite() && !isForeign();
  }
  std::vector<EFlag> getFlags() const { return {m_flags.begin(), m_flags.end()}; }

  QString name() const { return m_name; }
  QString internalName() const { return m_name; }
  QString absolutePath() const { return m_path; }
  QString installationFile() const { return m_installationFile; }
  std::set<std::pair<int, int>> ids;
  auto installedFiles() const { return ids; }
  QString gameName() const { return m_game; }
  QString repository() const { return m_repository; }
  QString comments() const { return m_comments; }
  int nexusId() const { return m_nexusId; }
  int getNexusCategory() const { return m_nexusCategory; }
  void setNexusCategory(int id) { m_nexusCategory = id; }
  QDateTime creationTime() const { return m_created; }
  QUrl parseCustomURL() const { return m_url; }
  QColor color() const { return m_color; }
  void setColor(const QColor& c) { m_color = c; }
  const std::set<unsigned int>& getModOverwrite() const { return m_overwrite; }
  const std::set<unsigned int>& getModOverwritten() const { return m_overwritten; }
  MOBase::VersionInfo version() const { return m_version; }
  MOBase::VersionInfo newestVersion() const { return m_newest; }
  void setVersion(const MOBase::VersionInfo& v) { m_version = v; }
  void setNewestVersion(const MOBase::VersionInfo& v) { m_newest = v; }
  bool updateAvailable() const { return m_update; }
  void markValidated(bool on) { fake::call(m_name + " validated " + QString::number(on)); }
  void ignoreUpdate(bool on) { fake::call(m_name + " ignore " + QString::number(on)); }
  void markConverted(bool on) { fake::call(m_name + " converted " + QString::number(on)); }
  void track(bool on) { fake::call(m_name + " track " + QString::number(on)); }
  void endorse(bool on) { fake::call(m_name + " endorse " + QString::number(on)); }
  void setNeverEndorse() { fake::call(m_name + " never endorse"); }
  void saveMeta() { fake::call(m_name + " saveMeta"); }
  bool stealFiles() const { return false; }
  QStringList archives() const { return {}; }

  // The categories by name. IDs 98 and 99 intentionally share a label,
  // and a lookup by name can only find the first of them.
  const std::set<int>& getCategories() const { return m_categories; }
  QStringList categories() const
  {
    QStringList result;
    for (int id : m_categories) {
      result << "c" + QString::number(id == 99 ? 98 : id);
    }
    return result;
  }
  void removeCategory(const QString& name) { setCategory(name.mid(1).toInt(), false); }
  // as ModInfoRegular does it
  void setCategory(int id, bool active)
  {
    if (active) {
      m_categories.insert(id);
      if (m_primary == -1) {
        m_primary = id;
      }
    } else {
      m_categories.erase(id);
      if (id == m_primary) {
        m_primary = m_categories.empty() ? -1 : *m_categories.begin();
      }
    }
  }
  void setPrimaryCategory(int id) { m_primary = id; }
  int primaryCategory() const { return m_primary; }
  bool categorySet(int id) const { return m_categories.contains(id); }
};

class CategoryFactory
{
public:
  static constexpr int UpdateAvailable = 77;
  bool categoriesReadable() const { return true; }

  // Nexus category to the category's index; 0 is "not mapped"
  std::map<int, unsigned int> nexus;

  static CategoryFactory& instance()
  {
    static CategoryFactory factory;
    return factory;
  }
  unsigned int resolveNexusID(int id) const
  {
    const auto it = nexus.find(id);
    return it == nexus.end() ? 0 : it->second;
  }
  int getCategoryID(unsigned int index) const { return static_cast<int>(index) * 10; }
  bool categoryExists(int id) const { return id > 0; }
  QString getCategoryNameByID(int id) const { return "name" + QString::number(id); }
};

// ---- the profile and the lists

class Profile
{
public:
  static constexpr int MinimumPriority = 0;
  static constexpr int MaximumPriority = INT_MAX;

  std::map<int, unsigned int> byPriority;
  std::set<unsigned int> enabled;

  int getModPriority(unsigned int index) const
  {
    for (const auto& [priority, i] : byPriority) {
      if (i == index) {
        return priority;
      }
    }
    throw std::runtime_error("mod without a priority");
  }
  const std::map<int, unsigned int>& getAllIndexesByPriority() const
  {
    return byPriority;
  }
  bool modEnabled(unsigned int index) const { return enabled.contains(index); }
};

class ModList : public QStandardItemModel
{
public:
  enum
  {
    IndexRole    = Qt::UserRole + 1,
    PriorityRole = Qt::UserRole + 2
  };
  enum
  {
    COL_NAME     = 0,
    COL_PRIORITY = 1
  };

  bool aboutToChange = true;
  bool removeThrows  = false;

  void resetRows()
  {
    beginResetModel();
    endResetModel();
  }

  static QString list(const QModelIndexList& indices)
  {
    QStringList result;
    for (const auto& i : indices) {
      result << i.data(IndexRole).toString();
    }
    return result.join(",");
  }

  ModInfo* getMod(const QString& name) const
  {
    return ModInfo::getByName(name).data();
  }
  void changeModPriority(int index, int priority)
  {
    fake::call(QString("priority %1 -> %2").arg(index).arg(priority));
  }
  void changeModsPriority(const QModelIndexList& indices, int priority)
  {
    fake::call(QString("priorities %1 -> %2").arg(list(indices)).arg(priority));
  }
  void setActive(const QModelIndexList& indices, bool on)
  {
    fake::call(QString("active %1 %2").arg(list(indices)).arg(on));
  }
  QStringList allMods() const
  {
    QStringList result;
    for (const auto& mod : ModInfo::all) {
      result << mod->name();
    }
    return result;
  }
  QStringList allModsByProfilePriority() const { return allMods(); }
  void notifyChange(int first, int last = -1)
  {
    fake::call(last < 0 ? QString("notify %1").arg(first)
                        : QString("notify %1-%2").arg(first).arg(last));
  }
  void removeModsForce(const QStringList& names)
  {
    fake::call("removeMods " + names.join(","));
    if (removeThrows) {
      throw std::runtime_error("removal broke");
    }
  }
  bool removeRows(int row, int count, const QModelIndex& = {}) override
  {
    fake::call(QString("removeRows %1 %2").arg(row).arg(count));
    if (removeThrows) {
      throw std::runtime_error("removal broke");
    }
    return true;
  }
  bool modInfoAboutToChange(ModInfo::Ptr mod)
  {
    fake::call("aboutToChange " + mod->name());
    return aboutToChange;
  }
  void modInfoChanged(ModInfo::Ptr mod) { fake::call("changed " + mod->name()); }
};

class ModListSortProxy
{
public:
  enum CriteriaType
  {
    TypeSpecial
  };
  struct Criteria
  {
    CriteriaType type;
    int id;
    bool inverse;
  };
};

class FilterList
{
public:
  void select(const std::vector<ModListSortProxy::Criteria>& criteria)
  {
    for (const auto& c : criteria) {
      fake::call("filter " + QString::number(c.id));
    }
  }
};

class ViewMarkingScrollBar : public QScrollBar
{
public:
  using QScrollBar::QScrollBar;
  void invalidateMarks() { fake::call("invalidateMarks"); }
};

// the view shows the model as it is
class ModListView : public QWidget
{
public:
  struct Counts
  {
    struct
    {
      int regular = 0;
      int active  = 0;
    } visible;
  };

  QElapsedTimer m_doubleClick;
  ModList* list = nullptr;
  int column    = ModList::COL_PRIORITY;
  Qt::SortOrder order = Qt::AscendingOrder;
  Counts counts;
  bool filtered     = false;
  bool editThrows   = false;
  std::set<unsigned int> hidden;
  ViewMarkingScrollBar* bar;
  QItemSelectionModel* selection = nullptr;

  explicit ModListView(QWidget* parent)
      : QWidget(parent), bar(new ViewMarkingScrollBar(this))
  {}

  int sortColumn() const { return column; }
  Qt::SortOrder sortOrder() const { return order; }
  Counts counters() const { return counts; }
  bool isFilterActive() const { return filtered; }
  bool isModVisible(unsigned int i) const { return !hidden.contains(i); }
  QAbstractItemModel* model() const { return list; }
  QModelIndex indexModelToView(const QModelIndex& i) const { return i; }
  QModelIndexList indexModelToView(const QModelIndexList& i) const { return i; }
  QModelIndexList indexViewToModel(const QModelIndexList& i) const { return i; }
  void scrollToAndSelect(const QModelIndex& i)
  {
    fake::call("select " + i.data(ModList::IndexRole).toString());
  }
  void scrollTo(const QModelIndex& i)
  {
    fake::call("scrollTo " + i.data(ModList::IndexRole).toString());
  }
  void edit(const QModelIndex& i)
  {
    fake::call(QString("edit %1 column %2")
                   .arg(i.data(ModList::IndexRole).toString())
                   .arg(i.column()));
    if (editThrows) {
      throw std::runtime_error("edit broke");
    }
  }
  void updateModCount() { fake::call("updateModCount"); }
  QItemSelectionModel* selectionModel() const { return selection; }
  QScrollBar* verticalScrollBar() const { return bar; }
};

class PluginListView
{
public:
  void updatePluginCount() { fake::call("updatePluginCount"); }
};

// ---- settings, Nexus and the managers

class ColorSettings
{
public:
  enum class NewSeparatorColor
  {
    Random,
    Choose,
    Previous,
    None
  };
  NewSeparatorColor mode = NewSeparatorColor::None;
  std::optional<QColor> previous;

  NewSeparatorColor newSeparatorColor() const { return mode; }
  std::optional<QColor> previousSeparatorColor() const { return previous; }
  void setPreviousSeparatorColor(const QColor& c) { previous = c; }
  void removePreviousSeparatorColor() { previous.reset(); }
};

class Settings
{
public:
  struct Paths
  {
    QString m_mods;
    QString mods() const { return m_mods; }
  };
  struct Network
  {
    bool offline = false;
    bool offlineMode() const { return offline; }
  };

  ColorSettings m_colors;
  Paths m_paths;
  Network m_network;
  bool mappings = true;
  bool categoryMappings() const { return mappings; }
  Settings& nexus() { return *this; }

  ColorSettings& colors() { return m_colors; }
  Paths& paths() { return m_paths; }
  Network& network() { return m_network; }
};

class GlobalSettings
{
public:
  static inline bool credentials = false;
  static inline bool hideQuestion = false;

  static bool hasNexusCredentials() { return credentials; }
  static bool hideAssignCategoriesQuestion() { return hideQuestion; }
  static void setHideAssignCategoriesQuestion(bool on) { hideQuestion = on; }
};

class NXMAccessManager
{
public:
  bool signedIn = false;
  bool validated() const { return signedIn; }
  void startStoredCheck() { fake::call("startStoredCheck"); }
};

class NexusInterface
{
public:
  NXMAccessManager manager;

  static NexusInterface& instance()
  {
    static NexusInterface nexus;
    return nexus;
  }
  NXMAccessManager* getAccessManager() { return &manager; }
  void requestEndorsementInfo(QObject*, QVariant, const QString&)
  {
    fake::call("requestEndorsementInfo");
  }
  void requestTrackingInfo(QObject*, QVariant, const QString&)
  {
    fake::call("requestTrackingInfo");
  }
  QString getModURL(int id, const QString& game) const
  {
    return QString("https://nexus.invalid/%1/%2").arg(game).arg(id);
  }
};

class DownloadManager
{
public:
  enum State { STATE_READY, STATE_INSTALLED, STATE_UNINSTALLED, STATE_PAUSED };
  struct Entry {
    QString path, gameName;
    int modID, fileID;
    State state = STATE_READY;
    int categoryID = 0;
    QString repository = "Nexus";
    int fileCategory = 2;
  };
  std::vector<Entry> files;
  int numTotalDownloads() const { return int(files.size()); }
  auto getState(int i) const { return files.at(i).state; }
  mutable int lookups = 0;
  const Entry* getFileInfo(int i) const
  {
    ++lookups;
    return &files.at(i);
  }
  QString getFilePath(int i) const { return files.at(i).path; }
  QString directory;
  QString getOutputDirectory() const { return directory; }
  static void startDisableDirWatcher() { fake::call("watcher off"); }
  static void endDisableDirWatcher() { fake::call("watcher on"); }
};

class InstallationManager
{
public:
  QStringList getSupportedExtensions() const { return {"zip", "7z"}; }
  QString generateBackupName(const QString& directory) const
  {
    QString name = directory + "_backup";
    for (int i = 1; QDir(name).exists(); ++i) {
      name = directory + "_backup" + QString::number(i);
    }
    return name;
  }
};

class DirectoryRefresher
{
public:
  void addModToStructure(MOShared::DirectoryEntry*, const QString& name, int priority,
                         const QString&, bool, const QStringList&)
  {
    fake::call(QString("addModToStructure %1 %2").arg(name).arg(priority));
  }
  static void cleanStructure(MOShared::DirectoryEntry*) { fake::call("cleanStructure"); }
};

class OrganizerCore
{
public:
  struct Game
  {
    QString gameShortName() const { return "SkyrimSE"; }
    QString gameName() const { return "Skyrim Special Edition"; }
    QString gameNexusName() const { return "skyrimspecialedition"; }
    QStringList primarySources() const { return {}; }
    QStringList validShortNames() const { return {"Skyrim"}; }
  } game;
  const Game* managedGame() const { return &game; }

  Profile profile;
  ModList list;
  Settings m_settings;
  DownloadManager downloads;
  InstallationManager installer;
  DirectoryRefresher refresher;
  MOShared::DirectoryEntry structure;
  PluginContainer plugins;
  QString m_downloadsPath;

  // createMod(): where the new mod goes (empty: it fails, as when cancelled)
  QString newModsIn;
  bool replaced = false;
  bool isNew    = true;
  MOBase::IModInterface created;
  bool installThrows = false;
  std::function<void()> onRefresh;
  // doAfterLogin(): kept for the test to run
  std::function<void()> afterLogin;

  Profile* currentProfile() { return &profile; }
  ModList* modList() { return &list; }
  Settings& settings() { return m_settings; }
  DownloadManager* downloadManager() { return &downloads; }
  InstallationManager* installationManager() { return &installer; }
  DirectoryRefresher* directoryRefresher() { return &refresher; }
  MOShared::DirectoryEntry* directoryStructure() { return &structure; }
  int structureHolds = 0;
  class StructureHold
  {
  public:
    explicit StructureHold(OrganizerCore& core) : m_core(core) { ++m_core.structureHolds; }
    ~StructureHold() { --m_core.structureHolds; }

  private:
    OrganizerCore& m_core;
  };
  PluginContainer& pluginContainer() { return plugins; }
  QString downloadsPath() const { return m_downloadsPath; }

  void installMod(const QString& file, int priority, bool reinstall, ModInfo::Ptr mod,
                  const QString& modName)
  {
    if (installThrows) {
      throw std::runtime_error("install broke");
    }
    fake::call(QString("install %1 %2 %3 %4 %5")
                   .arg(file)
                   .arg(priority)
                   .arg(reinstall)
                   .arg(mod ? mod->name() : QString("-"))
                   .arg(modName));
  }
  QStringList lastSection;
  void installArchive(const QString& file, int priority, bool reinstall,
                      ModInfo::Ptr mod, const QString& name, const QStringList& section)
  {
    lastSection = section;
    installMod(file, priority, reinstall, mod, name);
  }
  void installArchives(const QStringList& files, int priority, const QStringList& section)
  {
    lastSection = section;
    fake::call(QString("installArchives %1 %2").arg(files.join(",")).arg(priority));
  }
  // what createMod() leaves: a folder with its meta.ini, listed as a mod
  MOBase::IModInterface* createMod(MOBase::GuessedValue<QString>& name, bool merge = true)
  {
    const QString n = name;
    fake::call(QString("createMod %1 %2").arg(n).arg(merge));
    if (newModsIn.isEmpty()) {
      return nullptr;
    }
    created.m_path = newModsIn + "/" + n;
    QDir().mkpath(created.m_path);
    QFile meta(created.m_path + "/meta.ini");
    meta.open(QIODevice::WriteOnly);
    auto mod    = ModInfo::Ptr::create();
    mod->m_name = n;
    mod->m_path = created.m_path;
    if (ModInfo::isSeparatorName(n)) {
      mod->m_flags = {ModInfo::FLAG_SEPARATOR};
    }
    ModInfo::all.push_back(mod);
    auto* item = new QStandardItem(n);
    item->setData(static_cast<int>(ModInfo::all.size() - 1), ModList::IndexRole);
    list.appendRow({item, new QStandardItem});
    return &created;
  }
  bool createdModReplaced() const { return replaced; }
  bool createdModIsNew() const { return isNew; }
  void finishCreatedMod(bool keep) { fake::call("finishCreatedMod " + QString::number(keep)); }
  void refresh()
  {
    fake::call("refresh");
    if (onRefresh) {
      onRefresh();
    }
  }
  void refreshLists() { fake::call("refreshLists"); }
  void refreshDirectoryStructure() { fake::call("refreshDirectoryStructure"); }
  void doAfterLogin(std::function<void()> what)
  {
    fake::call("doAfterLogin");
    afterLogin = std::move(what);
  }
  void loggedInAction(QWidget*, std::function<void()> what)
  {
    fake::call("loggedInAction");
    what();
  }
  void modFilesRenamed(const std::vector<unsigned int>& mods)
  {
    QStringList l;
    for (auto i : mods) {
      l << QString::number(i);
    }
    fake::call("modFilesRenamed " + l.join(","));
  }
};

// ---- the windows

class MessageDialog
{
public:
  static void showMessage(const QString& text, QWidget*) { fake::call("message " + text); }
};

class FileDialogMemory
{
public:
  static inline QStringList next;
  static QString getOpenFileName(const QString&, QWidget*, const QString&,
                                 const QString&, const QString&) { return next.value(0); }
  static inline QString filter;
  static inline std::function<void()> whilePicking;

  static QStringList getOpenFileNames(const QString&, QWidget*, const QString&,
                                      const QString&, const QString& f, const QSize&,
                                      bool)
  {
    filter = f;
    if (whilePicking) {
      whilePicking();
    }
    return next;
  }
};

class FluentContentDialog : public QDialog
{
public:
  FluentContentDialog(QWidget* parent, const QString& objectName, const QString&,
                      const QString&)
      : QDialog(parent), m_layout(new QVBoxLayout(this))
  {
    setObjectName(objectName);
  }
  QVBoxLayout* body() { return m_layout; }
  QPushButton* addButton(const QString& text, bool = false)
  {
    auto* button = new QPushButton(text, this);
    m_layout->addWidget(button);
    return button;
  }
  void askFirst(QPushButton* button) { button->setDefault(true); }

private:
  QVBoxLayout* m_layout;
};

class ListDialog : public QDialog
{
public:
  // what the next one answers
  static inline bool accept = false;
  static inline QString answer;
  static inline QStringList offered;

  using QDialog::QDialog;
  void setChoices(const QStringList& choices) { offered = choices; }
  int exec() override { return accept ? QDialog::Accepted : QDialog::Rejected; }
  QString getChoice() const { return answer; }
};

class SaveTextAsDialog : public QDialog
{
public:
  static inline QString text;
  static inline bool throws = false;

  using QDialog::QDialog;
  void setText(const QString& t) { text = t; }
  int exec() override
  {
    if (throws) {
      throw std::runtime_error("save broke");
    }
    return 0;
  }
};

class ModInfoDialog : public QDialog
{
  Q_OBJECT

public:
  // what the next dialog does while it is "open"
  static inline std::function<void(ModInfoDialog&)> script;

  ModInfoDialog(OrganizerCore& core, PluginContainer&, ModInfo::Ptr mod, ModListView*,
                QWidget* parent)
      : QDialog(parent), m_mod(std::move(mod))
  {
    // its tabs keep the mod's origin: nothing may free it meanwhile
    if (core.structureHolds == 0) {
      fake::call("dialog without a hold");
    }
  }
  void selectTab(ModInfoTabIDs tab)
  {
    fake::call("tab " + QString::number(static_cast<int>(tab)));
  }
  int exec() override
  {
    fake::call("dialog " + m_mod->name());
    if (script) {
      script(*this);
    }
    return 0;
  }

signals:
  void originModified(int originId);
  void modChanged(unsigned int index);

private:
  ModInfo::Ptr m_mod;
};

class OverwriteInfoDialog : public QDialog
{
  Q_OBJECT

public:
  static inline bool throws = false;

  OverwriteInfoDialog(ModInfo::Ptr, QWidget* parent) : QDialog(parent)
  {
    if (throws) {
      throw std::runtime_error("overwrite window broke");
    }
    fake::call("overwrite window");
  }

signals:
  void createModRequested();
  void moveToModRequested();
};
