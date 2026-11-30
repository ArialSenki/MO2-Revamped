// MO2 Revamped: the parts of the main window fluentmainwindow.cpp uses, for
// fluentmainwindow_test (not shipped); in place of the window's generated header.
#pragma once

#include <QAction>
#include <QPushButton>
#include <QToolBar>
#include <QToolButton>
#include <QHBoxLayout>
#include <QWidget>

namespace Ui
{
class MainWindow
{
public:
  QWidget* centralWidget            = nullptr;
  QWidget* layoutWidget             = nullptr;
  QHBoxLayout* horizontalLayout_6   = nullptr;
  QPushButton* listOptionsBtn       = nullptr;
  QPushButton* openFolderMenu       = nullptr;
  QToolButton* startButton          = nullptr;
  QToolBar* toolBar                 = nullptr;
  QAction* actionChange_Game        = nullptr;
  QAction* actionInstallMod         = nullptr;
  QAction* actionNexus              = nullptr;
  QAction* actionModPage            = nullptr;
  QAction* actionAdd_Profile        = nullptr;
  QAction* action_Refresh           = nullptr;
  QAction* actionModify_Executables = nullptr;
  QAction* actionTool               = nullptr;
  QAction* actionSettings           = nullptr;
  QAction* actionEndorseMO          = nullptr;
  QAction* actionNotifications      = nullptr;
  QAction* actionUpdate             = nullptr;
  QAction* actionHelp               = nullptr;
};
}  // namespace Ui
