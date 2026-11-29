// MO2 Revamped: what pluginlistcontextmenu.cpp asks of the rest of the program, for
// pluginmenu_test (not shipped). Force-included by coverage.ps1; the include guards keep the
// real headers out.
#pragma once

#define MODINFO_H
#define ORGANIZERCORE_H
#define PLUGINLISTVIEW_H

#include <report.h>
#include <utility.h>

#include <QInputDialog>
#include <QItemSelectionModel>
#include <QMessageBox>
#include <QSharedPointer>
#include <QSortFilterProxyModel>
#include <QStandardItemModel>
#include <QWidget>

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
  QString m_path;
  bool foreign   = false;
  bool regular   = true;
  bool overwrite = false;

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
  static Ptr getByIndex(unsigned int index) { return all.at(index); }

  QString name() const { return m_name; }
  QString absolutePath() const { return m_path; }
  bool isForeign() const { return foreign; }
  bool isRegular() const { return regular; }
  bool isOverwrite() const { return overwrite; }
};

// one row per plugin, in load order
class PluginList : public QStandardItemModel
{
public:
  enum
  {
    COL_NAME     = 0,
    COL_PRIORITY = 1
  };

  struct Plugin
  {
    QString name;
    QString origin;
    bool enabled = true;
    bool locked  = false;
    bool forced  = false;
  };
  std::vector<Plugin> plugins;
  bool originThrows = false;

  void add(const Plugin& p)
  {
    plugins.push_back(p);
    appendRow({new QStandardItem(p.name),
               new QStandardItem(QString::number(plugins.size() - 1))});
  }
  QString getName(int row) const { return plugins.at(row).name; }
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
  bool isEnabled(int row) const { return plugins.at(row).enabled; }
  bool isESPLocked(int row) const { return plugins.at(row).locked; }
  bool isForceLoaded(int row) const { return plugins.at(row).forced; }
  int getPriority(int row) const { return row; }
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
  QString names(const QModelIndexList& indices) const
  {
    QStringList result;
    for (const auto& i : indices) {
      result << getName(i.row());
    }
    return result.join(",");
  }
  void setEnabled(const QModelIndexList& indices, bool on)
  {
    fake::calls << QString("enabled %1 %2").arg(names(indices)).arg(on);
  }
  void setEnabledAll(bool on) { fake::calls << QString("all %1").arg(on); }
  void sendToPriority(const QModelIndexList& indices, int priority, bool exact = false)
  {
    fake::calls << QString("priority %1 %2 %3")
                       .arg(names(indices))
                       .arg(priority)
                       .arg(exact);
  }
  void lockESPIndex(int row, bool lock)
  {
    fake::calls << QString("lock %1 %2").arg(getName(row)).arg(lock);
  }
};

class OrganizerCore
{
public:
  PluginList list;
  PluginList* pluginList() { return &list; }
};

// the view, sorted the other way round than the list
class PluginListView : public QWidget
{
public:
  QSortFilterProxyModel proxy;
  QItemSelectionModel selection{&proxy};

  explicit PluginListView(PluginList* list)
  {
    proxy.setSourceModel(list);
    proxy.sort(0, Qt::DescendingOrder);
  }
  QAbstractItemModel* model() { return &proxy; }
  QItemSelectionModel* selectionModel() { return &selection; }
  QModelIndex indexViewToModel(const QModelIndex& i) const
  {
    return proxy.mapToSource(i);
  }
  QModelIndexList indexViewToModel(const QModelIndexList& l) const
  {
    QModelIndexList result;
    for (const auto& i : l) {
      result << proxy.mapToSource(i);
    }
    return result;
  }
};
