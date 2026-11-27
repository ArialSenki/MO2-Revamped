#ifndef MO2R_FSMODELRELEASE_H
#define MO2R_FSMODELRELEASE_H

#include <QDir>
#include <QFileSystemModel>
#include <QHeaderView>
#include <QTreeView>

#include <functional>

// MO2 Revamped: moving or deleting folders a QFileSystemModel has shown. The
// model watches every folder it has listed, and Windows refuses to move or
// delete a folder while one inside it is watched ("access denied": the Recycle
// Bin didn't take a folder with subfolders once the tree had shown them). Qt
// lifts the watches only for its own remove(), which deletes for good.
namespace FsModelRelease
{

// whether any of these is a folder with folders inside
inline bool haveSubfolders(const QStringList& paths)
{
  for (const QString& path : paths) {
    if (!QDir(path).isEmpty(QDir::Dirs | QDir::NoDotAndDotDot | QDir::Hidden |
                            QDir::System)) {
      return true;
    }
  }
  return false;
}

// runs change with the view's model deleted, and so nothing watched, then gives
// the view a new one from makeModel() (its root path set) with the same root,
// columns, sorting and open folders. model is null while change runs.
inline void withoutModel(QTreeView* view, QFileSystemModel*& model,
                         const std::function<void()>& change,
                         const std::function<QFileSystemModel*()>& makeModel)
{
  const QString root = model->filePath(view->rootIndex());

  // the open folders, each before the ones inside it
  QStringList open;
  const std::function<void(const QModelIndex&)> collect =
      [&](const QModelIndex& parent) {
        for (int row = 0; row < model->rowCount(parent); ++row) {
          const QModelIndex child = model->index(row, 0, parent);
          if (view->isExpanded(child)) {
            open.append(model->filePath(child));
            collect(child);
          }
        }
      };
  collect(view->rootIndex());

  QHeaderView* header      = view->header();
  const QByteArray columns = header->saveState();
  const int sortColumn     = header->sortIndicatorSection();
  const auto sortOrder     = header->sortIndicatorOrder();

  QItemSelectionModel* selection = view->selectionModel();
  view->setModel(nullptr);
  delete selection;
  delete model;
  model = nullptr;

  change();

  model     = makeModel();
  selection = view->selectionModel();
  view->setModel(model);
  delete selection;
  view->setRootIndex(model->index(root));
  header->restoreState(columns);
  if (view->isSortingEnabled()) {
    view->sortByColumn(sortColumn, sortOrder);
  }
  for (const QString& path : open) {
    const QModelIndex index = model->index(path);
    if (index.isValid()) {
      view->expand(index);
    }
  }
}

}  // namespace FsModelRelease

#endif  // MO2R_FSMODELRELEASE_H
