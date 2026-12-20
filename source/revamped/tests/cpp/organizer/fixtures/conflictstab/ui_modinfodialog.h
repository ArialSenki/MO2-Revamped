// MO2 Revamped: the mod information window's widgets the Conflicts tab uses, for
// conflictstab_test (not shipped); in place of the header uic makes from modinfodialog.ui.
#pragma once

class QCheckBox;
class QLCDNumber;
class QLineEdit;
class QRadioButton;
class QTabWidget;
class QToolButton;
class QTreeView;

namespace Ui
{
class ModInfoDialog
{
public:
  QTabWidget* tabWidget;
  QTabWidget* tabConflictsTabs;

  QTreeView* overwriteTree;
  QTreeView* overwrittenTree;
  QTreeView* noConflictTree;
  QToolButton* overwriteExpander;
  QToolButton* overwrittenExpander;
  QToolButton* noConflictExpander;
  QLineEdit* overwriteLineEdit;
  QLineEdit* overwrittenLineEdit;
  QLineEdit* noConflictLineEdit;
  QLCDNumber* overwriteCount;
  QLCDNumber* overwrittenCount;
  QLCDNumber* noConflictCount;

  QTreeView* conflictsAdvancedList;
  QLineEdit* conflictsAdvancedFilter;
  QCheckBox* conflictsAdvancedShowNoConflict;
  QRadioButton* conflictsAdvancedShowAll;
  QRadioButton* conflictsAdvancedShowNearest;
};
}  // namespace Ui
