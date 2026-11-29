// MO2 Revamped: the mod information window's widgets the Filetree tab uses, for
// modfiletree_test (not shipped); in place of the header uic makes from modinfodialog.ui.
#pragma once

class QToolButton;
class QTreeView;

namespace Ui
{
class ModInfoDialog
{
public:
  QTreeView* filetree;
  QToolButton* openInExplorer;
};
}  // namespace Ui
