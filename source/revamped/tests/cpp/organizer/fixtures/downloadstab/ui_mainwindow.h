// MO2 Revamped: the controls of the main window downloadstab.cpp takes, for downloadstab_test
// (not shipped)
#pragma once

// the settings, which the real form's headers bring along
#include "settings.h"

#include <QCheckBox>
#include <QLineEdit>
#include <QPushButton>

class DownloadListView;

namespace Ui
{
class MainWindow
{
public:
  QPushButton* btnRefreshDownloads = nullptr;
  ::DownloadListView* downloadView = nullptr;
  QCheckBox* showHiddenBox         = nullptr;
  QLineEdit* downloadFilterEdit    = nullptr;
};
}  // namespace Ui
