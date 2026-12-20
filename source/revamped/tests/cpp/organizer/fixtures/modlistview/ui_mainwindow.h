// MO2 Revamped: the main window's widgets modlistview.cpp uses, for modlistview_test (not
// shipped); in place of the header uic makes from mainwindow.ui.
#pragma once

#include "lcdnumber.h"

#include <QComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QTreeView>

class PluginListView : public QTreeView
{};

namespace Ui
{
class MainWindow
{
public:
  QComboBox* groupCombo;
  LCDNumber* activeModsCounter;
  QLineEdit* modFilterEdit;
  QLabel* currentCategoryLabel;
  QPushButton* clearFiltersButton;
  QComboBox* filtersSeparators;
  PluginListView* espList;
};
}  // namespace Ui
