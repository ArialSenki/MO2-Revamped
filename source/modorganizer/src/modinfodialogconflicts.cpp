#include "modinfodialogconflicts.h"
#include "fluenticons.h"
#include "fluentmotion.h"
#include "game_features.h"
#include "modinfodialog.h"
#include "modinfodialogconflictsmodels.h"
#include "organizercore.h"
#include <QHeaderView>
#include <QHelpEvent>
#include <QStyledItemDelegate>
#include <QTextDocument>
#include <QToolTip>
#include <QTimer>
#include "settings.h"
#include "shared/directoryentry.h"
#include "shared/fileentry.h"
#include "shared/filesorigin.h"
#include "ui_modinfodialog.h"
#include "utility.h"
#include <dataarchives.h>
#include <QIcon>
#include <map>

using namespace MOShared;
using namespace MOBase;

namespace
{

// Only show extra help when the cell is too narrow. Use the same delegate for
// measurement and painting so the archive font and the current style count.
template <class Base>
class ConflictTipDelegate final : public Base
{
public:
  using Base::Base;

  bool helpEvent(QHelpEvent* event, QAbstractItemView* view,
                 const QStyleOptionViewItem& option, const QModelIndex& index) override
  {
    if (!event || !view) {
      return false;
    }
    if (event->type() != QEvent::ToolTip || !index.isValid() ||
        index.data(Qt::ToolTipRole).isValid()) {
      return Base::helpEvent(event, view, option, index);
    }
    const QRect cell = view->visualRect(index).intersected(view->viewport()->rect());
    if (!cell.isEmpty() && this->sizeHint(option, index).width() > cell.width()) {
      QString text = index.data(Qt::DisplayRole).toString();
      if (!text.isEmpty()) {
        if (!view->toolTip().isEmpty()) {
          text += QLatin1Char('\n') + view->toolTip();
        }
        QToolTip::showText(event->globalPos(),
                           Qt::convertFromPlainText(text, Qt::WhiteSpacePre),
                           view->viewport(), cell);
        return true;
      }
    }
    return Base::helpEvent(event, view, option, index);
  }
};

// from MO2 a823d2a (#2148): conflicts between hidden files are ignored
bool isHiddenName(const std::wstring& name)
{
  return QString::fromStdWString(name).endsWith(ModInfo::s_HiddenExt,
                                                Qt::CaseInsensitive);
}

// whether the directory or one of its parents is hidden; results are cached
// per directory
bool isHiddenDirectory(const DirectoryEntry* dir,
                       std::map<const DirectoryEntry*, bool>& checkedDirs)
{
  if (dir == nullptr) {
    return false;
  }

  if (auto itor = checkedDirs.find(dir); itor != checkedDirs.end()) {
    return itor->second;
  }

  const bool hidden =
      isHiddenName(dir->getName()) || isHiddenDirectory(dir->getParent(), checkedDirs);

  checkedDirs.emplace(dir, hidden);
  return hidden;
}

}  // namespace

// if there are more than 50 selected items in the conflict tree, don't bother
// checking whether menu items apply to them, just show all of them
const std::size_t max_small_selection = 50;

std::size_t smallSelectionSize(const QTreeView* tree)
{
  const std::size_t too_many = std::numeric_limits<std::size_t>::max();

  std::size_t n   = 0;
  const auto* sel = tree->selectionModel();

  for (const auto& range : sel->selection()) {
    n += range.height();

    if (n >= max_small_selection) {
      return too_many;
    }
  }

  return n;
}

template <class F>
void forEachInSelection(QTreeView* tree, F&& f)
{
  const auto* sel = tree->selectionModel();

  const auto* proxy = dynamic_cast<QAbstractProxyModel*>(tree->model());

  if (!proxy) {
    log::error("tree doesn't have a SortProxyModel");
    return;
  }

  const auto* model = dynamic_cast<ConflictListModel*>(proxy->sourceModel());

  if (!model) {
    log::error("tree doesn't have a ConflictListModel");
    return;
  }

  for (const auto& rowIndex : sel->selectedRows()) {
    auto modelRow = proxy->mapToSource(rowIndex).row();
    if (auto* item = model->getItem(static_cast<std::size_t>(modelRow))) {
      if (!f(item)) {
        return;
      }
    }
  }
}

ConflictsTab::ConflictsTab(ModInfoDialogTabContext cx)
    : ModInfoDialogTab(cx),  // don't move, cx is used again
      m_general(this, cx.ui, cx.core), m_advanced(this, cx.ui, cx.core)
{
  connect(&m_general, &GeneralConflictsTab::modOpen, [&](const QString& name) {
    emitModOpen(name);
  });

  connect(&m_advanced, &AdvancedConflictsTab::modOpen, [&](const QString& name) {
    emitModOpen(name);
  });

  connect(ui->tabConflictsTabs, &QTabWidget::currentChanged, this, [this] {
    updateAdvancedIfShown();
  });
}

void ConflictsTab::update()
{
  setHasData(m_general.update());

  // it lists every file of the mod: filled when it comes on screen
  m_advancedStale = true;
  updateAdvancedIfShown();
}

void ConflictsTab::clear()
{
  m_general.clear();
  m_advanced.clear();
  m_advancedStale = false;
  setHasData(false);
}

void ConflictsTab::selected()
{
  updateAdvancedIfShown();
}

void ConflictsTab::updateAdvancedIfShown()
{
  if (!m_advancedStale) {
    return;
  }

  const QWidget* page    = ui->tabWidget->currentWidget();
  const QWidget* subPage = ui->tabConflictsTabs->currentWidget();

  if (page != nullptr && subPage != nullptr && page->isAncestorOf(subPage) &&
      subPage->isAncestorOf(ui->conflictsAdvancedList)) {
    m_advancedStale = false;
    m_advanced.update();
  }
}

void ConflictsTab::saveState(Settings& s)
{
  s.widgets().saveIndex(ui->tabConflictsTabs);

  m_general.saveState(s);
  m_advanced.saveState(s);
}

void ConflictsTab::restoreState(const Settings& s)
{
  s.widgets().restoreIndex(ui->tabConflictsTabs, 0);

  m_general.restoreState(s);
  m_advanced.restoreState(s);
}

bool ConflictsTab::canHandleUnmanaged() const
{
  return true;
}

void ConflictsTab::changeItemsVisibility(QTreeView* tree, bool visible)
{
  bool changed = false;
  bool stop    = false;

  const auto n = smallSelectionSize(tree);

  // logging
  {
    const QString action = (visible ? "unhiding" : "hiding");

    QString files;
    if (n > max_small_selection)
      files = "a lot of";
    else
      files = QString("%1").arg(n);

    log::debug("{} {} conflict files", action, files);
  }

  QFlags<FileRenamer::RenameFlags> flags =
      (visible ? FileRenamer::UNHIDE : FileRenamer::HIDE);

  if (n > 1) {
    flags |= FileRenamer::MULTIPLE;
  }

  FileRenamer renamer(parentWidget(), flags);

  const auto* proxy = dynamic_cast<QAbstractProxyModel*>(tree->model());

  if (!proxy) {
    log::error("tree doesn't have a SortProxyModel");
    return;
  }

  const auto* model = dynamic_cast<ConflictListModel*>(proxy->sourceModel());

  if (!model) {
    log::error("tree doesn't have a ConflictListModel");
    return;
  }

  forEachInSelection(tree, [&](const ConflictItem* item) {
    if (stop) {
      return false;
    }

    auto result = FileRenamer::RESULT_CANCEL;

    if (visible) {
      if (!item->canUnhide()) {
        log::debug("cannot unhide {}, skipping", item->relativeName());
        return true;
      }

      result = unhideFile(renamer, item->fileName());

    } else {
      if (!item->canHide()) {
        log::debug("cannot hide {}, skipping", item->relativeName());
        return true;
      }

      result = hideFile(renamer, item->fileName());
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

    return true;
  });

  log::debug("{} conflict files done", (visible ? "unhiding" : "hiding"));

  if (changed) {
    log::debug("triggering refresh");

    if (origin()) {
      emitOriginModified();
    }

    update();
  }
}

namespace
{

// An explicit Open or Preview from the menu requires a single selected file.
// Check again when triggered, since the menu runs a nested event loop.
const ConflictItem* singleSelectedFile(QTreeView* tree)
{
  if (!tree || !tree->selectionModel() || smallSelectionSize(tree) != 1) {
    return nullptr;
  }
  const ConflictItem* selected = nullptr;
  forEachInSelection(tree, [&](const ConflictItem* item) {
    selected = item;
    return false;
  });
  return selected;
}

}  // namespace

void ConflictsTab::activateItem(QTreeView* tree, const QModelIndex& index)
{
  // Qt supplies the activated row, even when other rows remain selected.
  if (!tree || !index.isValid() || index.model() != tree->model()) {
    return;
  }

  const auto* proxy = dynamic_cast<const QAbstractProxyModel*>(tree->model());
  if (!proxy || index.row() >= proxy->rowCount() ||
      index.column() >= proxy->columnCount()) {
    return;
  }

  const auto* model = dynamic_cast<const ConflictListModel*>(proxy->sourceModel());
  if (!model) {
    return;
  }

  const auto source = proxy->mapToSource(index);
  if (!source.isValid() || source.model() != model) {
    return;
  }
  const auto* item = model->getItem(static_cast<std::size_t>(source.row()));
  if (!item) {
    return;
  }

  if (core().settings().interface().doubleClicksOpenPreviews() &&
      item->canPreview(plugin())) {
    previewItem(item);
  } else {
    openItem(item, false);
  }
}

void ConflictsTab::openItems(QTreeView* tree, bool hooked)
{
  openItem(singleSelectedFile(tree), hooked);
}

void ConflictsTab::openItem(const ConflictItem* item, bool hooked)
{
  // An archive member's displayed path may even match a different loose file.
  if (!item || item->isArchive()) {
    return;
  }
  core()
      .processRunner()
      .setFromFile(parentWidget(), QFileInfo(item->fileName()))
      .setHooked(hooked)
      .setWaitForCompletion()
      .run();
}

void ConflictsTab::previewItems(QTreeView* tree)
{
  const auto* item = singleSelectedFile(tree);
  if (item && item->canPreview(plugin())) {
    previewItem(item);
  }
}

void ConflictsTab::previewItem(const ConflictItem* item)
{
  core().previewFileWithAlternatives(parentWidget(), item->fileName());
}

void ConflictsTab::exploreItems(QTreeView* tree)
{
  const auto* item = singleSelectedFile(tree);
  if (item && item->canExplore()) {
    shell::Explore(item->fileName());
  }
}

void ConflictsTab::showContextMenu(const QPoint& pos, QTreeView* tree)
{
  // on empty space there is no file to act on, whatever stayed selected
  if (!tree->indexAt(pos).isValid()) {
    return;
  }

  auto actions = createMenuActions(tree);

  QMenu menu;

  // open
  if (actions.open) {
    connect(actions.open, &QAction::triggered, &menu, [this, tree] {
      openItems(tree, false);
    });
  }

  // preview
  if (actions.preview) {
    connect(actions.preview, &QAction::triggered, &menu, [this, tree] {
      previewItems(tree);
    });
  }

  // Only highlight the action that activating this file would actually take.
  // An archive can still offer an explicit preview when automatic previews are off.
  const bool previewFirst = actions.preview && actions.preview->isEnabled() &&
                            core().settings().interface().doubleClicksOpenPreviews();
  auto* primary = previewFirst ? actions.preview : actions.open;
  if (primary && primary->isEnabled()) {
    auto font = primary->font();
    font.setBold(true);
    primary->setFont(font);
    menu.addAction(primary);
  }
  for (auto* action : {actions.open, actions.preview}) {
    if (action && action != primary) {
      menu.addAction(action);
    }
  }

  // run hooked
  if (actions.runHooked) {
    connect(actions.runHooked, &QAction::triggered, &menu, [this, tree] {
      openItems(tree, true);
    });

    menu.addAction(actions.runHooked);
  }

  // goto
  if (actions.gotoMenu) {
    menu.addMenu(actions.gotoMenu);

    for (auto* a : actions.gotoActions) {
      connect(a, &QAction::triggered, [&, name = a->data().toString()] {
        emitModOpen(name);
      });

      actions.gotoMenu->addAction(a);
    }
  }

  // explore
  if (actions.explore) {
    connect(actions.explore, &QAction::triggered, &menu, [this, tree] {
      exploreItems(tree);
    });

    menu.addAction(actions.explore);
  }

  menu.addSeparator();

  // hide
  if (actions.hide) {
    connect(actions.hide, &QAction::triggered, [&] {
      changeItemsVisibility(tree, false);
    });

    menu.addAction(actions.hide);
  }

  // unhide
  if (actions.unhide) {
    connect(actions.unhide, &QAction::triggered, [&] {
      changeItemsVisibility(tree, true);
    });

    menu.addAction(actions.unhide);
  }

  if (!menu.isEmpty()) {
    menu.exec(tree->viewport()->mapToGlobal(pos));
  }
}

ConflictsTab::Actions ConflictsTab::createMenuActions(QTreeView* tree)
{
  if (tree->selectionModel()->selection().isEmpty()) {
    return {};
  }

  bool enableHide    = true;
  bool enableUnhide  = true;
  bool enableRun     = true;
  bool enableOpen    = true;
  bool enablePreview = true;
  bool enableExplore = true;
  bool enableGoto    = true;

  const auto n = smallSelectionSize(tree);

  const auto* proxy = dynamic_cast<QAbstractProxyModel*>(tree->model());

  if (!proxy) {
    log::error("tree doesn't have a SortProxyModel");
    return {};
  }

  const auto* model = dynamic_cast<ConflictListModel*>(proxy->sourceModel());

  if (!model) {
    log::error("tree doesn't have a ConflictListModel");
    return {};
  }

  auto modelSel = proxy->mapSelectionToSource(tree->selectionModel()->selection());

  if (n == 1) {
    // this is a single selection
    const auto* item =
        model->getItem(static_cast<std::size_t>(modelSel.indexes()[0].row()));

    if (!item) {
      return {};
    }

    enableHide    = item->canHide();
    enableUnhide  = item->canUnhide();
    enableRun     = item->canRun();
    enableOpen    = item->canOpen();
    enablePreview = item->canPreview(plugin());
    enableExplore = item->canExplore();
    enableGoto    = item->hasAlts();
  } else {
    // this is a multiple selection, don't show open/preview so users don't open
    // a thousand files
    enableRun     = false;
    enableOpen    = false;
    enablePreview = false;

    // can't explore multiple files
    enableExplore = false;

    // don't bother with this on multiple selection, at least for now
    enableGoto = false;

    if (n <= max_small_selection) {
      // if the number of selected items is low, checking them to accurately
      // show the menu items is worth it
      enableHide   = false;
      enableUnhide = false;

      forEachInSelection(tree, [&](const ConflictItem* item) {
        if (item->canHide()) {
          enableHide = true;
        }

        if (item->canUnhide()) {
          enableUnhide = true;
        }

        if (enableHide && enableUnhide && enableGoto) {
          // found all, no need to check more
          return false;  // cov-exclude: Go to is switched off above for several rows, so this is never all
        }

        return true;
      });
    }
  }

  Actions actions;

  if (enableRun) {
    actions.open      = new QAction(tr("&Execute"), parentWidget());
    actions.open->setIcon(FluentIcons::icon(":/MO/gui/mainwindow/files/executable.svg"));
    actions.runHooked = new QAction(tr("Execute with &VFS"), parentWidget());
  } else if (enableOpen) {
    actions.open      = new QAction(tr("&Open"), parentWidget());
    actions.open->setIcon(FluentIcons::icon(":/MO/gui/mainwindow/files/file.svg"));
    actions.runHooked = new QAction(tr("Open with &VFS"), parentWidget());
  }
  if (actions.runHooked) {
    actions.runHooked->setIcon(
        FluentIcons::icon(":/MO/gui/mainwindow/explore-virtual-folder.svg"));
  }

  actions.preview = new QAction(tr("&Preview"), parentWidget());
  actions.preview->setEnabled(enablePreview);

  actions.gotoMenu = new QMenu(tr("&Go to"), parentWidget());
  actions.gotoMenu->setEnabled(enableGoto);

  actions.explore = new QAction(tr("Show in &folder"), parentWidget());
  actions.explore->setIcon(FluentIcons::icon(":/MO/gui/contextmenu/explorer.svg"));
  actions.explore->setEnabled(enableExplore);

  actions.hide = new QAction(tr("&Hide"), parentWidget());
  actions.hide->setIcon(FluentIcons::icon(":/MO/gui/contextmenu/visibility-hide.svg"));
  actions.hide->setEnabled(enableHide);

  // note that it is possible for hidden files to appear if they override other
  // hidden files from another mod
  actions.unhide = new QAction(tr("&Un-hide"), parentWidget());
  actions.unhide->setIcon(FluentIcons::icon(":/MO/gui/contextmenu/visibility-show.svg"));
  actions.unhide->setEnabled(enableUnhide);

  if (enableGoto && n == 1) {
    const auto* item =
        model->getItem(static_cast<std::size_t>(modelSel.indexes()[0].row()));

    actions.gotoActions = createGotoActions(item);
  }

  return actions;
}

std::vector<QAction*> ConflictsTab::createGotoActions(const ConflictItem* item)
{
  if (!origin()) {
    return {};
  }

  auto file = origin()->findFile(item->fileIndex());
  if (!file) {
    return {};
  }

  std::vector<QString> mods;
  const auto& ds = *core().directoryStructure();

  // add all alternatives
  for (const auto& alt : file->getAlternatives()) {
    const auto& o = ds.getOriginByID(alt.originID());
    if (o.getID() != origin()->getID()) {
      mods.push_back(ToQString(o.getName()));
    }
  }

  // add the real origin if different from this mod
  const FilesOrigin& realOrigin = ds.getOriginByID(file->getOrigin());
  if (realOrigin.getID() != origin()->getID()) {
    mods.push_back(ToQString(realOrigin.getName()));
  }

  std::sort(mods.begin(), mods.end(), [](const auto& a, const auto& b) {
    return (QString::localeAwareCompare(a, b) < 0);
  });

  std::vector<QAction*> actions;

  for (const auto& name : mods) {
    // an "&" in a mod's name is shown as one, not read as an accelerator
    auto* action = new QAction(QString(name).replace('&', "&&"), parentWidget());
    action->setData(name);
    actions.push_back(action);
  }

  return actions;
}

GeneralConflictsTab::GeneralConflictsTab(ConflictsTab* tab, Ui::ModInfoDialog* pui,
                                         OrganizerCore& oc)
    : m_tab(tab), ui(pui), m_core(oc),
      m_overwriteModel(new OverwriteConflictListModel(ui->overwriteTree)),
      m_overwrittenModel(new OverwrittenConflictListModel(ui->overwrittenTree)),
      m_noConflictModel(new NoConflictListModel(ui->noConflictTree))
{
  m_expanders.overwrite.set(ui->overwriteExpander, ui->overwriteTree, true);
  m_expanders.overwritten.set(ui->overwrittenExpander, ui->overwrittenTree, true);
  m_expanders.nonconflict.set(ui->noConflictExpander, ui->noConflictTree);

  // Fluent: an expanded list rises into place once the layout has made room
  const std::pair<ExpanderWidget*, QWidget*> expanders[] = {
      {&m_expanders.overwrite, ui->overwriteTree},
      {&m_expanders.overwritten, ui->overwrittenTree},
      {&m_expanders.nonconflict, ui->noConflictTree}};
  for (const auto& [expander, content] : expanders) {
    QObject::connect(expander, &ExpanderWidget::toggled, content, [content](bool opened) {
      if (opened) {
        QTimer::singleShot(0, content, [content] {
          FluentMotion::pageIn(content, 8);
        });
      }
    });
  }

  for (auto* tree : {ui->overwriteTree, ui->overwrittenTree, ui->noConflictTree}) {
    tree->setItemDelegate(new ConflictTipDelegate<QStyledItemDelegate>(tree));
  }

  m_filterOverwrite.setEdit(ui->overwriteLineEdit);
  m_filterOverwrite.setList(ui->overwriteTree);
  m_filterOverwrite.setUseSourceSort(true);

  m_filterOverwritten.setEdit(ui->overwrittenLineEdit);
  m_filterOverwritten.setList(ui->overwrittenTree);
  m_filterOverwritten.setUseSourceSort(true);

  m_filterNoConflicts.setEdit(ui->noConflictLineEdit);
  m_filterNoConflicts.setList(ui->noConflictTree);
  m_filterNoConflicts.setUseSourceSort(true);

  for (auto* tree : {ui->overwriteTree, ui->overwrittenTree, ui->noConflictTree}) {
    QObject::connect(tree, &QTreeView::doubleClicked, this,
                     [this, tree](const QModelIndex& index) {
                       m_tab->activateItem(tree, index);
                     });
  }

  QObject::connect(ui->overwriteTree, &QTreeView::customContextMenuRequested,
                   [&](const QPoint& p) {
                     m_tab->showContextMenu(p, ui->overwriteTree);
                   });

  QObject::connect(ui->overwrittenTree, &QTreeView::customContextMenuRequested,
                   [&](const QPoint& p) {
                     m_tab->showContextMenu(p, ui->overwrittenTree);
                   });

  QObject::connect(ui->noConflictTree, &QTreeView::customContextMenuRequested,
                   [&](const QPoint& p) {
                     m_tab->showContextMenu(p, ui->noConflictTree);
                   });
}

void GeneralConflictsTab::clear()
{
  m_counts.clear();

  m_overwriteModel->clear();
  m_overwrittenModel->clear();
  m_noConflictModel->clear();

  ui->overwriteCount->display(0);
  ui->overwrittenCount->display(0);
  ui->noConflictCount->display(0);
}

void GeneralConflictsTab::saveState(Settings& s)
{
  s.geometry().saveState(&m_expanders.overwrite);
  s.geometry().saveState(&m_expanders.overwritten);
  s.geometry().saveState(&m_expanders.nonconflict);
  s.geometry().saveState(ui->overwriteTree->header());
  s.geometry().saveState(ui->noConflictTree->header());
  s.geometry().saveState(ui->overwrittenTree->header());
}

void GeneralConflictsTab::restoreState(const Settings& s)
{
  s.geometry().restoreState(&m_expanders.overwrite);
  s.geometry().restoreState(&m_expanders.overwritten);
  s.geometry().restoreState(&m_expanders.nonconflict);
  const std::pair<QTreeView*, bool> trees[] = {
      {ui->overwriteTree, s.geometry().restoreState(ui->overwriteTree->header())},
      {ui->noConflictTree, s.geometry().restoreState(ui->noConflictTree->header())},
      {ui->overwrittenTree, s.geometry().restoreState(ui->overwrittenTree->header())}};

  // the file is what the lists are about: it takes the width, and the mod
  // column keeps a share at the right (the name column was a hundred pixels
  // wide, the file names cut down to "...Ashes.log"). A width the user chose
  // stays, unless a saved layout would leave the file too little room.
  constexpr int ModColumn = 240, ModColumnMax = 400;
  for (const auto& [tree, restored] : trees) {
    QHeaderView* header = tree->header();
    header->setStretchLastSection(false);
    header->setSectionResizeMode(0, QHeaderView::Stretch);
    for (int column = 1; column < header->count(); ++column) {
      header->setSectionResizeMode(column, QHeaderView::Interactive);
      if (!restored || header->sectionSize(column) > ModColumnMax) {
        header->resizeSection(column, ModColumn);
      }
    }
  }
}

bool GeneralConflictsTab::update()
{
  MOBase::TimeThis tt("GeneralConflictsTab::update()");
  clear();

  if (m_tab->origin() != nullptr) {
    const auto rootPath = m_tab->mod().absolutePath();
    std::map<const DirectoryEntry*, bool> checkedDirs;

    for (const auto& file : m_tab->origin()->getFiles()) {
      // from MO2 a823d2a (#2148): skip hidden file conflicts
      if (isHiddenName(file->getName()) ||
          isHiddenDirectory(file->getParent(), checkedDirs)) {
        continue;
      }

      // careful: these two strings are moved into createXItem() below
      QString relativeName =
          QDir::fromNativeSeparators(ToQString(file->getRelativePath()));
      QString fileName = rootPath + relativeName;

      bool archive         = false;
      const int fileOrigin = file->getOrigin(archive);

      ++m_counts.numTotalFiles;

      const auto& alternatives = file->getAlternatives();

      if (fileOrigin == m_tab->origin()->getID()) {
        // current mod is primary origin, the winner
        (archive) ? ++m_counts.numTotalArchive : ++m_counts.numTotalLoose;

        if (!alternatives.empty()) {
          m_overwriteModel->add(
              createOverwriteItem(file->getIndex(), archive, std::move(fileName),
                                  std::move(relativeName), alternatives));

          ++m_counts.numOverwrite;
          if (archive) {
            ++m_counts.numOverwriteArchive;
          } else {
            ++m_counts.numOverwriteLoose;
          }
        } else {
          // otherwise, put the file in the noconflict tree
          m_noConflictModel->add(createNoConflictItem(
              file->getIndex(), archive, std::move(fileName), std::move(relativeName)));

          ++m_counts.numNonConflicting;
          if (archive) {
            ++m_counts.numNonConflictingArchive;
          } else {
            ++m_counts.numNonConflictingLoose;
          }
        }
      } else {
        auto currId     = m_tab->origin()->getID();
        auto currModAlt = std::find_if(alternatives.begin(), alternatives.end(),
                                       [&currId](auto const& alt) {
                                         return currId == alt.originID();
                                       });

        if (currModAlt == alternatives.end()) {
          log::error("Mod {} not found in the list of origins for file {}",
                     m_tab->origin()->getName(), fileName);
          continue;
        }

        bool currModFileArchive = currModAlt->isFromArchive();

        // MO2 Revamped: the item is this mod's copy, so its own archive flag
        // decides whether Hide/Open/Explore apply (the winner's said a file in a
        // BSA was loose, and the reverse)
        m_overwrittenModel->add(createOverwrittenItem(file->getIndex(), fileOrigin,
                                                      currModFileArchive,
                                                      std::move(fileName),
                                                      std::move(relativeName)));

        ++m_counts.numOverwritten;
        if (currModFileArchive) {
          ++m_counts.numOverwrittenArchive;
          ++m_counts.numTotalArchive;
        } else {
          ++m_counts.numOverwrittenLoose;
          ++m_counts.numTotalLoose;
        }
      }
    }

    m_overwriteModel->finished();
    m_overwrittenModel->finished();
    m_noConflictModel->finished();
  }

  updateUICounters();

  return (m_counts.numOverwrite > 0 || m_counts.numOverwritten > 0);
}

ConflictItem GeneralConflictsTab::createOverwriteItem(
    FileIndex index, bool archive, QString fileName, QString relativeName,
    const MOShared::AlternativesVector& alternatives)
{
  const auto& ds = *m_core.directoryStructure();
  std::wstring altString;

  for (const auto& alt : alternatives) {
    if (!altString.empty()) {
      altString += L", ";
    }

    altString += ds.getOriginByID(alt.originID()).getName();
  }

  auto origin = ToQString(ds.getOriginByID(alternatives.back().originID()).getName());

  return ConflictItem(ToQString(altString), std::move(relativeName), QString(), index,
                      std::move(fileName), true, std::move(origin), archive);
}

ConflictItem GeneralConflictsTab::createNoConflictItem(FileIndex index, bool archive,
                                                       QString fileName,
                                                       QString relativeName)
{
  return ConflictItem(QString(), std::move(relativeName), QString(), index,
                      std::move(fileName), false, QString(), archive);
}

ConflictItem GeneralConflictsTab::createOverwrittenItem(FileIndex index, int fileOrigin,
                                                        bool archive, QString fileName,
                                                        QString relativeName)
{
  const auto& ds                = *m_core.directoryStructure();
  const FilesOrigin& realOrigin = ds.getOriginByID(fileOrigin);

  QString after     = ToQString(realOrigin.getName());
  QString altOrigin = after;

  return ConflictItem(QString(), std::move(relativeName), std::move(after), index,
                      std::move(fileName), true, std::move(altOrigin), archive);
}

QString percent(int a, int b)
{
  if (b == 0) {
    return QString::number(0, 'f', 2);
  }
  return QString::number((((float)a / (float)b) * 100), 'f', 2);
}

void GeneralConflictsTab::updateUICounters()
{
  ui->overwriteCount->display(m_counts.numOverwrite);
  ui->overwrittenCount->display(m_counts.numOverwritten);
  ui->noConflictCount->display(m_counts.numNonConflicting);

  QString tooltipBase =
      tr("<table cellspacing=\"5\">"
         "<tr><th>Type</th><th>%1</th><th>Total</th><th>Percent</th></tr>"
         "<tr><td>Loose files:&emsp;</td>"
         "<td align=right>%2</td><td align=right>%3</td><td align=right>%4%</td></tr>"
         "<tr><td>Archive files:&emsp;</td>"
         "<td align=right>%5</td><td align=right>%6</td><td align=right>%7%</td></tr>"
         "<tr><td>Combined:&emsp;</td>"
         "<td align=right>%8</td><td align=right>%9</td><td align=right>%10%</td></tr>"
         "</table>");

  // a game without archives only has loose files to count
  const bool hasArchives = m_core.gameFeatures().gameFeature<DataArchives>() != nullptr;

  const auto tooltip = [&](const QString& name, int loose, int archive,
                           int all) -> QString {
    if (!hasArchives) {
      return tr("<table cellspacing=\"5\">"
                "<tr><th>Type</th><th>%1</th><th>Total</th><th>Percent</th></tr>"
                "<tr><td>Loose files:&emsp;</td>"
                "<td align=right>%2</td><td align=right>%3</td><td align=right>%4%</td></tr>"
                "</table>")
          .arg(name)
          .arg(loose)
          .arg(m_counts.numTotalLoose)
          .arg(percent(loose, m_counts.numTotalLoose));
    }

    return tooltipBase.arg(name)
        .arg(loose)
        .arg(m_counts.numTotalLoose)
        .arg(percent(loose, m_counts.numTotalLoose))
        .arg(archive)
        .arg(m_counts.numTotalArchive)
        .arg(percent(archive, m_counts.numTotalArchive))
        .arg(all)
        .arg(m_counts.numTotalFiles)
        .arg(percent(all, m_counts.numTotalFiles));
  };

  ui->overwriteCount->setToolTip(tooltip(tr("Winning"), m_counts.numOverwriteLoose,
                                         m_counts.numOverwriteArchive,
                                         m_counts.numOverwrite));
  ui->overwrittenCount->setToolTip(tooltip(tr("Losing"), m_counts.numOverwrittenLoose,
                                           m_counts.numOverwrittenArchive,
                                           m_counts.numOverwritten));
  ui->noConflictCount->setToolTip(
      tooltip(tr("Non conflicting"), m_counts.numNonConflictingLoose,
              m_counts.numNonConflictingArchive, m_counts.numNonConflicting));
}

AdvancedConflictsTab::AdvancedConflictsTab(ConflictsTab* tab, Ui::ModInfoDialog* pui,
                                           OrganizerCore& oc)
    : m_tab(tab), ui(pui), m_core(oc),
      m_model(new AdvancedConflictListModel(ui->conflictsAdvancedList))
{
  m_filter.setEdit(ui->conflictsAdvancedFilter);
  m_filter.setList(ui->conflictsAdvancedList);
  m_filter.setUseSourceSort(true);

  auto* tree = ui->conflictsAdvancedList;
  tree->setItemDelegate(new ConflictTipDelegate<QStyledItemDelegate>(tree));

  // left-elide the overwrites column so that the nearest are visible
  tree->setItemDelegateForColumn(0, new ConflictTipDelegate<ElideLeftDelegate>(tree));

  // left-elide the file column to see filenames
  tree->setItemDelegateForColumn(1, new ConflictTipDelegate<ElideLeftDelegate>(tree));

  // don't elide the overwritten by column so that the nearest are visible

  QObject::connect(ui->conflictsAdvancedShowNoConflict, &QCheckBox::clicked, [&] {
    update();
  });

  QObject::connect(ui->conflictsAdvancedShowAll, &QRadioButton::clicked, [&] {
    update();
  });

  QObject::connect(ui->conflictsAdvancedShowNearest, &QRadioButton::clicked, [&] {
    update();
  });

  QObject::connect(ui->conflictsAdvancedList, &QTreeView::activated, this,
                   [this](const QModelIndex& index) {
                     m_tab->activateItem(ui->conflictsAdvancedList, index);
                   });

  QObject::connect(ui->conflictsAdvancedList, &QTreeView::customContextMenuRequested,
                   [&](const QPoint& p) {
                     m_tab->showContextMenu(p, ui->conflictsAdvancedList);
                   });
}

void AdvancedConflictsTab::clear()
{
  m_model->clear();
}

void AdvancedConflictsTab::saveState(Settings& s)
{
  s.geometry().saveState(ui->conflictsAdvancedList->header());
  s.widgets().saveChecked(ui->conflictsAdvancedShowNoConflict);
  s.widgets().saveChecked(ui->conflictsAdvancedShowAll);
  s.widgets().saveChecked(ui->conflictsAdvancedShowNearest);
}

void AdvancedConflictsTab::restoreState(const Settings& s)
{
  const bool restored = s.geometry().restoreState(ui->conflictsAdvancedList->header());
  s.widgets().restoreChecked(ui->conflictsAdvancedShowNoConflict);
  s.widgets().restoreChecked(ui->conflictsAdvancedShowAll);
  s.widgets().restoreChecked(ui->conflictsAdvancedShowNearest);

  // same as the General lists: the file takes the width, the mods at its sides
  // keep a fixed share
  QHeaderView* header = ui->conflictsAdvancedList->header();
  header->setStretchLastSection(false);
  for (int column = 0; column < header->count(); ++column) {
    if (column == 1) {
      header->setSectionResizeMode(column, QHeaderView::Stretch);
    } else {
      header->setSectionResizeMode(column, QHeaderView::Interactive);
      // as in the General lists: a chosen width stays
      if (!restored || header->sectionSize(column) > 400) {
        header->resizeSection(column, 200);
      }
    }
  }
}

void AdvancedConflictsTab::update()
{
  clear();

  if (m_tab->origin() != nullptr) {
    const auto rootPath = m_tab->mod().absolutePath();

    const auto& files = m_tab->origin()->getFiles();
    m_model->reserve(files.size());
    std::map<const DirectoryEntry*, bool> checkedDirs;

    for (const auto& file : files) {
      // from MO2 a823d2a (#2148): skip hidden file conflicts
      if (isHiddenName(file->getName()) ||
          isHiddenDirectory(file->getParent(), checkedDirs)) {
        continue;
      }

      // careful: these two strings are moved into createItem() below
      QString relativeName =
          QDir::fromNativeSeparators(ToQString(file->getRelativePath()));
      QString fileName = rootPath + relativeName;

      bool archive             = false;
      const int fileOrigin     = file->getOrigin(archive);
      const auto& alternatives = file->getAlternatives();

      auto item = createItem(file->getIndex(), fileOrigin, archive, std::move(fileName),
                             std::move(relativeName), alternatives);

      if (item) {
        m_model->add(std::move(*item));
      }
    }

    m_model->finished();
  }
}

std::optional<ConflictItem>
AdvancedConflictsTab::createItem(FileIndex index, int fileOrigin, bool archive,
                                 QString fileName, QString relativeName,
                                 const MOShared::AlternativesVector& alternatives)
{
  const auto& ds = *m_core.directoryStructure();

  std::wstring before, after;

  auto currOrigin        = m_tab->origin();
  bool isCurrOrigArchive = archive;

  if (!alternatives.empty()) {
    const bool showAllAlts = ui->conflictsAdvancedShowAll->isChecked();

    if (currOrigin->getID() == fileOrigin) {
      // current origin is the active winner, all alternatives go in 'before'

      if (showAllAlts) {
        for (const auto& alt : alternatives) {
          const auto& altOrigin = ds.getOriginByID(alt.originID());
          if (!before.empty()) {
            before += L", ";
          }

          before += altOrigin.getName();
        }
      } else {
        // only add nearest, which is the last element of alternatives
        const auto& altOrigin = ds.getOriginByID(alternatives.back().originID());

        before += altOrigin.getName();
      }

    } else {
      // current mod is one of the alternatives, find its position

      auto currOrgId = currOrigin->getID();

      auto currModIter = std::find_if(alternatives.begin(), alternatives.end(),
                                      [&currOrgId](auto const& alt) {
                                        return currOrgId == alt.originID();
                                      });

      if (currModIter == alternatives.end()) {
        log::error("Mod {} not found in the list of origins for file {}",
                   currOrigin->getName(), fileName);
        return {};
      }

      isCurrOrigArchive = currModIter->isFromArchive();

      if (showAllAlts) {
        // fills 'before' and 'after' with all the alternatives that come
        // before and after the current mod, trusting the alternatives vector to be
        // already sorted correctly

        for (auto iter = alternatives.begin(); iter != alternatives.end(); iter++) {

          const auto& altOrigin = ds.getOriginByID(iter->originID());

          if (iter < currModIter) {
            // mod comes before current

            if (!before.empty()) {
              before += L", ";
            }

            before += altOrigin.getName();
          } else if (iter > currModIter) {
            // mod comes after current

            if (!after.empty()) {
              after += L", ";
            }

            after += altOrigin.getName();
          }
        }

        // also add the active winner origin (the one outside alternatives) to 'after'
        if (!after.empty()) {
          after += L", ";
        }
        after += ds.getOriginByID(fileOrigin).getName();

      } else {
        // only show nearest origins

        // before
        if (currModIter > alternatives.begin()) {
          auto previousOrigId = (currModIter - 1)->originID();
          before += ds.getOriginByID(previousOrigId).getName();
        }

        // after
        if (currModIter < (alternatives.end() - 1)) {
          auto followingOrigId = (currModIter + 1)->originID();
          after += ds.getOriginByID(followingOrigId).getName();
        } else {
          // current mod is last of alternatives, so closest to the active winner

          after += ds.getOriginByID(fileOrigin).getName();
        }
      }
    }
  }

  const bool hasAlts = !before.empty() || !after.empty();

  if (!hasAlts) {
    // if both before and after are empty, it means this file has no conflicts
    // at all, only display it if the user wants it
    if (!ui->conflictsAdvancedShowNoConflict->isChecked()) {
      return {};
    }
  }

  auto beforeQS = QString::fromStdWString(before);
  auto afterQS  = QString::fromStdWString(after);

  return ConflictItem(std::move(beforeQS), std::move(relativeName), std::move(afterQS),
                      index, std::move(fileName), hasAlts, QString(),
                      isCurrOrigArchive);
}
