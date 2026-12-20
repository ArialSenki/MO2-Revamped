// MO2 Revamped: the parts of the main window FluentDashboard moves and fills, for
// fluentdashboard_test (not shipped); in place of the window's generated header.
#pragma once

#include <QComboBox>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSpacerItem>
#include <QToolButton>
#include <QTreeView>
#include <QVBoxLayout>

namespace Ui
{
class MainWindow
{
public:
  QWidget* centralWidget;
  QWidget* startGroup;
  QComboBox* profileBox;
  QComboBox* executablesListBox;
  QToolButton* startButton;

  // the mods panel and its header row
  QWidget* layoutWidget;
  QHBoxLayout* horizontalLayout_6;
  QPushButton* moreActionsBtn;
  QLineEdit* modFilterEdit;
  QLabel* activeModsCounter;
  QComboBox* groupCombo;
  QPushButton* displayCategoriesBtn;
  ModListView* modList;

  // the Data, Downloads, Plugins and Archives tabs' rows
  QHBoxLayout* horizontalLayout_13;
  QHBoxLayout* horizontalLayout_12;
  QLineEdit* dataTabFilter;
  QPushButton* dataTabRefresh;
  QSpacerItem* horizontalSpacer_4;
  QHBoxLayout* horizontalLayout_16;
  QHBoxLayout* horizontalLayout;
  QLineEdit* downloadFilterEdit;
  QPushButton* btnRefreshDownloads;
  QSpacerItem* horizontalSpacer_7;
  QHBoxLayout* horizontalLayout_10;
  QHBoxLayout* horizontalLayout_7;
  QLineEdit* espFilterEdit;
  QLabel* activePluginsLabel;
  QFrame* activePluginsCounter;
  QSpacerItem* horizontalSpacer_3;
  QVBoxLayout* verticalLayout_9;
  QHBoxLayout* horizontalLayout_9;

  QTreeView* espList;
  QTreeView* dataTree;
  QTreeView* savegameList;
  QTreeView* downloadView;
};
}  // namespace Ui
