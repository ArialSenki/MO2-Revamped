// MO2 Revamped: the parts of the main window RevampedGuide::applyWhatsThis() writes to,
// for revampedguide_test (not shipped); in place of the window's generated header.
#pragma once

#include <QAction>
#include <QWidget>

namespace Ui
{
class MainWindow
{
public:
  QAction* actionChange_Game;
  QAction* actionInstallMod;
  QAction* actionNexus;
  QAction* actionAdd_Profile;
  QAction* action_Refresh;
  QAction* actionModify_Executables;
  QAction* actionTool;
  QAction* actionSettings;
  QAction* actionEndorseMO;
  QWidget* tabWidget;
  QWidget* logDock;
};
}  // namespace Ui
