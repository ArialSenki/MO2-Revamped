// MO2 Revamped: the parts of the main window the status bar uses, for statusbar_test (not
// shipped); in place of the window's generated header.
#pragma once

#include <QAction>
#include <QWidget>

namespace Ui
{
class MainWindow
{
public:
  QWidget* centralWidget       = nullptr;
  QAction* actionNotifications = nullptr;
  QAction* actionUpdate        = nullptr;
};
}  // namespace Ui
