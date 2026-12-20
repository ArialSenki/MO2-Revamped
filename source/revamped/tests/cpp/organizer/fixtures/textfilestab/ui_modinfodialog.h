// MO2 Revamped: the mod information window's widgets the Text Files and INI Files tabs use, for
// textfilestab_test (not shipped); in place of the header uic makes from modinfodialog.ui.
#pragma once

// as uic's header does: the tabs use the editor itself
#include "texteditor.h"

class QLineEdit;
class QListView;
class QSplitter;

namespace Ui
{
class ModInfoDialog
{
public:
  QListView* textFileList;
  QSplitter* tabTextSplitter;
  TextEditor* textFileEditor;
  QLineEdit* textFileFilter;
  QListView* iniFileList;
  QSplitter* tabIniSplitter;
  TextEditor* iniFileEditor;
  QLineEdit* iniFileFilter;
};
}  // namespace Ui
