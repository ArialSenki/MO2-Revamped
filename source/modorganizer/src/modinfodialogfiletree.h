#ifndef MODINFODIALOGFILETREE_H
#define MODINFODIALOGFILETREE_H

#include "modinfodialogtab.h"
#include <QFileSystemModel>

#include <functional>

class FileTreeTab : public ModInfoDialogTab
{
  Q_OBJECT;

public:
  FileTreeTab(ModInfoDialogTabContext cx);

  void clear() override;
  void saveState(Settings& s);
  void restoreState(const Settings& s);
  void update() override;
  bool deleteRequested() override;

private:
  struct Actions
  {
    QAction* newFolder = nullptr;
    QAction* open      = nullptr;
    QAction* runHooked = nullptr;
    QAction* preview   = nullptr;
    QAction* explore   = nullptr;
    QAction* rename    = nullptr;
    QAction* del       = nullptr;
    QAction* hide      = nullptr;
    QAction* unhide    = nullptr;
  };

  QFileSystemModel* m_fs;
  Actions m_actions;

  void onCreateDirectory();
  void onActivated();
  void onOpen();
  void onRunHooked();
  void onPreview();
  void onExplore();
  void onRename();
  void onDelete();
  void onHide();
  void onUnhide();
  void onOpenInExplorer();
  void onContextMenu(const QPoint& pos);

  QModelIndex singleSelection() const;
  bool isModMetaFile(const QModelIndex& index) const;
  QString metaFileReason() const;
  void changeVisibility(bool visible);

  // the files' model, as the tab uses it
  QFileSystemModel* createModel();
  // runs a removal or a rename of these paths with nothing of theirs watched by
  // the model: Windows refuses to move a folder while a folder inside it is
  // watched, so one whose folders the tree had shown couldn't be deleted or hidden
  void whileUnwatched(const QStringList& paths, const std::function<void()>& change);
};

#endif  // MODINFODIALOGFILETREE_H
