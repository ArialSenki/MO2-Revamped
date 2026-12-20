// MO2 Revamped: the main window's widgets savestab.cpp uses, for savestab_test (not shipped);
// in place of the header uic makes from mainwindow.ui.
#pragma once

class QTabWidget;
class QTreeWidget;
class QWidget;

namespace Ui
{
class MainWindow
{
public:
  QTabWidget* tabWidget;
  QWidget* savesTab;
  QTreeWidget* savegameList;
};
}  // namespace Ui
