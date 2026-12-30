// MO2 Revamped: stand-ins for everything modlistcontextmenu.cpp talks to (not shipped): the mods,
// the list, its view and actions, the profile, the core and the few settings. Each command only
// notes what it was asked and on which mods. Force-included by coverage.ps1 (moc runs on it); the
// include guards below keep the real headers out.
#pragma once

#define MODINFO_H
#define MODINFOWITHCONFLICTINFO_H
#define MODLIST_H
#define MODLISTVIEW_H
#define MODLISTVIEWACTIONS_H
#define DOWNLOADMANAGER_H
#define NEXUSINTERFACE_H
#define ORGANIZERCORE_H
#define PROFILE_H
#define SETTINGS_H
#define CATEGORIES_H

#include <imodinterface.h>
#include <log.h>

#include <QAbstractItemModel>
#include <QCheckBox>
#include <QColor>
#include <QDir>
#include <QRadioButton>
#include <QSharedPointer>
#include <QStringList>
#include <QTreeView>
#include <QUrl>
#include <QWidgetAction>

#include <map>
#include <set>
#include <stdexcept>
#include <vector>

using MOBase::EndorsedState;
using MOBase::TrackedState;

namespace fake
{
inline QStringList calls;
inline void note(const QString& what)
{
  calls << what;
}
}  // namespace fake

class ModInfo
{
public:
  using Ptr = QSharedPointer<ModInfo>;
  enum EFlag
  {
    FLAG_INVALID,
    FLAG_ALTERNATE_GAME,
    FLAG_HIDDEN_FILES
  };
  enum class EConflictFlag
  {
    FLAG_CONFLICT_MIXED,
    FLAG_CONFLICT_OVERWRITE,
    FLAG_CONFLICT_OVERWRITTEN,
    FLAG_CONFLICT_REDUNDANT
  };

  QString m_name;
  QString m_path;
  QString m_installationFile;
  QString m_repository;
  QString m_url;
  bool m_separator = false;
  bool m_backup    = false;
  bool m_foreign   = false;
  bool m_overwrite = false;
  int m_nexusId    = 0;
  int m_nexusCategory = 0;
  int m_primary       = -1;
  std::set<int> m_categories;
  std::vector<EFlag> m_flags;
  std::vector<EConflictFlag> m_conflicts;
  QColor m_color;
  bool m_updateIgnored   = false;
  bool m_updateAvailable = false;
  bool m_downgrade       = false;
  EndorsedState m_endorsed = EndorsedState::ENDORSED_UNKNOWN;
  TrackedState m_tracked   = TrackedState::TRACKED_UNKNOWN;

  virtual ~ModInfo() = default;

  QString name() const { return m_name; }
  QString absolutePath() const { return m_path; }
  QString installationFile() const { return m_installationFile; }
  std::set<std::pair<int, int>> ids;
  auto installedFiles() const { return ids; }
  QUrl parseCustomURL() const { return QUrl(m_url); }
  QString gameName() const { return "skyrimse"; }
  QString repository() const { return m_repository; }
  bool isSeparator() const { return m_separator; }
  bool isBackup() const { return m_backup; }
  bool isForeign() const { return m_foreign; }
  bool isOverwrite() const { return m_overwrite; }
  bool alwaysEnabled() const { return m_foreign || m_overwrite; }
  bool canBeEnabled() const { return !m_separator && !m_backup; }
  int nexusId() const { return m_nexusId; }
  bool updatePageOutsideNexus() const { return nexusId() <= 0 && parseCustomURL().isValid(); }
  int getNexusCategory() const { return m_nexusCategory; }
  std::vector<EFlag> getFlags() const { return m_flags; }
  std::vector<EConflictFlag> getConflictFlags() const { return m_conflicts; }
  QColor color() const { return m_color; }
  bool updateIgnored() const { return m_updateIgnored; }
  bool updateAvailable() const { return m_updateAvailable; }
  bool downgradeAvailable() const { return m_downgrade; }
  EndorsedState endorsedState() const { return m_endorsed; }
  TrackedState trackedState() const { return m_tracked; }

  const std::set<int>& getCategories() const { return m_categories; }
  int primaryCategory() const { return m_primary; }
  bool categorySet(int id) const { return m_categories.count(id) > 0; }
  // as the real one: unticking the primary moves it to another
  void setCategory(int id, bool on)
  {
    if (on) {
      m_categories.insert(id);
      if (m_primary < 0) {
        m_primary = id;
      }
    } else {
      m_categories.erase(id);
      if (m_primary == id) {
        m_primary = m_categories.empty() ? -1 : *m_categories.begin();
      }
    }
  }
  void setPrimaryCategory(int id) { m_primary = id; }

  static inline std::vector<Ptr> all;
  static unsigned int getNumMods() { return static_cast<unsigned int>(all.size()); }
  static Ptr getByIndex(unsigned int index) { return all.at(index); }
  static unsigned int getIndex(const QString& name)
  {
    for (unsigned int i = 0; i < all.size(); ++i) {
      if (all[i]->name() == name) {
        return i;
      }
    }
    return UINT_MAX;
  }
};

class ModInfoWithConflictInfo : public ModInfo
{
public:
  bool m_hiddenOnDisk = false;
  bool hasHiddenFilesOnDisk() const { return m_hiddenOnDisk; }
};

// ---- the categories: "Armor" with "Boots" inside, then "Weapons & more"

class CategoryFactory
{
public:
  struct Category
  {
    QString name;
    int id;
    int parent;
  };
  // the first is the list's "None"
  std::vector<Category> list{
      {"None", 0, 0}, {"Armor", 10, 0}, {"Boots", 11, 10}, {"Weapons & more", 20, 0}};

  unsigned int numCategories() const { return static_cast<unsigned int>(list.size()); }
  int getParentID(unsigned int i) const { return list.at(i).parent; }
  bool categoryExists(int id) const
  {
    for (const auto& c : list) {
      if (c.id == id) {
        return true;
      }
    }
    return false;
  }
  int getCategoryID(unsigned int i) const { return list.at(i).id; }
  // categories whose name can't be had
  std::set<unsigned int> unnamed;
  QString getCategoryName(unsigned int i) const
  {
    if (unnamed.count(i) > 0) {
      throw std::out_of_range("no name");
    }
    return list.at(i).name;
  }
  bool hasChildren(unsigned int i) const
  {
    for (const auto& c : list) {
      if (c.id != 0 && c.parent == list.at(i).id) {
        return true;
      }
    }
    return false;
  }
  int getCategoryIndex(int id) const
  {
    for (int i = 0; i < static_cast<int>(list.size()); ++i) {
      if (list[i].id == id) {
        return i;
      }
    }
    throw std::out_of_range("unknown category");
  }
};

// ---- the profile

class Profile
{
public:
  std::set<unsigned int> enabled;
  // priority -> mod
  std::map<int, unsigned int> priorities;

  bool modEnabled(unsigned int index) const { return enabled.count(index) > 0; }
  const std::map<int, unsigned int>& getAllIndexesByPriority() const { return priorities; }
  int getModPriority(unsigned int index) const
  {
    for (const auto& [priority, i] : priorities) {
      if (i == index) {
        return priority;
      }
    }
    return -1;
  }
};

// ---- the list: one row per mod, row == mod number

class ModList : public QAbstractItemModel
{
  Q_OBJECT

public:
  enum
  {
    IndexRole    = Qt::UserRole + 1,
    COL_NAME     = 0,
    COL_PRIORITY = 1
  };

  QModelIndex index(int row, int column, const QModelIndex& parent = {}) const override
  {
    return !parent.isValid() && row >= 0 && row < rowCount() ? createIndex(row, column)
                                                            : QModelIndex();
  }
  QModelIndex parent(const QModelIndex&) const override { return {}; }
  // rows that can be expanded, and rows that are no mod (a group's heading)
  std::set<int> parents, headings;
  bool hasChildren(const QModelIndex& i = {}) const override
  {
    return !i.isValid() || parents.count(i.row()) > 0;
  }
  int rowCount(const QModelIndex& parent = {}) const override
  {
    return parent.isValid() ? 0 : static_cast<int>(ModInfo::getNumMods());
  }
  int columnCount(const QModelIndex& = {}) const override { return 2; }
  QVariant data(const QModelIndex& i, int role = Qt::DisplayRole) const override
  {
    if (!i.isValid()) {
      return {};
    }
    if (role == IndexRole) {
      return headings.count(i.row()) > 0 ? QVariant() : QVariant(i.row());
    }
    if (role == Qt::DisplayRole) {
      return ModInfo::getByIndex(i.row())->name();
    }
    return {};
  }

  static QString names(const QModelIndexList& indices)
  {
    QStringList result;
    for (const auto& i : indices) {
      result << (i.data(IndexRole).isValid()
                     ? ModInfo::getByIndex(i.data(IndexRole).toInt())->name()
                     : QString("?"));
    }
    result.sort();
    return result.join(',');
  }
  void setActive(const QModelIndexList& indices, bool on)
  {
    fake::note(QString("active %1 %2").arg(on).arg(names(indices)));
  }
  void setActive(const QStringList& mods, bool on)
  {
    fake::note(QString("activeNames %1 %2").arg(on).arg(mods.join(',')));
  }
  void notifyChange(int row) { fake::note(QString("notify %1").arg(row)); }
};

// ---- the view's commands

class ModListViewActions
{
public:
  static QString one(const QModelIndex& i) { return ModList::names({i}); }
  static QString many(const QModelIndexList& i) { return ModList::names(i); }

#define FAKE_MANY(name) \
  void name(const QModelIndexList& i) const { fake::note(#name " " + many(i)); }
#define FAKE_ONE(name) \
  void name(const QModelIndex& i) const { fake::note(#name " " + one(i)); }
#define FAKE_FLAG(name)                                            \
  void name(const QModelIndexList& i, bool on) const               \
  {                                                                \
    fake::note(QString(#name " %1 ").arg(on) + many(i));           \
  }
#define FAKE_NONE(name) \
  void name() const { fake::note(#name); }

  FAKE_MANY(sendModsToTop)
  FAKE_MANY(sendModsToBottom)
  FAKE_MANY(sendModsToPriority)
  FAKE_MANY(sendModsToSeparator)
  FAKE_MANY(sendModsToFirstConflict)
  FAKE_MANY(sendModsToLastConflict)
  FAKE_MANY(visitOnNexus)
  FAKE_MANY(visitWebPage)
  FAKE_MANY(resetColor)
  FAKE_MANY(openExplorer)
  FAKE_MANY(removeMods)
  FAKE_MANY(ignoreMissingData)
  FAKE_MANY(markConverted)
  FAKE_MANY(restoreHiddenFiles)
  FAKE_MANY(checkModsForUpdates)
  FAKE_MANY(willNotEndorsed)
  FAKE_MANY(remapCategory)
  FAKE_FLAG(setIgnoreUpdate)
  FAKE_FLAG(setEndorsed)
  FAKE_FLAG(setTracked)
  FAKE_ONE(renameMod)
  FAKE_ONE(reinstallMod)
  FAKE_ONE(createBackup)
  FAKE_ONE(restoreBackup)
  FAKE_ONE(changeVersioningScheme)
  FAKE_NONE(createModFromOverwrite)
  FAKE_NONE(moveOverwriteContentToExistingMod)
  FAKE_NONE(clearOverwrite)
  FAKE_NONE(assignCategories)
  FAKE_NONE(exportModListCSV)
#undef FAKE_MANY
#undef FAKE_ONE
#undef FAKE_FLAG
#undef FAKE_NONE

  void installMod(const QString& = {}, const QModelIndex& i = {}) const
  {
    fake::note("installMod " + (i.isValid() ? one(i) : QString()));
  }
  void createEmptyMod(const QModelIndex& i = {}) const
  {
    fake::note("createEmptyMod " + (i.isValid() ? one(i) : QString()));
  }
  void createSeparator(const QModelIndex& i = {}) const
  {
    fake::note("createSeparator " + (i.isValid() ? one(i) : QString()));
  }
  void reviewLegacyMods() const { fake::note("reviewLegacyMods"); }
  void checkModsForUpdates() const { fake::note("checkAll"); }
  void setAllMatchingModsEnabled(bool on) const
  {
    fake::note(QString("allMatching %1").arg(on));
  }
  void displayModInformation(unsigned int index) const
  {
    fake::note(QString("information %1").arg(index));
  }
  void displayModInformation(ModInfo::Ptr mod, unsigned int index) const
  {
    fake::note(QString("information %1 %2").arg(mod->name()).arg(index));
  }
  void setColor(const QModelIndexList& i, const QModelIndex& ref) const
  {
    fake::note("setColor " + many(i) + " " + one(ref));
  }
  void setCategories(const QModelIndexList& selected, const QModelIndex& ref,
                     const std::vector<std::pair<int, bool>>& categories) const
  {
    fake::note(QString("setCategories %1 %2 %3")
                   .arg(many(selected), one(ref))
                   .arg(categories.size()));
    for (const auto& index : selected) {
      fake::note(QString("notify %1").arg(index.data(ModList::IndexRole).toInt()));
    }
  }
  void setPrimaryCategory(const QModelIndexList& selected, int category) const
  {
    fake::note(QString("setPrimary %1 %2").arg(many(selected)).arg(category));
    for (const auto& i : selected) {
      auto mod = ModInfo::getByIndex(i.data(ModList::IndexRole).toInt());
      mod->setCategory(category, true);
      mod->setPrimaryCategory(category);
    }
  }
};

class ModListView : public QTreeView
{
  Q_OBJECT

public:
  ModListViewActions m_actions;
  int m_sortColumn           = ModList::COL_PRIORITY;
  Qt::SortOrder m_sortOrder  = Qt::AscendingOrder;
  bool m_collapsible         = false;
  bool m_filtered            = false;

  ModListViewActions& actions() { return m_actions; }
  int sortColumn() const { return m_sortColumn; }
  Qt::SortOrder sortOrder() const { return m_sortOrder; }
  bool hasCollapsibleSeparators() const { return m_collapsible; }
  bool isFilterActive() const { return m_filtered; }
  QModelIndex indexViewToModel(const QModelIndex& i) const { return i; }
  QModelIndexList indexViewToModel(const QModelIndexList& i) const { return i; }
  QModelIndex indexModelToView(const QModelIndex& i) const { return i; }
};

class DownloadManager
{
public:
  enum State { STATE_READY, STATE_INSTALLED, STATE_UNINSTALLED, STATE_PAUSED };
  struct Entry {
    QString path, gameName;
    int modID, fileID;
    State state = STATE_READY;
  };
  std::vector<Entry> files;
  int numTotalDownloads() const { return int(files.size()); }
  auto getState(int i) const { return files.at(i).state; }
  const Entry* getFileInfo(int i) const { return &files.at(i); }
  QString getFilePath(int i) const { return files.at(i).path; }
  QString folder;
  QString getOutputDirectory() const { return folder; }
};

class OrganizerCore : public QObject
{
public:
  Profile* profile = nullptr;
  ModList list;
  DownloadManager downloads;
  void refresh() { fake::note("refresh"); }
  void syncOverwrite() { fake::note("syncOverwrite"); }
  Profile* currentProfile() const { return profile; }
  ModList* modList() { return &list; }
  DownloadManager* downloadManager() { return &downloads; }
};

class NexusSettings
{
public:
  bool endorsement = true;
  bool tracking    = true;
  bool mappings    = true;
  bool categoryMappings() const { return mappings; }
  bool endorsementIntegration() const { return endorsement; }
  bool trackedIntegration() const { return tracking; }
};

class Settings
{
public:
  NexusSettings m_nexus;
  NexusSettings& nexus() { return m_nexus; }
  static Settings& instance()
  {
    static Settings settings;
    return settings;
  }
};

class NexusInterface
{
public:
  static NexusInterface& instance()
  {
    static NexusInterface nexus;
    return nexus;
  }
  QString getModURL(int mod, const QString& game) const
  {
    return QString("https://nexus.invalid/%1/%2").arg(game).arg(mod);
  }
};
