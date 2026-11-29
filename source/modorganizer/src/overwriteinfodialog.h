/*
Copyright (C) 2012 Sebastian Herbord. All rights reserved.

This file is part of Mod Organizer.

Mod Organizer is free software: you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation, either version 3 of the License, or
(at your option) any later version.

Mod Organizer is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with Mod Organizer.  If not, see <http://www.gnu.org/licenses/>.
*/

#ifndef OVERWRITEINFODIALOG_H
#define OVERWRITEINFODIALOG_H

#include "modinfo.h"
#include <QDialog>
#include <QFileSystemModel>

#include <functional>

namespace Ui
{
class OverwriteInfoDialog;
}

class OverwriteInfoDialog : public QDialog
{
  Q_OBJECT

public:
  explicit OverwriteInfoDialog(ModInfo::Ptr modInfo, QWidget* parent = 0);
  ~OverwriteInfoDialog();

  ModInfo::Ptr modInfo() const { return m_ModInfo; }

  // saves geometry
  //
  void done(int r) override;

  void setModInfo(ModInfo::Ptr modInfo);

protected:
  // restores geometry
  //
  void showEvent(QShowEvent* e) override;

signals:
  // the card's buttons for the mod list's Overwrite commands
  void createModRequested();
  void moveToModRequested();

private:
  // Fluent: one card with the title, a summary and the folder button on top,
  // the files below and the hint at the bottom, like the manager dialogs
  void buildFluentLayout();
  // "12 files, 3.4 MB" for the card's caption
  void updateSummary();
  void emptyOverwrite();

  // the files' model, and what the window does as it loads and changes
  QFileSystemModel* createModel();
  void watchModel(QFileSystemModel* model);
  // runs a removal of these paths with nothing of theirs watched by the model,
  // which would keep a folder with subfolders where it is
  void whileUnwatched(const QStringList& paths, const std::function<void()>& removal);

  void deleteFiles(const QStringList& paths);
  QStringList selectedPaths() const;

private slots:

  void delete_activated();

  void deleteTriggered();
  void renameTriggered();
  void openTriggered();
  void createDirectoryTriggered();

  void on_explorerButton_clicked();
  void on_filesView_customContextMenuRequested(const QPoint& pos);

private:
  Ui::OverwriteInfoDialog* ui;
  QFileSystemModel* m_FileSystemModel;
  // what the menu was opened on, as paths: a program writing to Overwrite (the
  // game running) can remove a file meanwhile, and its index pointed at freed
  // memory (MO2 closed)
  QStringList m_FileSelection;
  QAction* m_DeleteAction;
  QAction* m_RenameAction;
  QAction* m_OpenAction;
  QAction* m_NewFolderAction;

  ModInfo::Ptr m_ModInfo;
  class QLabel* m_summary          = nullptr;
  class QPushButton* m_createMod   = nullptr;
  class QPushButton* m_moveToMod   = nullptr;
  class QPushButton* m_empty       = nullptr;
  class QLineEdit* m_search        = nullptr;
  // after the model loads or changes: the summary, and the search's expansion
  class QTimer* m_summaryTimer = nullptr;
  class QTimer* m_expandAgain  = nullptr;
};

#endif  // OVERWRITEINFODIALOG_H
