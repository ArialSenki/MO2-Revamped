// MO2 Revamped: the mod information window's widgets the Categories, Notes and Optional Plugins
// tabs use, for modinfotabs_test (not shipped); in place of the header uic makes from
// modinfodialog.ui.
#pragma once

// as uic's header does: the tabs use the editor itself
#include "texteditor.h"

#include <QComboBox>
#include <QLineEdit>
#include <QListView>
#include <QPushButton>
#include <QSplitter>
#include <QToolButton>
#include <QTreeWidget>

namespace Ui
{
class ModInfoDialog
{
public:
  QSplitter* ESPsSplitter;
  QListView* inactiveESPList;
  QListView* activeESPList;
  QToolButton* activateESP;
  QToolButton* deactivateESP;
  QTreeWidget* categories;
  QComboBox* primaryCategories;
  QLineEdit* comments;
  QPushButton* setColorButton;
  QPushButton* resetColorButton;
  HTMLEditor* notes;
};
}  // namespace Ui
