#ifndef PLUGINLISTVIEW_H
#define PLUGINLISTVIEW_H

#include "viewmarkingscrollbar.h"
#include <QDragEnterEvent>
#include <QTreeView>
#include <functional>

namespace Ui
{
class MainWindow;
}

class OrganizerCore;
class MainWindow;
class ModListViewActions;
class PluginListSortProxy;

class PluginListView : public QTreeView
{
  Q_OBJECT
public:
  explicit PluginListView(QWidget* parent = nullptr);

  void setup(OrganizerCore& core, MainWindow* mw, Ui::MainWindow* mwui);

  // the plugin-order backup commands, also offered in this list's menu
  //
  void setBackupActions(std::function<void()> create, std::function<void()> restore);

  // the column by which the plugin list is currently sorted
  //
  int sortColumn() const;

  // update the plugin counter
  //
  void updatePluginCount();

protected slots:

  void onCustomContextMenuRequested(const QPoint& pos);
  void onDoubleClicked(const QModelIndex& index);

  void onFilterChanged(const QString& filter);
  void onSortButtonClicked();

protected:
  friend class PluginListContextMenu;

  // map from/to the view indexes to the model
  //
  QModelIndex indexModelToView(const QModelIndex& index) const;
  QModelIndexList indexModelToView(const QModelIndexList& index) const;
  QModelIndex indexViewToModel(const QModelIndex& index) const;
  QModelIndexList indexViewToModel(const QModelIndexList& index) const;

  // method to react to various key events
  //
  bool moveSelection(int key);
  bool toggleSelectionState();

  // get/set the selected items on the view, this method return/take indices
  // from the mod list model, not the view, so it's safe to restore
  //
  std::pair<QModelIndex, QModelIndexList> selected() const;
  void setSelected(const QModelIndex& current, const QModelIndexList& selected);

  bool event(QEvent* event) override;

  // the search follows the shared "Use regular expressions" option, which
  // another list's search can change while this tab is hidden
  void showEvent(QShowEvent* event) override;
  void resizeEvent(QResizeEvent* event) override;

private:
  // MO2 Revamped: in a narrow list the name, which takes what's left, was cut
  // to "Sk..." by the other columns' fixed widths; those shrink to their
  // contents first (never grow)
  void fitColumnsToWidth();
  void queueFit();
  bool m_fitQueued    = false;
  bool m_titlesFitted = false;
  struct PluginListViewUi
  {
    // the plguin counter
    QLCDNumber* counter = nullptr;

    // the filter
    QLineEdit* filter = nullptr;
  };

  OrganizerCore* m_core;
  PluginListViewUi ui;

  PluginListSortProxy* m_sortProxy;
  ModListViewActions* m_modActions;
  ViewMarkingScrollBar* m_Scrollbar;

  bool m_didUpdateMasterList;
  std::function<void()> m_createBackup;
  std::function<void()> m_restoreBackup;
};

#endif  // PLUGINLISTVIEW_H
