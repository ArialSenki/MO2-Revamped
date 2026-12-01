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

#ifndef PLUGINLIST_H
#define PLUGINLIST_H

#include "loot.h"
#include "profile.h"
#include <ifiletree.h>
#include <ipluginlist.h>

namespace MOBase
{
class IPluginGame;
}

#include <QElapsedTimer>
#include <QHash>
#include <QListWidget>
#include <QReadWriteLock>
#include <QString>
#include <QTemporaryFile>
#include <QTime>
#include <QTimer>

#pragma warning(push)
#pragma warning(disable : 4100)
#ifndef Q_MOC_RUN
#include <boost/ptr_container/ptr_vector.hpp>
#include <boost/signals2.hpp>
#endif

#include <map>
#include <memory>
#include <unordered_map>
#include <vector>

class IPluginListHost;

template <class C>
class ChangeBracket
{
public:
  ChangeBracket(C* model) : m_Model(nullptr)
  {
    QVariant var       = model->property("__aboutToChange");
    bool aboutToChange = var.isValid() && var.toBool();
    if (!aboutToChange) {
      model->layoutAboutToBeChanged();
      model->setProperty("__aboutToChange", true);
      m_Model = model;
    }
  }
  ~ChangeBracket() { finish(); }

  void finish()
  {
    if (m_Model != nullptr) {
      m_Model->layoutChanged();
      m_Model->setProperty("__aboutToChange", false);
      m_Model = nullptr;
    }
  }

private:
  C* m_Model;
};

/**
 * @brief model representing the plugins (.esp/.esm) in the current virtual data folder
 **/
class PluginList : public QAbstractItemModel
{
  Q_OBJECT
  friend class ChangeBracket<PluginList>;

public:
  enum EColumn
  {
    COL_NAME,
    COL_FLAGS,
    COL_PRIORITY,
    COL_MODINDEX,

    COL_LASTCOLUMN = COL_MODINDEX
  };

  using PluginStates = MOBase::IPluginList::PluginStates;

  friend class PluginListProxy;

  using SignalRefreshed   = boost::signals2::signal<void()>;
  using SignalPluginMoved = boost::signals2::signal<void(const QString&, int, int)>;
  using SignalPluginStateChanged =
      boost::signals2::signal<void(const std::map<QString, PluginStates>&)>;

public:
  /**
   * @brief constructor
   *
   * @param parent parent object
   **/
  PluginList(IPluginListHost& host, QObject* parent);

  ~PluginList();

  /**
   * @brief does a complete refresh of the list
   *
   * @param profileName name of the current profile
   * @param baseDirectory the root directory structure representing the virtual data
   *directory
   * @param lockedOrderFile list of plugins that shouldn't change load order
   * @todo the profile is not used? If it was, we should pass the Profile-object instead
   **/
  void refresh(const QString& profileName,
               const MOShared::DirectoryEntry& baseDirectory,
               const QString& lockedOrderFile, bool refresh);

  /**
   * @brief enable a plugin based on its name
   *
   * @param name name of the plugin to enable
   * @param enable set to true to enable the esp, false to disable it
   **/
  void enableESP(const QString& name, bool enable = true);

  /**
   * @brief test if a plugin is enabled
   *
   * @param name name of the plugin to look up
   * @return true if the plugin is enabled, false otherwise
   **/
  bool isEnabled(const QString& name);

  /**
   * @brief clear all additional information we stored on plugins
   */
  void clearAdditionalInformation();

  /**
   * adds information from a loot report
   */
  void addLootReport(const QString& name, Loot::Plugin plugin);

  /**
   * @brief test if a plugin is enabled
   *
   * @param index index of the plugin to look up
   * @return true if the plugin is enabled, false otherwise
   * @throws std::out_of_range exception is thrown if index is invalid
   **/
  bool isEnabled(int index);

  /**
   * @brief save the plugin status to the specified file
   *
   * @param lockedOrderFileName path of the lockedorder.txt to write to
   * @return false when a list couldn't be written (it has been reported)
   **/
  bool saveTo(const QString& lockedOrderFileName) const;

  /**
   * @brief save the current load order
   *
   * the load order used by the game is defined by the last modification time which this
   * function sets. An exception is newer version of skyrim where the load order is
   *defined by the order of files in plugins.txt
   * @param directoryStructure the root directory structure representing the virtual
   *data directory
   * @return true on success or if there was nothing to save, false if the load order
   *can't be saved, i.e. because files are locked
   * @param locked if not null, receives the plugins that were open in another
   *program, so they couldn't be dated (the others still are)
   * @todo since this works on actual files the load order can't be configured
   *per-profile. Files of the same name in different mods can also have different load
   *orders which makes this very intransparent
   * @note also stores to disk the list of locked esps
   **/
  bool saveLoadOrder(MOShared::DirectoryEntry& directoryStructure,
                     QStringList* locked = nullptr);

  int timeElapsedSinceLastChecked() const;

  const QString& getName(int index) const { return m_ESPs.at(index).name; }
  int getPriority(int index) const { return m_ESPs.at(index).priority; }
  QString getIndexPriority(int index) const;
  bool isESPLocked(int index) const;
  // a plugin the game always loads, which keeps its place
  bool isForceLoaded(int index) const;
  void lockESPIndex(int index, bool lock);

  static QString getColumnName(int column);
  static QString getColumnToolTip(int column);

  // highlight plugins contained in the mods at the given indices
  //
  void highlightPlugins(const std::vector<unsigned int>& modIndices,
                        const MOShared::DirectoryEntry* directoryEntry);

  void refreshLoadOrder();

  // MO2 Revamped: what a rebuild tells the view and the plugins after plugin
  // states changed with the list's signals blocked: masters, indexes, the
  // rows and the refreshed callbacks
  void notifyStatesChanged();

  void disconnectSlots();

public:
  QStringList pluginNames() const;

  // model indices of the given plugins, skipping names no longer in the list
  QModelIndexList indicesForNames(const QStringList& names) const;

  PluginStates state(const QString& name) const;
  void setState(const QString& name, PluginStates state);
  int priority(const QString& name) const;
  int loadOrder(const QString& name) const;
  bool setPriority(const QString& name, int newPriority);
  QStringList masters(const QString& name) const;
  QString origin(const QString& name) const;
  void setLoadOrder(const QStringList& pluginList);

  bool hasMasterExtension(const QString& name) const;
  bool hasLightExtension(const QString& name) const;
  bool isMasterFlagged(const QString& name) const;
  bool isMediumFlagged(const QString& name) const;
  bool isLightFlagged(const QString& name) const;
  bool hasNoRecords(const QString& name) const;

  boost::signals2::connection onRefreshed(const std::function<void()>& callback);
  boost::signals2::connection
  onPluginMoved(const std::function<void(const QString&, int, int)>& func);
  boost::signals2::connection onPluginStateChanged(
      const std::function<void(const std::map<QString, PluginStates>&)>& func);

public:  // implementation of the QAbstractTableModel interface
  virtual int rowCount(const QModelIndex& parent = QModelIndex()) const;
  virtual int columnCount(const QModelIndex& parent = QModelIndex()) const;
  virtual QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const;
  virtual bool setData(const QModelIndex& index, const QVariant& value,
                       int role = Qt::EditRole);
  virtual QVariant headerData(int section, Qt::Orientation orientation,
                              int role = Qt::DisplayRole) const;
  virtual Qt::ItemFlags flags(const QModelIndex& index) const;
  virtual Qt::DropActions supportedDropActions() const { return Qt::MoveAction; }
  virtual bool dropMimeData(const QMimeData* data, Qt::DropAction action, int row,
                            int column, const QModelIndex& parent);
  virtual QModelIndex index(int row, int column,
                            const QModelIndex& parent = QModelIndex()) const;
  virtual QModelIndex parent(const QModelIndex& child) const;

public slots:

  // enable/disable all plugins
  //
  void setEnabledAll(bool enabled);

  // enable/disable plugins at the given indices.
  //
  void setEnabled(const QModelIndexList& indices, bool enabled);

  // send plugins to the given priority; with finalPriority the number is where the
  // first of them ends up (the priority dialog), otherwise a drop position
  //
  void sendToPriority(const QModelIndexList& indices, int priority,
                      bool finalPriority = false);

  // shift the priority of mods at the given indices by the given offset
  //
  void shiftPluginsPriority(const QModelIndexList& indices, int offset);

  // toggle the active state of mods at the given indices
  //
  void toggleState(const QModelIndexList& indices);

  /**
   * @brief Generate the plugin indexes because something was changed
   **/
  void generatePluginIndexes();

signals:

  /**
   * @brief emitted when the plugin list changed, i.e. the load order was modified or a
   *plugin was checked/unchecked
   * @note this is currently only used to signal that there are changes that can be
   *saved, it does not immediately cause anything to be written to disc
   **/
  void esplist_changed();

  void writePluginsList();

  // MO2 Revamped: plugins the user ticked or unticked in the list (not changes
  // made by MO2 itself or by plugins)
  void userToggledPlugins(const QStringList& names, bool enabled);

private:
  // MO2 Revamped: what a plugin file's header says, read once per version of
  // the file (its path and last write time) instead of at every rebuild
  struct PluginHeader
  {
    bool parsed = false;  // false: the file could not be read, see error
    std::string error;
    bool isMaster = false;
    bool isLight  = false;
    bool isMedium = false;
    bool isDummy  = false;
    QString author;
    QString description;
    std::set<QString, MOBase::FileNameComparator> masters;
  };

  struct CachedHeader
  {
    FILETIME time;
    // with the time: a tool that rewrites a plugin keeping its date (as MO2
    // sets dates for the load order in older games) still changes its size
    uint64_t size;
    // the NTFS change time of a loose plugin in games ordered by file dates:
    // a tool can keep a file's write time and size (Wrye Bash keeps dates),
    // never this one. 0 where it isn't read
    int64_t changed;
    bool mediumSupported;
    std::shared_ptr<const PluginHeader> header;
  };

  static PluginHeader readPluginHeader(const QString& fullPath, bool mediumSupported);

  struct ESPInfo
  {
    ESPInfo(const QString& name, bool forceLoaded, bool forceEnabled,
            bool forceDisabled, const QString& originName, const QString& fullPath,
            bool hasIni, std::set<QString> archives, bool lightSupported,
            bool mediumSupported, const PluginHeader& header);

    QString name;
    QString fullPath;
    bool enabled;
    bool forceLoaded;
    bool forceEnabled;
    bool forceDisabled;
    int priority;
    QString index;
    // MO2 Revamped: its index is past the game's limit of regular plugins
    bool overIndexLimit = false;
    int loadOrder;
    FILETIME time;
    QString originName;
    bool hasMasterExtension;
    bool hasLightExtension;
    bool isMasterFlagged;
    bool isMediumFlagged;
    bool isLightFlagged;
    bool hasNoRecords;
    bool modSelected;
    QString author;
    QString description;
    bool hasIni;
    std::set<QString, MOBase::FileNameComparator> archives;
    std::set<QString, MOBase::FileNameComparator> masters;
    mutable std::set<QString, MOBase::FileNameComparator> masterUnset;

    bool operator<(const ESPInfo& str) const { return (loadOrder < str.loadOrder); }
  };

  struct AdditionalInfo
  {
    Loot::Plugin loot;
  };

private:
  void syncLoadOrder();
  void updateIndices();
  // rebuilds the indexes by name and by priority from m_ESPs; the caller holds
  // m_RowsLock for writing
  void rebuildNameIndexes();
  // the plugin's index in m_ESPs, or -1: by its exact name first, then without
  // case
  int indexOfName(const QString& name) const;

  // MO2 Revamped: the problems check runs the plugins' checks on a worker
  // thread, and they ask this list by name (state(), masters()...) while the
  // interface thread may be rebuilding it after mods were switched: a lookup
  // in the half-built name index crashed MO2. The rows and their indexes
  // (m_ESPs, m_ESPsByName, m_ESPsByExactName, m_ESPsByPriority) only change
  // shape under this lock, taken for writing; the by-name getters take it for
  // reading when another thread calls them. The interface thread, the only
  // one that writes, reads without it. Nothing is called back or signalled
  // while it is held for writing
  mutable QReadWriteLock m_RowsLock;
  class OffThreadRead;

  // MO2 Revamped: plugins a profile names that no mod has (a list's optional
  // mods left off); logged as one line once the profile is read
  QStringList m_missingStates;
  void logMissingStates();

  void writeLockedOrder(const QString& fileName) const;

  void readLockedOrderFrom(const QString& fileName);
  // with deferIndices, the caller runs updateIndices() and notifies the view
  // once after a batch of moves
  void setPluginPriority(int row, int& newPriority, bool isForced = false,
                         bool deferIndices = false);
  void changePluginPriority(std::vector<int> rows, int newPriority);

  bool isValidRow(const QModelIndex& idx) const;

  // refreshes the load order, masters and view after plugins were
  // enabled or disabled
  void enabledStatesChanged(const QStringList& dirty, bool enabled);

  void testMasters();

  void fixPrimaryPlugins();
  void fixPriorities();
  void fixPluginRelationships();

  int findPluginByPriority(int priority);

  /**
   * @brief Notify MO2 plugins that the states of the given plugins have changed to the
   * given state.
   *
   * @param pluginNames Names of the plugin.
   * @param state New state of the plugin.
   *
   */
  void pluginStatesChanged(QStringList const& pluginNames, PluginStates state) const;

private:
  IPluginListHost& m_Host;

  std::vector<ESPInfo> m_ESPs;
  // Reuse per-mod plugin file scans between selection changes.
  std::map<unsigned int, QStringList> m_ModPluginNameCache;
  // headers by full path; an entry is used only while the file time matches
  std::unordered_map<QString, CachedHeader> m_HeaderCache;

  std::map<QString, int, MOBase::FileNameComparator> m_ESPsByName;
  // MO2 Revamped: the same, by the name exactly as the list has it: what game
  // plugins look up comes from pluginNames(), and their writers sort the whole
  // list by priority(name), tens of thousands of lookups per save
  QHash<QString, int> m_ESPsByExactName;
  std::vector<int> m_ESPsByPriority;

  std::map<QString, int, MOBase::FileNameComparator> m_LockedOrder;
  // MO2 Revamped: the locked order file couldn't be read: it isn't written over
  bool m_LockedOrderUnreadable = false;

  std::map<QString, AdditionalInfo, MOBase::FileNameComparator>
      m_AdditionalInfo;  // maps esp names to boss information

  QString m_CurrentProfile;

  SignalRefreshed m_Refreshed;
  SignalPluginMoved m_PluginMoved;
  SignalPluginStateChanged m_PluginStateChanged;


  QElapsedTimer m_LastCheck;

  // true between beginResetModel() and endResetModel() of a forced refresh
  bool m_ResettingModel = false;

  QVariant displayData(const QModelIndex& modelIndex) const;
  QVariant checkstateData(const QModelIndex& modelIndex) const;
  QVariant foregroundData(const QModelIndex& modelIndex) const;
  QVariant backgroundData(const QModelIndex& modelIndex) const;
  QVariant fontData(const QModelIndex& modelIndex) const;
  QVariant alignmentData(const QModelIndex& modelIndex) const;
  QVariant tooltipData(const QModelIndex& modelIndex) const;
  QVariant iconData(const QModelIndex& modelIndex) const;

  QString makeLootTooltip(const Loot::Plugin& loot) const;
  bool isProblematic(const ESPInfo& esp, const AdditionalInfo* info) const;
  bool hasInfo(const ESPInfo& esp, const AdditionalInfo* info) const;
};

#pragma warning(pop)

#endif  // PLUGINLIST_H
