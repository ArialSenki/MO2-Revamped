// MO2 Revamped: the main window's widgets the Data tab uses, for filetree_test (not shipped);
// in place of the header uic makes from mainwindow.ui.
#pragma once

#include <QCheckBox>
#include <QLineEdit>
#include <QPushButton>
#include <QTabWidget>
#include <QTreeView>

namespace Ui
{
class MainWindow
{
public:
  QTabWidget* tabWidget;
  QWidget* dataTab;
  QPushButton* dataTabRefresh;
  QTreeView* dataTree;
  QCheckBox* dataTabShowOnlyConflicts;
  QCheckBox* dataTabShowFromArchives;
  QLineEdit* dataTabFilter;
};
}  // namespace Ui
