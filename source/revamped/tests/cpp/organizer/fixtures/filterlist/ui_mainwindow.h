// MO2 Revamped: the filter pane of the main window, for filterlist_test (not shipped); in
// place of the window's generated header.
#pragma once

#include <QComboBox>
#include <QLineEdit>
#include <QPushButton>
#include <QRadioButton>
#include <QTreeWidget>

namespace Ui
{
class MainWindow
{
public:
  QTreeWidget* filters         = nullptr;
  QPushButton* filtersClear    = nullptr;
  QPushButton* filtersEdit     = nullptr;
  QRadioButton* filtersAnd     = nullptr;
  QRadioButton* filtersOr      = nullptr;
  QComboBox* filtersSeparators = nullptr;
  QLineEdit* modFilterEdit     = nullptr;
};
}  // namespace Ui
