#include "shared/filesorigin.h"
#include "modinfodialogfiletree.h"
#include "fluenticons.h"
#include "menuutils.h"
#include "filerenamer.h"
#include "fsmodelrelease.h"
#include "modinfodialog.h"
#include "mo2foldericonprovider.h"
#include "organizercore.h"
#include "shared/util.h"
#include "ui_modinfodialog.h"
#include <log.h>
#include <report.h>
#include <utility.h>
#include <QIcon>
#include <QScopeGuard>
#include <Windows.h>
#include <algorithm>

using namespace MOBase;
namespace shell = MOBase::shell;

// a folder takes what's inside it along, and the shell would stop at the rest
static QStringList topmostPaths(QStringList paths)
{
  paths.sort(Qt::CaseInsensitive);

  QStringList topmost;
  for (const QString& path : paths) {
    const bool inside = std::any_of(topmost.begin(), topmost.end(), [&](const QString& top) {
      return path.startsWith(top + "/", Qt::CaseInsensitive);
    });
    if (!inside) {
      topmost.append(path);
    }
  }
  return topmost;
}

namespace
{
// the file system model takes its Type column from Windows, in Windows'
// language, and its headers from Qt; these follow MO2's language and casing
class FileTreeModel : public QFileSystemModel
{
public:
  using QFileSystemModel::QFileSystemModel;

  // MO2 Revamped: the mod's own meta.ini keeps its name (it holds the Nexus ID,
  // version and notes); Delete and Hide already kept it, F2 renamed it
  bool isMetaFile(const QModelIndex& index) const
  {
    return index.isValid() && !rootPath().isEmpty() &&
           filePath(index).compare(rootPath() + QStringLiteral("/meta.ini"),
                                   Qt::CaseInsensitive) == 0;
  }

  Qt::ItemFlags flags(const QModelIndex& index) const override
  {
    Qt::ItemFlags f = QFileSystemModel::flags(index);
    if (isMetaFile(index)) {
      f &= ~Qt::ItemIsEditable;
    }
    return f;
  }

  // MO2 Revamped: Qt 6 refuses a bad name in silence and the old one comes
  // back; this says why
  bool setData(const QModelIndex& index, const QVariant& value,
               int role = Qt::EditRole) override
  {
    if (role != Qt::EditRole || index.column() != 0 || isReadOnly()) {
      return QFileSystemModel::setData(index, value, role);
    }

    const QString oldName = index.data(Qt::DisplayRole).toString();
    const QString name    = value.toString();
    if (name == oldName) {
      return true;
    }

    static const QString invalidChars = QStringLiteral("\\/:*?\"<>|");
    const auto hasInvalidChar = std::any_of(name.begin(), name.end(), [](QChar c) {
      return c.unicode() < 32 || invalidChars.contains(c);
    });

    QString reason;
    if (name.trimmed().isEmpty() || name == QStringLiteral(".") ||
        name == QStringLiteral("..")) {
      reason = QCoreApplication::translate("FileTreeTab", "The name can't be empty.");
    } else if (hasInvalidChar) {
      reason = QCoreApplication::translate(
          "FileTreeTab", "A name can't contain any of these characters: \\ / : * ? \" < > |");
    } else if (name.endsWith(QLatin1Char('.')) || name.endsWith(QLatin1Char(' '))) {
      reason = QCoreApplication::translate("FileTreeTab",
                                           "Windows doesn't allow a name ending in a dot "
                                           "or a space.");
    } else if (ModInfo::isReservedDeviceName(name)) {
      reason = QCoreApplication::translate(
                   "FileTreeTab", "Windows doesn't allow \"%1\" as a name.")
                   .arg(name);
    } else if (name.compare(oldName, Qt::CaseInsensitive) != 0 &&
               QFileInfo::exists(fileInfo(index).absolutePath() + QLatin1Char('/') +
                                 name)) {
      reason = QCoreApplication::translate(
                   "FileTreeTab", "\"%1\" already exists in this folder.")
                   .arg(name);
    }

    if (reason.isEmpty() && QFileSystemModel::setData(index, value, role)) {
      return true;
    }

    if (reason.isEmpty()) {
      reason = QCoreApplication::translate(
          "FileTreeTab", "Close programs using it and try again.");
    }
    reportError(QCoreApplication::translate("FileTreeTab",
                                            "\"%1\" couldn't be renamed to \"%2\". %3")
                    .arg(oldName, name, reason));
    return false;
  }

  QVariant headerData(int section, Qt::Orientation orientation,
                      int role = Qt::DisplayRole) const override
  {
    if (orientation == Qt::Horizontal && role == Qt::DisplayRole && section == 3) {
      return QCoreApplication::translate("FileTreeTab", "Date modified");
    }
    return QFileSystemModel::headerData(section, orientation, role);
  }

  QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const override
  {
    if (index.isValid() && index.column() == 2 && role == Qt::DisplayRole) {
      if (isDir(index)) {
        return QCoreApplication::translate("FileTreeTab", "Folder");
      }
      const QString suffix = fileInfo(index).suffix();
      return suffix.isEmpty()
                 ? QCoreApplication::translate("FileTreeTab", "File")
                 : QCoreApplication::translate("FileTreeTab", "%1 file")
                       .arg(suffix.toUpper());
    }
    return QFileSystemModel::data(index, role);
  }
};
}  // namespace

FileTreeTab::FileTreeTab(ModInfoDialogTabContext cx)
    : ModInfoDialogTab(std::move(cx)), m_fs(nullptr)
{
  m_fs = createModel();
  ui->filetree->setModel(m_fs);
  ui->filetree->setColumnWidth(0, 300);

  m_actions.newFolder = new QAction(tr("&New folder"), ui->filetree);
  m_actions.open      = new QAction(tr("&Open/Execute"), ui->filetree);
  m_actions.runHooked = new QAction(tr("Open with &VFS"), ui->filetree);
  m_actions.preview   = new QAction(tr("&Preview"), ui->filetree);
  m_actions.explore   = new QAction(tr("Show in &folder"), ui->filetree);
  m_actions.rename    = new QAction(tr("&Rename"), ui->filetree);
  m_actions.del       = new QAction(tr("&Delete…"), ui->filetree);
  m_actions.hide      = new QAction(tr("&Hide"), ui->filetree);
  m_actions.unhide    = new QAction(tr("&Un-hide"), ui->filetree);

  m_actions.newFolder->setIcon(FluentIcons::icon(":/MO/gui/mainwindow/files/folder.svg"));
  m_actions.runHooked->setIcon(
      FluentIcons::icon(":/MO/gui/mainwindow/explore-virtual-folder.svg"));
  m_actions.explore->setIcon(menuGlyph(MenuGlyphs::Folder));
  m_actions.rename->setIcon(FluentIcons::icon(":/MO/gui/contextmenu/rename.svg"));
  m_actions.del->setIcon(FluentIcons::icon(":/MO/gui/contextmenu/remove.svg"));
  m_actions.hide->setIcon(FluentIcons::icon(":/MO/gui/contextmenu/visibility-hide.svg"));
  m_actions.unhide->setIcon(FluentIcons::icon(":/MO/gui/contextmenu/visibility-show.svg"));

  connect(m_actions.newFolder, &QAction::triggered, [&] {
    onCreateDirectory();
  });
  connect(m_actions.open, &QAction::triggered, [&] {
    onOpen();
  });
  connect(m_actions.runHooked, &QAction::triggered, [&] {
    onRunHooked();
  });
  connect(m_actions.preview, &QAction::triggered, [&] {
    onPreview();
  });
  connect(m_actions.explore, &QAction::triggered, [&] {
    onExplore();
  });
  connect(m_actions.rename, &QAction::triggered, [&] {
    onRename();
  });
  connect(m_actions.del, &QAction::triggered, [&] {
    onDelete();
  });
  connect(m_actions.hide, &QAction::triggered, [&] {
    onHide();
  });
  connect(m_actions.unhide, &QAction::triggered, [&] {
    onUnhide();
  });

    ui->openInExplorer->setIcon(FluentIcons::glyph(0xE838));  // OpenFolderHorizontal
  ui->openInExplorer->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);

  connect(ui->openInExplorer, &QToolButton::clicked, [&] {
    onOpenInExplorer();
  });

  connect(ui->filetree, &QTreeView::customContextMenuRequested, [&](const QPoint& pos) {
    onContextMenu(pos);
  });

  // disable renaming on double click, open the file instead
  ui->filetree->setEditTriggers(ui->filetree->editTriggers() &
                                (~QAbstractItemView::DoubleClicked));

  connect(ui->filetree, &QTreeView::activated, [&](auto&&) {
    onActivated();
  });
}

QFileSystemModel* FileTreeTab::createModel()
{
  auto* model = new FileTreeModel(this);
  model->setIconProvider(mo2FolderIconProvider());
  model->setReadOnly(false);

  // queued: the model is still inside the rename when it says so, and the
  // dialog may have moved on to another mod by then
  connect(model, &QFileSystemModel::fileRenamed, this, [this] {
    const int id = origin() ? origin()->getID() : -1;
    QMetaObject::invokeMethod(
        this,
        [this, id] {
          emit originModified(id);
        },
        Qt::QueuedConnection);
  });

  return model;
}

void FileTreeTab::whileUnwatched(const QStringList& paths,
                                 const std::function<void()>& change)
{
  if (!FsModelRelease::haveSubfolders(paths)) {
    change();
    return;
  }
  FsModelRelease::withoutModel(ui->filetree, m_fs, change, [this] {
    QFileSystemModel* model = createModel();
    model->setRootPath(mod().absolutePath());
    return model;
  });
}

void FileTreeTab::clear()
{
  m_fs->setRootPath({});

  // always has data; even if the mod is empty, it still has a meta.ini
  setHasData(true);
}

void FileTreeTab::saveState(Settings& s)
{
  s.geometry().saveState(ui->filetree->header());
}

void FileTreeTab::restoreState(const Settings& s)
{
  if (!s.geometry().restoreState(ui->filetree->header())) {
    ui->filetree->sortByColumn(0, Qt::AscendingOrder);
  }

  // a layout saved with Qt's default width cut Windows' type names short
  // ("documento d..."); a wider one the user chose stays
  constexpr int typeColumn = 2, typeWidth = 180;
  if (ui->filetree->columnWidth(typeColumn) < typeWidth) {
    ui->filetree->setColumnWidth(typeColumn, typeWidth);
  }
}

void FileTreeTab::update()
{
  const auto rootPath = mod().absolutePath();

  m_fs->setRootPath(rootPath);
  ui->filetree->setRootIndex(m_fs->index(rootPath));
}

bool FileTreeTab::deleteRequested()
{
  if (!ui->filetree->hasFocus()) {
    return false;
  }

  onDelete();
  return true;
}

QModelIndex FileTreeTab::singleSelection() const
{
  const auto rows = ui->filetree->selectionModel()->selectedRows();
  if (rows.size() != 1) {
    return {};
  }

  return rows[0];
}

void FileTreeTab::onCreateDirectory()
{
  const auto selectedRows = ui->filetree->selectionModel()->selectedRows();
  if (selectedRows.size() > 1) {
    return;
  }

  QModelIndex selection;

  if (selectedRows.size() == 0) {
    selection = m_fs->index(m_fs->rootPath(), 0);
  } else {
    selection = selectedRows[0];
  }

  QModelIndex index = m_fs->isDir(selection) ? selection : selection.parent();
  index             = index.sibling(index.row(), 0);

  QString name = tr("New Folder");
  QString path = m_fs->filePath(index).append("/");

  QModelIndex existingIndex = m_fs->index(path + name);
  int suffix                = 1;
  while (existingIndex.isValid()) {
    name          = tr("New Folder") + QString::number(suffix++);
    existingIndex = m_fs->index(path + name);
  }

  QModelIndex newIndex = m_fs->mkdir(index, name);
  if (!newIndex.isValid()) {
    reportError(tr("Failed to create \"%1\"").arg(name));
    return;
  }

  ui->filetree->setCurrentIndex(newIndex);
  ui->filetree->edit(newIndex);
}

void FileTreeTab::onActivated()
{
  auto selection = singleSelection();
  if (!selection.isValid()) {
    return;
  }

  // Don't open explorer on directories as we just want them to be expanded instead.
  if (m_fs->isDir(selection)) {
    return;
  }

  const auto path       = m_fs->filePath(selection);
  const auto tryPreview = core().settings().interface().doubleClicksOpenPreviews();

  if (tryPreview && canPreviewFile(plugin(), false, path)) {
    onPreview();
  } else {
    onOpen();
  }
}

void FileTreeTab::onOpen()
{
  auto selection = singleSelection();
  if (!selection.isValid()) {
    return;
  }

  const auto path = m_fs->filePath(selection);
  core()
      .processRunner()
      .setFromFile(parentWidget(), QFileInfo(path))
      .setHooked(false)
      .setWaitForCompletion()
      .run();
}

void FileTreeTab::onRunHooked()
{
  auto selection = singleSelection();
  if (!selection.isValid()) {
    return;
  }

  const auto path = m_fs->filePath(selection);
  core()
      .processRunner()
      .setFromFile(parentWidget(), QFileInfo(path))
      .setHooked(true)
      .setWaitForCompletion()
      .run();
}

void FileTreeTab::onPreview()
{
  auto selection = singleSelection();
  if (!selection.isValid() || !m_fs->fileInfo(selection).isFile()) {
    return;
  }

  core().previewFile(parentWidget(), mod().name(), m_fs->filePath(selection));
}

void FileTreeTab::onExplore()
{
  auto selection = singleSelection();

  if (selection.isValid()) {
    shell::Explore(m_fs->filePath(selection));
  } else {
    shell::Explore(mod().absolutePath());
  }
}

void FileTreeTab::onRename()
{
  auto selection = singleSelection();
  if (!selection.isValid()) {
    return;
  }

  QModelIndex index = selection.sibling(selection.row(), 0);
  if (!index.isValid() || m_fs->isReadOnly()) {
    return;
  }

  ui->filetree->edit(index);
}

void FileTreeTab::onDelete()
{
  const auto rows = ui->filetree->selectionModel()->selectedRows();
  if (rows.count() == 0) {
    return;
  }

  QStringList paths;
  bool keepsMeta = false;

  for (const auto& index : rows) {
    if (isModMetaFile(index)) {
      keepsMeta = true;
    } else {
      paths.append(m_fs->filePath(index));
    }
  }

  if (paths.isEmpty()) {
    QMessageBox::information(parentWidget(), tr("Confirm"), metaFileReason());
    return;
  }

  QString message;

  if (paths.count() == 1) {
    message = tr("Move \"%1\" to the Recycle Bin?").arg(QFileInfo(paths[0]).fileName());
  } else {
    message = tr("Move the selected files to the Recycle Bin?");
  }

  if (keepsMeta) {
    message += "\n\n" + metaFileReason();
  }

  if (QMessageBox::question(parentWidget(), tr("Confirm"), message,
                            QMessageBox::Yes | QMessageBox::No,
                            QMessageBox::No) != QMessageBox::Yes) {
    return;
  }

  // what a program removed while the question was open is gone already, and the
  // shell would stop at it
  QStringList left;
  for (const QString& path : paths) {
    const QFileInfo info(path);
    if (info.exists() || info.isSymLink()) {
      left.append(path);
    }
  }

  // MO2 Revamped: shellDelete() deleted for good where there is no Recycle Bin
  // and said yes when a file in use was skipped
  const QStringList targets = topmostPaths(left);
  if (targets.isEmpty()) {
    emitOriginModified();
    return;
  }
  MOShared::ShellRemoveResult removal;
  {
    // Windows' own windows run meanwhile: nothing here can move to another mod
    parentWidget()->setEnabled(false);
    const auto enable = qScopeGuard([this] {
      parentWidget()->setEnabled(true);
      ui->filetree->setFocus();
    });
    whileUnwatched(targets, [&] {
      removal = MOShared::shellRemove(targets, true, parentWidget());
    });
  }
  if (!removal.removed()) {
    log::error("failed to delete {} (error {})", removal.remaining.join(", "),
               removal.error);
    if (!removal.aborted) {
      reportError(tr("Some of the selected files couldn't be removed. Close programs "
                     "using them and try again."));
    }
  }

  emitOriginModified();
}

void FileTreeTab::onHide()
{
  changeVisibility(false);
}

void FileTreeTab::onUnhide()
{
  changeVisibility(true);
}

void FileTreeTab::onOpenInExplorer()
{
  shell::Explore(mod().absolutePath());
}

bool FileTreeTab::isModMetaFile(const QModelIndex& index) const
{
  const QString meta = QDir::fromNativeSeparators(mod().absolutePath()) + "/meta.ini";
  return m_fs->filePath(index).compare(meta, Qt::CaseInsensitive) == 0;
}

QString FileTreeTab::metaFileReason() const
{
  return tr("meta.ini stays: it holds this mod's Nexus ID, version and notes.");
}

void FileTreeTab::changeVisibility(bool visible)
{
  const auto selection = ui->filetree->selectionModel()->selectedRows();

  bool changed = false;
  bool stop    = false;

  log::debug("{} {} filetree files", (visible ? "unhiding" : "hiding"),
             selection.size());

  QFlags<FileRenamer::RenameFlags> flags =
      (visible ? FileRenamer::UNHIDE : FileRenamer::HIDE);

  if (selection.size() > 1) {
    flags |= FileRenamer::MULTIPLE;
  }

  FileRenamer renamer(parentWidget(), flags);

  // Work from saved paths, since the watcher may have to be replaced.
  QStringList paths;
  bool hasFolder = false;
  for (const auto& index : selection) {
    if (isModMetaFile(index)) {
      log::debug("keeping {}", m_fs->filePath(index));
    } else {
      paths.append(m_fs->filePath(index));
      hasFolder = hasFolder || m_fs->isDir(index);
    }
  }

  // With both a folder and its contents selected, the old child paths
  // stop working as soon as the folder changes its name. Rename children
  // first in both directions. Keep selection order at each depth.
  if (hasFolder) {
    std::stable_sort(paths.begin(), paths.end(), [](const QString& a, const QString& b) {
      return a.count('/') > b.count('/');
    });
  }

  const auto renameOne = [&](const QString& path) {
    auto result = FileRenamer::RESULT_CANCEL;

    if (visible) {
      if (!canUnhideFile(false, path)) {
        log::debug("cannot unhide {}, skipping", path);
        return;
      }
      result = unhideFile(renamer, path);
    } else {
      if (!canHideFile(false, path)) {
        log::debug("cannot hide {}, skipping", path);
        return;
      }
      result = hideFile(renamer, path);
    }

    switch (result) {
    case FileRenamer::RESULT_OK: {
      // will trigger a refresh at the end
      changed = true;
      break;
    }

    case FileRenamer::RESULT_SKIP: {
      // nop
      break;
    }

    case FileRenamer::RESULT_CANCEL: {
      // stop right now, but make sure to refresh if needed
      stop = true;
      break;
    }
    }
  };

  whileUnwatched(paths, [&] {
    for (const QString& path : paths) {
      if (stop) {
        break;
      }
      renameOne(path);
    }
  });

  log::debug("{} filetree files done", (visible ? "unhiding" : "hiding"));

  if (changed) {
    emitOriginModified();
  }
}

void FileTreeTab::onContextMenu(const QPoint& pos)
{
  const auto selection = ui->filetree->selectionModel()->selectedRows();

  QMenu menu(ui->filetree);
  menu.setToolTipsVisible(true);

  bool enableNewFolder = false;
  bool enableRun       = false;
  bool enableOpen      = false;
  bool enablePreview   = false;
  bool enableExplore   = false;
  bool enableRename    = false;
  bool enableDelete    = false;
  bool enableHide      = false;
  bool enableUnhide    = false;

  if (selection.size() == 0) {
    // no selection, only new folder and explore
    enableNewFolder = true;
    enableExplore   = true;
  } else if (selection.size() == 1) {
    // single selection
    enableNewFolder = true;
    enableRename    = !isModMetaFile(selection[0]);
    enableDelete    = !isModMetaFile(selection[0]);

    const QString fileName = m_fs->fileName(selection[0]);

    if (m_fs->fileInfo(selection[0]).isFile()) {
      if (canRunFile(false, fileName)) {
        enableRun = true;
      } else if (canOpenFile(false, fileName)) {
        enableOpen = true;
      }
      enablePreview = canPreviewFile(plugin(), false, fileName);
    }

    enableExplore = canExploreFile(false, fileName);
    enableHide    = enableDelete && canHideFile(false, fileName);
    enableUnhide  = canUnhideFile(false, fileName);
  } else {
    // this is a multiple selection, don't show open or explore actions so users
    // don't open a thousand files
    enableDelete = true;

    // These checks use names already in the model. Stop as soon as both
    // actions apply, without losing the commands on selections of 50+ rows.
    for (const auto& index : selection) {
      const QString name = m_fs->fileName(index);
      if (!enableHide && canHideFile(false, name) && !isModMetaFile(index)) {
        enableHide = true;
      }
      if (!enableUnhide && canUnhideFile(false, name)) {
        enableUnhide = true;
      }
      if (enableHide && enableUnhide) {
        break;
      }
    }
  }

  bool enableRunHooked = false;

  if (enableRun || enableOpen) {
    if (auto* p = core().currentProfile()) {
      if (mod().canBeEnabled()) {
        const auto index = ModInfo::getIndex(mod().name());
        if (index == UINT_MAX) {
          log::error("mod '{}' not found (filetree)", mod().name());
        } else {
          enableRunHooked = p->modEnabled(index);
        }
      }
    }
  }

  if (enableRun) {
    m_actions.open->setText(tr("&Execute"));
    m_actions.open->setIcon(FluentIcons::icon(":/MO/gui/mainwindow/files/executable.svg"));
    m_actions.runHooked->setText(tr("Execute with &VFS"));
  } else if (enableOpen) {
    m_actions.open->setText(tr("&Open"));
    m_actions.open->setIcon(FluentIcons::icon(":/MO/gui/mainwindow/files/file.svg"));
    m_actions.runHooked->setText(tr("Open with &VFS"));
  }

  m_actions.preview->setEnabled(enablePreview);

  if ((enableRun || enableOpen) && enablePreview) {
    if (Settings::instance().interface().doubleClicksOpenPreviews()) {
      menu.addAction(m_actions.preview);
      menu.addAction(m_actions.open);
    } else {
      menu.addAction(m_actions.open);
      menu.addAction(m_actions.preview);
    }
  } else {
    if (enableOpen || enableRun) {
      menu.addAction(m_actions.open);
    }

    if (enablePreview) {
      menu.addAction(m_actions.preview);
    }
  }

  if (enableRunHooked) {
    menu.addAction(m_actions.runHooked);
  }

  menu.addAction(m_actions.explore);
  m_actions.explore->setEnabled(enableExplore);

  if (selection.size() == 1) {
    const QString path = m_fs->filePath(selection[0]);
    addCopyMenu(&menu, {{tr("Name"), m_fs->fileName(selection[0])},
                        {tr("Path in the mod"),
                         nativePath(QDir(mod().absolutePath()).relativeFilePath(path))},
                        {tr("Full path"), nativePath(path)}});
  }

  menu.addSeparator();

  menu.addAction(m_actions.newFolder);
  m_actions.newFolder->setEnabled(enableNewFolder);

  menu.addAction(m_actions.rename);
  m_actions.rename->setEnabled(enableRename);

  // shown but off for the mod's own meta.ini, with the reason
  const bool metaSelected = selection.size() == 1 && isModMetaFile(selection[0]);
  const QString metaReason = metaSelected ? metaFileReason() : QString();

  // only the visibility command that applies
  if (enableHide || metaSelected) {
    m_actions.hide->setEnabled(enableHide);
    m_actions.hide->setToolTip(metaReason);
    menu.addAction(m_actions.hide);
  }
  if (enableUnhide) {
    menu.addAction(m_actions.unhide);
  }

  if (enableDelete || metaSelected) {
    m_actions.del->setEnabled(enableDelete);
    m_actions.del->setToolTip(metaReason);
    menu.addSeparator();
    menu.addAction(m_actions.del);
  }

  if (enableOpen || enableRun || enablePreview) {
    // bold the first option, unbold all the others
    for (int i = 0; i < menu.actions().size(); ++i) {
      if (auto* a = menu.actions()[i]) {
        auto f = a->font();
        f.setBold(i == 0);
        a->setFont(f);
      }
    }
  }

  menu.exec(ui->filetree->viewport()->mapToGlobal(pos));
}
