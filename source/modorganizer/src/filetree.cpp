#include "filetree.h"
#include "fluenticons.h"
#include "menuutils.h"
#include <functional>
#include "envshell.h"
#include "filetreeitem.h"
#include "filetreemodel.h"
#include "organizercore.h"
#include "startupdiagnostics.h"
#include "shared/directoryentry.h"
#include "shared/fileentry.h"
#include "shared/filesorigin.h"
#include <iplugingame.h>
#include <log.h>
#include <QIcon>
#include <QInputDialog>
#include <QMessageBox>
#include <widgetutility.h>

using namespace MOShared;
using namespace MOBase;

bool canPreviewFile(const PluginContainer& pc, const FileEntry& file)
{
  return canPreviewFile(pc, file.isFromArchive(),
                        QString::fromStdWString(file.getName()));
}

bool canRunFile(const FileEntry& file)
{
  return canRunFile(file.isFromArchive(), QString::fromStdWString(file.getName()));
}

bool canOpenFile(const FileEntry& file)
{
  return canOpenFile(file.isFromArchive(), QString::fromStdWString(file.getName()));
}

bool isHidden(const FileEntry& file)
{
  return (QString::fromStdWString(file.getName())
              .endsWith(ModInfo::s_HiddenExt, Qt::CaseInsensitive));
}

bool canExploreFile(const FileEntry& file);
bool canHideFile(const FileEntry& file);
bool canUnhideFile(const FileEntry& file);

class MenuItem
{
public:
  MenuItem(QString s = {}) : m_action(new QAction(std::move(s))) {}

  MenuItem& caption(const QString& s)
  {
    m_action->setText(s);
    return *this;
  }

  MenuItem& icon(const QString& path)
  {
    m_action->setIcon(FluentIcons::icon(path));
    return *this;
  }

  MenuItem& icon(const QIcon& icon)
  {
    m_action->setIcon(icon);
    return *this;
  }

  template <class F>
  MenuItem& callback(F&& f)
  {
    QObject::connect(m_action, &QAction::triggered, std::forward<F>(f));
    return *this;
  }

  MenuItem& hint(const QString& s)
  {
    m_tooltip = s;
    return *this;
  }

  MenuItem& disabledHint(const QString& s)
  {
    m_disabledHint = s;
    return *this;
  }

  MenuItem& enabled(bool b)
  {
    m_action->setEnabled(b);
    return *this;
  }

  void addTo(QMenu& menu)
  {
    QString s;

    setTips();

    m_action->setParent(&menu);
    menu.addAction(m_action);
  }

private:
  QAction* m_action;
  QString m_tooltip;
  QString m_disabledHint;

  void setTips()
  {
    if (m_action->isEnabled() || m_disabledHint.isEmpty()) {
      m_action->setStatusTip(m_tooltip);
      return;
    }

    QString s = m_tooltip.trimmed();

    if (!s.isEmpty()) {
      if (!s.endsWith(".")) {
        s += ".";
      }

      s += "\n";
    }

    s += QObject::tr("Disabled because: %1").arg(m_disabledHint.trimmed());

    if (!s.endsWith(".")) {
      s += ".";
    }

    m_action->setStatusTip(s);
    m_action->setToolTip(s);
  }
};

FileTree::FileTree(OrganizerCore& core, PluginContainer& pc, QTreeView* tree)
    : m_core(core), m_plugins(pc), m_tree(tree), m_model(new FileTreeModel(core))
{
  setStartupDiagnosticPhase("file_tree.sort_by_column");
  m_tree->sortByColumn(0, Qt::AscendingOrder);
  setStartupDiagnosticPhase("file_tree.set_model");
  m_tree->setModel(m_model);
  setStartupDiagnosticPhase("file_tree.resize_header");
  m_tree->header()->resizeSection(0, 200);

  setStartupDiagnosticPhase("file_tree.set_customizable_columns");
  MOBase::setCustomizableColumns(m_tree);

  connect(m_tree, &QTreeView::customContextMenuRequested, [&](auto pos) {
    onContextMenu(pos);
  });

  connect(m_tree, &QTreeView::expanded, [&](auto&& index) {
    onExpandedChanged(index, true);
  });

  connect(m_tree, &QTreeView::collapsed, [&](auto&& index) {
    onExpandedChanged(index, false);
  });

  connect(m_tree, &QTreeView::activated, [&](auto&& index) {
    onItemActivated(index);
  });
}

FileTreeModel* FileTree::model()
{
  return m_model;
}

void FileTree::refresh()
{
  m_model->refresh();
}

void FileTree::clear()
{
  m_model->clear();
}

bool FileTree::fullyLoaded() const
{
  return m_model->fullyLoaded();
}

void FileTree::ensureFullyLoaded()
{
  m_model->ensureFullyLoaded();
}

FileTreeItem* FileTree::singleSelection()
{
  const auto sel = m_tree->selectionModel()->selectedRows();
  if (sel.size() == 1) {
    return m_model->itemFromIndex(proxiedIndex(sel[0]));
  }

  return nullptr;
}

void FileTree::open(FileTreeItem* item)
{
  if (!item) {
    item = singleSelection();

    if (!item) {
      return;
    }
  }

  if (item->isFromArchive() || item->isDirectory()) {
    return;
  }

  const QString path = item->realPath();
  const QFileInfo targetInfo(path);

  m_core.processRunner()
      .setFromFile(m_tree->window(), targetInfo)
      .setHooked(false)
      .setWaitForCompletion(ProcessRunner::TriggerRefresh)
      .run();
}

void FileTree::openHooked(FileTreeItem* item)
{
  if (!item) {
    item = singleSelection();

    if (!item) {
      return;
    }
  }

  if (item->isFromArchive() || item->isDirectory()) {
    return;
  }

  const QString path = item->realPath();
  const QFileInfo targetInfo(path);

  m_core.processRunner()
      .setFromFile(m_tree->window(), targetInfo)
      .setHooked(true)
      .setWaitForCompletion(ProcessRunner::TriggerRefresh)
      .run();
}

void FileTree::preview(FileTreeItem* item)
{
  if (!item) {
    item = singleSelection();

    if (!item) {
      return;
    }
  }

  const QString path = item->dataRelativeFilePath();
  m_core.previewFileWithAlternatives(m_tree->window(), path);
}

void FileTree::activate(FileTreeItem* item)
{
  if (item->isDirectory()) {
    // activating a directory should just toggle expansion
    return;
  }

  const auto tryPreview = m_core.settings().interface().doubleClicksOpenPreviews();

  if (tryPreview) {
    const QFileInfo fi(item->realPath());
    if (m_plugins.previewGenerator().previewSupported(fi.suffix().toLower(),
                                                      item->isFromArchive())) {
      preview(item);
      return;
    }
  }

  if (!item->isFromArchive() && !item->isDirectory() &&
      spawn::getFileExecutionType(QFileInfo(item->realPath())) ==
          spawn::FileExecutionTypes::Executable) {
    // a refresh while the question is open can delete the item: keep its path
    const QFileInfo target(item->realPath());
    if (QMessageBox::question(m_tree->window(), tr("Start without your mods?"),
                              tr("\"%1\" would start without your mods, and a game would "
                                 "not use this profile's saves. To start it with them, use "
                                 "Run.\n\nStart it anyway?")
                                  .arg(item->filename()),
                              QMessageBox::Yes | QMessageBox::No,
                              QMessageBox::No) != QMessageBox::Yes) {
      return;
    }

    m_core.processRunner()
        .setFromFile(m_tree->window(), target)
        .setHooked(false)
        .setWaitForCompletion(ProcessRunner::TriggerRefresh)
        .run();
    return;
  }

  open(item);
}

void FileTree::addAsExecutable(FileTreeItem* item)
{
  if (!item) {
    item = singleSelection();

    if (!item) {
      return;
    }
  }

  const QString path = item->realPath();
  const QFileInfo target(path);
  const auto fec = spawn::getFileExecutionContext(m_tree->window(), target);

  switch (fec.type) {
  case spawn::FileExecutionTypes::Executable: {
    QString name = target.completeBaseName();
    for (;;) {
      bool ok = false;
      name    = QInputDialog::getText(m_tree->window(), tr("Enter name"),
                                      tr("Enter a name for the executable"),
                                      QLineEdit::Normal, name, &ok)
                 .trimmed();
      if (!ok || name.isEmpty()) {
        return;
      }
      if (!m_core.executablesList()->titleExists(name)) {
        break;
      }
      QMessageBox::information(m_tree->window(), tr("Name in use"),
                               tr("There is already a program named \"%1\". "
                                  "Choose another name.")
                                   .arg(name));
    }

    m_core.executablesList()->setExecutable(Executable()
                                                .title(name)
                                                .binaryInfo(fec.binary)
                                                .arguments(fec.arguments)
                                                .workingDirectory(target.absolutePath()));
    m_core.executablesList()->store(m_core.settings());
    m_core.settings().sync();

    emit executablesChanged();

    break;
  }

  case spawn::FileExecutionTypes::Other:  // fall-through
  default: {
    QMessageBox::information(m_tree->window(), tr("Not an executable"),
                             tr("This is not a recognized executable."));

    break;
  }
  }
}

void FileTree::exploreOrigin(FileTreeItem* item)
{
  if (!item) {
    item = singleSelection();

    if (!item) {
      return;
    }
  }

  if (item->isFromArchive() || item->isDirectory()) {
    return;
  }

  const auto path = item->realPath();

  log::debug("opening in explorer: {}", path);
  shell::Explore(path);
}

void FileTree::openModInfo(FileTreeItem* item)
{
  if (!item) {
    item = singleSelection();

    if (!item) {
      return;
    }
  }

  const auto originID = item->originID();

  if (originID == 0) {
    // unmanaged
    return;
  }

  const auto& origin = m_core.directoryStructure()->getOriginByID(originID);
  const auto& name   = QString::fromStdWString(origin.getName());

  unsigned int index = ModInfo::getIndex(name);
  if (index == UINT_MAX) {
    log::error("can't open mod info, mod '{}' not found", name);
    return;
  }

  ModInfo::Ptr modInfo = ModInfo::getByIndex(index);
  if (modInfo) {
    emit displayModInformation(modInfo, index, ModInfoTabIDs::None);
  }
}

void FileTree::toggleVisibility(bool visible, FileTreeItem* item)
{
  if (!item) {
    item = singleSelection();

    if (!item) {
      return;
    }
  }

  const QString currentName = item->realPath();
  // a refresh while a question of the renamer is open can delete the item
  const int originID = item->originID();
  QString newName;

  // MO2 Revamped: the menu offers Un-hide for "x.MOHIDDEN" too (isHidden() ignores
  // case), and here it did nothing
  if (visible) {
    if (!currentName.endsWith(ModInfo::s_HiddenExt, Qt::CaseInsensitive)) {
      log::error("cannot unhide '{}', doesn't end with '{}'", currentName,
                 ModInfo::s_HiddenExt);

      return;
    }

    newName = currentName.left(currentName.size() - ModInfo::s_HiddenExt.size());
  } else {
    if (currentName.endsWith(ModInfo::s_HiddenExt, Qt::CaseInsensitive)) {
      log::error("cannot hide '{}', already ends with '{}'", currentName,
                 ModInfo::s_HiddenExt);

      return;
    }

    newName = currentName + ModInfo::s_HiddenExt;
  }

  log::debug("attempting to rename '{}' to '{}'", currentName, newName);

  FileRenamer renamer(m_tree->window(),
                      (visible ? FileRenamer::UNHIDE : FileRenamer::HIDE));

  if (renamer.rename(currentName, newName) == FileRenamer::RESULT_OK) {
    emit originModified(originID);
    refresh();
  }
}

void FileTree::hide(FileTreeItem* item)
{
  toggleVisibility(false, item);
}

void FileTree::unhide(FileTreeItem* item)
{
  toggleVisibility(true, item);
}

class DumpFailed
{};

void FileTree::dumpToFile() const
{
  log::debug("dumping filetree to file");

  QString file = QFileDialog::getSaveFileName(m_tree->window());
  if (file.isEmpty()) {
    log::debug("user canceled");
    return;
  }

  // MO2 Revamped: a list that couldn't be written was only logged
  std::string error;
  if (!m_core.directoryStructure()->dump(file.toStdWString(), &error)) {
    QMessageBox::critical(
        m_tree->window(), tr("File operation failed"),
        tr("The list of files couldn't be saved to \"%1\": %2")
            .arg(QDir::toNativeSeparators(file), QString::fromStdString(error)));
  }
}

void FileTree::onExpandedChanged(const QModelIndex& index, bool expanded)
{
  if (auto* item = m_model->itemFromIndex(proxiedIndex(index))) {
    item->setExpanded(expanded);
  }
}

void FileTree::onItemActivated(const QModelIndex& index)
{
  auto* item = m_model->itemFromIndex(proxiedIndex(index));
  if (!item) {
    return;
  }

  activate(item);
}

void FileTree::onContextMenu(const QPoint& pos)
{
  const auto m = QApplication::keyboardModifiers();

  if (m & Qt::ShiftModifier) {
    // shift+right-click won't select individual items because it interferes
    // with regular shift selection; this makes it behave like explorer:
    //   - if the right-clicked item is currently part of the selection, show
    //     the menu for the selection
    //   - if not, select this item only and show the menu for it
    const auto index = m_tree->indexAt(pos);

    if (!m_tree->selectionModel()->isSelected(index)) {
      m_tree->selectionModel()->select(index, QItemSelectionModel::ClearAndSelect |
                                                  QItemSelectionModel::Rows |
                                                  QItemSelectionModel::Current);
    }

    // if no shell menu was available, continue on and show the regular
    // context menu
    if (showShellMenu(pos)) {
      return;
    }
  }

  QMenu menu;

  if (auto* item = singleSelection()) {
    if (item->isDirectory()) {
      addDirectoryMenus(menu, *item);
    } else {
      const auto file = m_core.directoryStructure()->searchFile(
          item->dataRelativeFilePath().toStdWString(), nullptr);

      if (file) {
        addFileMenus(menu, *file, item->originID());
      }
    }
  }

  addCommonMenus(menu);

  menu.exec(m_tree->viewport()->mapToGlobal(pos));
}

QMainWindow* getMainWindow(QWidget* w)
{
  QWidget* p = w;

  while (p) {
    if (auto* mw = dynamic_cast<QMainWindow*>(p)) {
      return mw;
    }

    p = p->parentWidget();
  }

  return nullptr;
}

bool FileTree::showShellMenu(QPoint pos)
{
  auto* mw = getMainWindow(m_tree);

  // menus by origin
  std::map<int, env::ShellMenu> menus;
  int totalFiles   = 0;
  bool warnOnEmpty = true;

  for (auto&& index : m_tree->selectionModel()->selectedRows()) {
    auto* item = m_model->itemFromIndex(proxiedIndex(index));
    if (!item) {
      continue;
    }

    if (item->isDirectory()) {
      warnOnEmpty = false;

      log::warn("directories do not have shell menus; '{}' selected", item->filename());

      continue;
    }

    if (item->isFromArchive()) {
      warnOnEmpty = false;

      log::warn("files from archives do not have shell menus; '{}' selected",
                item->filename());

      continue;
    }

    auto itor = menus.find(item->originID());
    if (itor == menus.end()) {
      itor = menus.emplace(item->originID(), mw).first;
    }

    if (!QFile::exists(item->realPath())) {
      log::error("{}", tr("File '%1' does not exist, you may need to refresh.")
                           .arg(item->realPath()));
    }

    itor->second.addFile(QFileInfo(item->realPath()));
    ++totalFiles;

    if (item->isConflicted()) {
      const auto file = m_core.directoryStructure()->searchFile(
          item->dataRelativeFilePath().toStdWString(), nullptr);

      if (!file) {
        log::error("file '{}' not found, data path={}, real path={}", item->filename(),
                   item->dataRelativeFilePath(), item->realPath());

        continue;
      }

      const auto alts = file->getAlternatives();
      if (alts.empty()) {
        log::warn("file '{}' has no alternative origins but is marked as conflicted",
                  item->dataRelativeFilePath());
      }

      for (auto&& alt : alts) {
        auto itor = menus.find(alt.originID());
        if (itor == menus.end()) {
          itor = menus.emplace(alt.originID(), mw).first;
        }

        const auto fullPath = file->getFullPath(alt.originID());
        if (fullPath.empty()) {
          log::error("file {} not found in origin {}", item->dataRelativeFilePath(),
                     alt.originID());

          continue;
        }

        if (!QFile::exists(QString::fromStdWString(fullPath))) {
          log::error("{}", tr("File '%1' does not exist, you may need to refresh.")
                               .arg(QString::fromStdWString(fullPath)));
        }

        itor->second.addFile(QFileInfo(QString::fromStdWString(fullPath)));
      }
    }
  }

  if (menus.empty()) {
    // don't warn if something that doesn't have a shell menu was selected, a
    // warning has already been logged above
    if (warnOnEmpty) {
      log::warn("no menus to show");
    }

    return false;
  } else if (menus.size() == 1) {
    auto& menu = menus.begin()->second;
    menu.exec(m_tree->viewport()->mapToGlobal(pos));
  } else {
    env::ShellMenuCollection mc(mw);
    bool hasDiscrepancies = false;

    for (auto&& m : menus) {
      const auto* origin = m_core.directoryStructure()->findOriginByID(m.first);
      if (!origin) {
        log::error("origin {} not found for merged menus", m.first);
        continue;
      }

      QString caption = QString::fromStdWString(origin->getName());
      if (m.second.fileCount() < totalFiles) {
        const auto d = m.second.fileCount();
        caption += " " + tr("(only has %1 file(s))").arg(d);
        hasDiscrepancies = true;
      }

      mc.add(caption, std::move(m.second));
    }

    if (hasDiscrepancies) {
      mc.addDetails(tr("%1 file(s) selected").arg(totalFiles));
    }

    mc.exec(m_tree->viewport()->mapToGlobal(pos));
  }

  return true;
}

void FileTree::addDirectoryMenus(QMenu& menu, FileTreeItem& item)
{
  // a virtual folder can come from many mods, so it has no single real
  // folder; it can still be expanded at once and its path copied
  // the row the menu was built for, not whatever row has the focus frame
  // persistent: the Data tab can refresh while the menu is open
  const QPersistentModelIndex index(m_tree->selectionModel()->selectedRows().value(0));

  MenuItem(tr("Expand all below"))
      .icon(menuGlyph(MenuGlyphs::Expand))
      .callback([this, index] {
        if (!index.isValid()) {
          return;
        }

        // the model loads folders when they are first shown; load everything
        // below first or only the folders already opened would expand, and
        // keep sorting off meanwhile, as expandAll() does
        std::function<void(const QModelIndex&)> load = [&](const QModelIndex& i) {
          if (m_model->canFetchMore(i)) {
            m_model->fetchMore(i);
          }
          for (int row = 0; row < m_model->rowCount(i); ++row) {
            load(m_model->index(row, 0, i));
          }
        };

        m_model->aboutToExpandAll();
        load(proxiedIndex(index));
        m_tree->expandRecursively(index);
        m_model->expandedAll();
      })
      .addTo(menu);

  const QString relative = item.dataRelativeFilePath();
  addCopyMenu(&menu, {{tr("Name"), item.filename()},
                      {tr("Path in the game's data"), nativePath(relative)},
                      // a folder that only exists inside mods has no real path
                      {tr("Full path"), QFileInfo::exists(gameDataPath(relative))
                                            ? nativePath(gameDataPath(relative))
                                            : QString()}});
}

QString FileTree::gameDataPath(const QString& relative) const
{
  return m_core.managedGame()->dataDirectory().absoluteFilePath(relative);
}

void FileTree::addFileMenus(QMenu& menu, const FileEntry& file, int originID)
{
  using namespace spawn;

  addOpenMenus(menu, file);

  menu.addSeparator();
  menu.setToolTipsVisible(true);

  const QFileInfo target(QString::fromStdWString(file.getFullPath()));

  MenuItem(tr("Show in folder"))
      .icon(menuGlyph(MenuGlyphs::Folder))
      .callback([&] {
        exploreOrigin();
      })
      .hint(tr("Opens the folder that holds the file, with the file selected"))
      .disabledHint(tr("This file is in an archive"))
      .enabled(!file.isFromArchive())
      .addTo(menu);

  MenuItem(tr("Mod information…"))
      .icon(":/MO/gui/contextmenu/information.svg")
      .callback([&] {
        openModInfo();
      })
      .hint(tr("Opens the Mod Info Window"))
      .disabledHint(tr("This file is not in a managed mod"))
      .enabled(originID != 0)
      .addTo(menu);

  if (auto* item = singleSelection()) {
    const QString relative = item->dataRelativeFilePath();
    addCopyMenu(&menu, {{tr("Name"), item->filename()},
                        {tr("Path in the game's data"), nativePath(relative)},
                        {tr("Real path"), file.isFromArchive()
                                              ? QString()
                                              : nativePath(target.absoluteFilePath())}});
  }

  menu.addSeparator();

  MenuItem(tr("&Add as executable"))
      .icon(":/MO/gui/mainwindow/files/executable.svg")
      .callback([&] {
        addAsExecutable();
      })
      .hint(tr("Add this file to the executables list"))
      .disabledHint(tr("This file is not executable"))
      .enabled(getFileExecutionType(target) == FileExecutionTypes::Executable)
      .addTo(menu);

  if (isHidden(file)) {
    MenuItem(tr("&Un-hide"))
        .icon(":/MO/gui/contextmenu/visibility-show.svg")
        .callback([&] {
          unhide();
        })
        .hint(tr("Un-hides the file"))
        .disabledHint(tr("This file is in an archive"))
        .enabled(!file.isFromArchive())
        .addTo(menu);
  } else {
    // hiding renames the real file, and one of the game's own is in its folder
    MenuItem(tr("&Hide"))
        .icon(":/MO/gui/contextmenu/visibility-hide.svg")
        .callback([&] {
          hide();
        })
        .hint(tr("Hides the file"))
        .disabledHint(originID == 0 ? tr("This is one of the game's own files")
                                    : tr("This file is in an archive"))
        .enabled(!file.isFromArchive() && originID != 0)
        .addTo(menu);
  }
}

void FileTree::addOpenMenus(QMenu& menu, const MOShared::FileEntry& file)
{
  using namespace spawn;

  MenuItem openMenu, openHookedMenu;

  const QFileInfo target(QString::fromStdWString(file.getFullPath()));

  if (getFileExecutionType(target) == FileExecutionTypes::Executable) {
    openMenu.caption(tr("&Execute"))
        .icon(":/MO/gui/mainwindow/files/executable.svg")
        .callback([&] {
          open();
        })
        .hint(tr("Launches this program"))
        .disabledHint(tr("This file is in an archive"))
        .enabled(!file.isFromArchive());

    openHookedMenu.caption(tr("Execute with &VFS"))
        .icon(":/MO/gui/mainwindow/explore-virtual-folder.svg")
        .callback([&] {
          openHooked();
        })
        .hint(tr("Launches this program hooked to the VFS"))
        .disabledHint(tr("This file is in an archive"))
        .enabled(!file.isFromArchive());
  } else {
    openMenu.caption(tr("&Open"))
        .icon(":/MO/gui/mainwindow/files/file.svg")
        .callback([&] {
          open();
        })
        .hint(tr("Opens this file with its default handler"))
        .disabledHint(tr("This file is in an archive"))
        .enabled(!file.isFromArchive());

    openHookedMenu.caption(tr("Open with &VFS"))
        .icon(":/MO/gui/mainwindow/explore-virtual-folder.svg")
        .callback([&] {
          openHooked();
        })
        .hint(tr("Opens this file with its default handler hooked to the VFS"))
        .disabledHint(tr("This file is in an archive"))
        .enabled(!file.isFromArchive());
  }

  MenuItem previewMenu(tr("&Preview"));
  previewMenu.icon(menuGlyph(0xE7B3))
      .callback([&] {
        preview();
      })
      .hint(tr("Previews this file in MO2"))
      .disabledHint(tr("This file is in an archive or has no preview handler "
                       "associated with it"))
      .enabled(canPreviewFile(m_plugins, file));

  if (m_core.settings().interface().doubleClicksOpenPreviews()) {
    previewMenu.addTo(menu);
    openMenu.addTo(menu);
    openHookedMenu.addTo(menu);
  } else {
    openMenu.addTo(menu);
    previewMenu.addTo(menu);
    openHookedMenu.addTo(menu);
  }

  // bold the first enabled option, only first three are considered
  for (int i = 0; i < 3; ++i) {
    if (i >= menu.actions().size()) {
      break;  // cov-exclude: the three open entries were just added, so there are three
    }

    auto* a = menu.actions()[i];

    if (menu.actions()[i]->isEnabled()) {
      auto f = a->font();
      f.setBold(true);
      a->setFont(f);
      break;
    }
  }
}

void FileTree::addCommonMenus(QMenu& menu)
{
  menu.addSeparator();

  MenuItem(tr("Ex&pand all"))
      .icon(":/MO/gui/contextmenu/expand.svg")
      .callback([&] {
        expandAll();
      })
      .addTo(menu);

  MenuItem(tr("&Collapse all"))
      .icon(":/MO/gui/contextmenu/collapse.svg")
      .callback([&] {
        collapseAll();
      })
      .addTo(menu);

  MenuItem(tr("&Refresh"))
      .icon(":/MO/gui/mainwindow/refresh.svg")
      .callback([&] {
        refresh();
      })
      .hint(tr("Refreshes the list"))
      .addTo(menu);

  MenuItem(tr("&Save tree as text…"))
      .icon(":/MO/gui/contextmenu/export.svg")
      .callback([&] {
        dumpToFile();
      })
      .hint(tr("Writes the list of files to a text file"))
      .addTo(menu);
}

QModelIndex FileTree::proxiedIndex(const QModelIndex& index)
{
  auto* model = m_tree->model();

  if (auto* proxy = dynamic_cast<QSortFilterProxyModel*>(model)) {
    return proxy->mapToSource(index);
  } else {
    return index;
  }
}

void FileTree::collapseAll()
{
  m_tree->collapseAll();
}

void FileTree::expandAll()
{
  m_model->aboutToExpandAll();
  m_tree->expandAll();
  m_model->expandedAll();
}
