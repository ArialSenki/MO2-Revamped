// MO2 Revamped: the main window's widgets the plugin list view uses, for pluginlistview_test
// (not shipped); in place of the header uic makes from mainwindow.ui.
#pragma once

#include <QLCDNumber>
#include <QLineEdit>
#include <QPushButton>

class ModListView;

namespace Ui
{
class MainWindow
{
public:
  QLCDNumber* activePluginsCounter;
  QLineEdit* espFilterEdit;
  ModListView* modList;
  QPushButton* sortButton;
};
}  // namespace Ui
