// MO2 Revamped: the Instances window as instancesquickbridge.cpp sees it, force-included
// into quickui_test (not shipped): the real one needs the plugins, the instances and Nolvus.
// The members are the ones the bridge reads; the test makes them and counts what the
// bridge asks of the window.
#pragma once

#define MODORGANIZER_INSTANCEMANAGERDIALOG_INCLUDED

#include <QDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QModelIndex>
#include <QPoint>
#include <QPushButton>
#include <QStackedWidget>
#include <QStandardItemModel>
#include <QToolButton>
#include <QVBoxLayout>

#include <vector>

class InstancesQuickBridge;

class InstanceManagerDialog : public QDialog
{
  Q_OBJECT

public:
  struct DetailRow
  {
    QLabel* value       = nullptr;
    QToolButton* action = nullptr;
    QString title;
    char16_t glyph       = 0;
    char16_t actionGlyph = 0;
  };

  using QDialog::QDialog;

  void openSelectedInstance() { ++opened; }
  void showRowMenu(const QModelIndex& index, const QPoint& globalPos)
  {
    rowMenus.push_back({index.row(), globalPos});
  }

  int opened = 0;
  std::vector<std::pair<int, QPoint>> rowMenus;

  QStandardItemModel* m_model = nullptr;
  QLabel* m_listCount         = nullptr;
  QToolButton* m_view         = nullptr;
  QLineEdit* m_filter         = nullptr;
  QListView* m_list           = nullptr;
  QPushButton* m_new          = nullptr;
  QWidget* m_nolvusCard       = nullptr;
  QVBoxLayout* m_nolvusRows   = nullptr;
  QStackedWidget* m_detailsStack = nullptr;
  QLabel* m_emptyText            = nullptr;
  QLabel* m_name                 = nullptr;
  QLabel* m_caption              = nullptr;
  QToolButton* m_rename          = nullptr;
  DetailRow m_locationRow;
  DetailRow m_baseRow;
  DetailRow m_gameRow;
  DetailRow m_iniRow;
  DetailRow m_profilesRow;
  DetailRow m_sizeRow;
  DetailRow m_storageRow;
  DetailRow m_groupRow;
  DetailRow m_notesRow;
  QPushButton* m_duplicate = nullptr;
  QPushButton* m_shortcut  = nullptr;
  QPushButton* m_delete    = nullptr;
  QPushButton* m_switch    = nullptr;
};
