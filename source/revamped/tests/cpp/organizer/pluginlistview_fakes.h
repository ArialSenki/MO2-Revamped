// MO2 Revamped: the plugin list, its filter and menu, the mod list and the core as the plugin
// list view (pluginlistview.cpp) sees them, for pluginlistview_test (not shipped). Each command
// only notes what it was asked. Force-included by coverage.ps1; the include guards keep the
// program's headers out.
#pragma once

#define MODINFO_H
#define ORGANIZERCORE_H
#define PLUGINLIST_H
#define PLUGINLISTSORTPROXY_H
#define PLUGINLISTCONTEXTMENU_H
#define MODLISTVIEW_H
#define MODLISTVIEWACTIONS_H
#define MAINWINDOW_H
#define GENERICICONDELEGATE_H

#include <utility.h>

#include <QMenu>
#include <QSharedPointer>
#include <QSortFilterProxyModel>
#include <QStandardItemModel>
#include <QStringList>
#include <QStyledItemDelegate>
#include <QTreeView>

#include <climits>
#include <stdexcept>
#include <vector>

namespace fake
{
inline QStringList calls;
}

class ModInfo
{
public:
  using Ptr = QSharedPointer<ModInfo>;
  QString m_name;
  bool regular = true, overwrite = false;
  static inline std::vector<Ptr> all;
  static unsigned int getIndex(const QString& name)
  {
    for (unsigned int i = 0; i < all.size(); ++i) {
      if (all[i]->m_name == name) {
        return i;
      }
    }
    return UINT_MAX;
  }
  static Ptr getByIndex(unsigned int i) { return all.at(i); }
  bool isRegular() const { return regular; }
  bool isOverwrite() const { return overwrite; }
};

// name, flags, priority, mod index
class PluginList : public QStandardItemModel
{
  Q_OBJECT
public:
  enum EColumn
  {
    COL_NAME,
    COL_FLAGS,
    COL_PRIORITY,
    COL_MODINDEX,
    COL_LASTCOLUMN = COL_MODINDEX
  };
  struct Plugin
  {
    QString name, origin;
    bool enabled = true;
    QString kind;  // "medium", "lightext", "lightflag", "masterext", "masterflag"
  };
  std::vector<Plugin> plugins;
  int checkedAgo    = 100000;
  bool originThrows = false;

  void fill(const std::vector<Plugin>& list)
  {
    plugins = list;
    clear();
    setColumnCount(4);
    for (int i = 0; i < int(plugins.size()); ++i) {
      auto* priority = new QStandardItem;
      priority->setData(i, Qt::DisplayRole);
      auto* index = new QStandardItem;
      index->setData(i, Qt::DisplayRole);
      appendRow({new QStandardItem(plugins[i].name), new QStandardItem, priority, index});
    }
  }
  // as a forced refresh does it
  void reset()
  {
    beginResetModel();
    endResetModel();
  }
  QString getName(int row) const { return plugins.at(row).name; }
  bool isEnabled(int row) const { return plugins.at(row).enabled; }
  QString kind(const QString& name) const
  {
    for (const auto& p : plugins) {
      if (p.name == name) {
        return p.kind;
      }
    }
    return {};
  }
  bool isMediumFlagged(const QString& n) const { return kind(n) == "medium"; }
  bool hasLightExtension(const QString& n) const { return kind(n) == "lightext"; }
  bool isLightFlagged(const QString& n) const { return kind(n) == "lightflag"; }
  bool hasMasterExtension(const QString& n) const { return kind(n) == "masterext"; }
  bool isMasterFlagged(const QString& n) const { return kind(n) == "masterflag"; }
  int timeElapsedSinceLastChecked() const { return checkedAgo; }
  QString origin(const QString& name) const
  {
    if (originThrows) {
      throw std::runtime_error("no origin");
    }
    for (const auto& p : plugins) {
      if (p.name == name) {
        return p.origin;
      }
    }
    return {};
  }
  QModelIndexList indicesForNames(const QStringList& names) const
  {
    QModelIndexList result;
    for (const QString& name : names) {
      for (int row = 0; row < rowCount(); ++row) {
        if (plugins[row].name == name) {
          result << index(row, 0);
        }
      }
    }
    return result;
  }
  QString names(const QModelIndexList& l) const
  {
    QStringList result;
    for (const auto& i : l) {
      result << getName(i.row());
    }
    result.sort();
    return result.join(",");
  }
  void shiftPluginsPriority(const QModelIndexList& l, int offset)
  {
    fake::calls << QString("shift %1 %2").arg(names(l)).arg(offset);
  }
  void toggleState(const QModelIndexList& l) { fake::calls << "toggle " + names(l); }

signals:
  void writePluginsList();
  void esplist_changed();
};

class PluginListSortProxy : public QSortFilterProxyModel
{
  Q_OBJECT
public:
  QString text;
  explicit PluginListSortProxy(const void*) {}  // the core
  bool filterMatchesPlugin(const QString& plugin) const
  {
    return plugin.contains(text, Qt::CaseInsensitive);
  }
public slots:
  void updateFilter(const QString& filter)
  {
    if (filter != text) {
      text = filter;
      invalidateFilter();
    }
  }

protected:
  bool filterAcceptsRow(int row, const QModelIndex& parent) const override
  {
    return filterMatchesPlugin(sourceModel()->index(row, 0, parent).data().toString());
  }
};

class ModList : public QStandardItemModel
{
public:
  ModList() : QStandardItemModel(8, 1) {}
};

class ModListViewActions
{
public:
  void displayModInformation(unsigned int i)
  {
    fake::calls << QString("information %1").arg(i);
  }
  void openExplorer(const QModelIndexList& l)
  {
    fake::calls << QString("explore %1").arg(l.value(0).row());
  }
};

class ModListView : public QWidget
{
public:
  static constexpr int SelectedLighter = 120;
  static constexpr int HoverLighter    = 110;
  ModListViewActions m_actions;
  QString highlighted;
  ModListViewActions& actions() { return m_actions; }
  void setHighlightedMods(const std::vector<unsigned int>& plugins)
  {
    QStringList s;
    for (auto i : plugins) {
      s << QString::number(i);
    }
    s.sort();
    highlighted = s.join(",");
  }
};

class NetworkSettings
{
public:
  bool offline = false;
  bool offlineMode() const { return offline; }
};

class Settings
{
public:
  NetworkSettings m_network;
  NetworkSettings& network() { return m_network; }
};

class OrganizerCore
{
public:
  PluginList m_plugins;
  ModList m_mods;
  Settings m_settings;
  PluginList* pluginList() { return &m_plugins; }
  ModList* modList() { return &m_mods; }
  Settings& settings() { return m_settings; }
  void savePluginList() { fake::calls << "save"; }
  void refreshESPList(bool force) { fake::calls << QString("refresh %1").arg(force); }
};

class PluginListView;

class PluginListContextMenu : public QMenu
{
  Q_OBJECT
public:
  static inline bool s_throws        = false;
  static inline bool s_throwsUnknown = false;
  static inline PluginListContextMenu* s_last = nullptr;
  PluginListContextMenu(const QModelIndex& index, OrganizerCore& core, PluginListView*)
  {
    if (s_throws) {
      throw std::runtime_error("menu failed");
    }
    if (s_throwsUnknown) {
      throw 1;
    }
    s_last = this;
    addAction("Information", this, [this, row = index.row()] {
      emit openModInformation(unsigned(row));
    });
    fake::calls << "menu " + (index.isValid() ? core.m_plugins.getName(index.row())
                                              : QString("none"));
  }
signals:
  void openModInformation(unsigned int modIndex);
};

class GenericIconDelegate : public QStyledItemDelegate
{
public:
  using QStyledItemDelegate::QStyledItemDelegate;
};
