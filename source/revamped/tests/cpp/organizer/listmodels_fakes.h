// MO2 Revamped: stand-ins for what the by-priority mod list proxy, the plugin list's sort
// proxy and the conflict lists ask of the rest of the program (not shipped): the core, the
// profile, the mod list view's drop positions, the plugin list, the message toast and the mod
// info window's file questions. coverage.ps1 force-includes this into every translation unit
// of listmodels_test (moc runs on it: the sort proxy casts its source to PluginList), and the
// include guards below keep the real headers out.
#pragma once

#define ORGANIZERCORE_H
#define PROFILE_H
#define MODLISTVIEW_H
#define PLUGINLIST_H
#define MESSAGEDIALOG_H
#define MODINFODIALOG_H

#include <QMimeData>
#include <QObject>
#include <QStandardItemModel>
#include <QString>
#include <QStringList>
#include <QTreeView>

#include <limits>
#include <map>
#include <vector>

class QWidget;

class OrganizerCore
{};

class Profile
{
public:
  static constexpr int MinimumPriority = 0;
  static constexpr int MaximumPriority = std::numeric_limits<int>::max();

  // the mods by priority, as the profile keeps them
  std::map<int, unsigned int> byPriority;

  const std::map<int, unsigned int>& getAllIndexesByPriority() { return byPriority; }

  int getModPriority(unsigned int index) const
  {
    for (const auto& [priority, i] : byPriority) {
      if (i == index) {
        return priority;
      }
    }
    return -1;
  }
};

class ModListView
{
public:
  enum DropPosition
  {
    OnItem,
    AboveItem,
    BelowItem,
    OnViewport
  };
};

// the plugin list: a flat list of items with a name, a priority and a mod index each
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

    COL_LASTCOLUMN = COL_MODINDEX,
  };

  struct Plugin
  {
    QString name;
    int priority;
    QString index;
  };
  std::vector<Plugin> plugins;

  // the drops it was given: row, column and the parent's row
  QStringList drops;

  QString getName(int row) const { return plugins.at(row).name; }
  int getPriority(int row) const { return plugins.at(row).priority; }
  QString getIndexPriority(int row) const { return plugins.at(row).index; }

  bool dropMimeData(const QMimeData*, Qt::DropAction, int row, int column,
                    const QModelIndex& parent) override
  {
    drops << QString("%1 %2 %3")
                 .arg(row)
                 .arg(column)
                 .arg(parent.isValid() ? parent.row() : -1);
    return true;
  }
};

namespace models_test
{
inline QStringList messages;
}

class MessageDialog
{
public:
  static void showMessage(const QString& text, QWidget* reference, bool bringToFront)
  {
    models_test::messages
        << text + QString(" [%1 %2]").arg(reference != nullptr).arg(bringToFront);
  }
};

#include "modinfodialogfwd.h"
