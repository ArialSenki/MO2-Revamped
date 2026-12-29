#include "pluginlistview.h"
#include "../../revamped/wine/qtstartup.h"

#include <QMimeData>
#include <QScrollBar>
#include <QPainter>
#include <QStyle>
#include <QStyledItemDelegate>
#include <QHeaderView>
#include <QResizeEvent>
#include <QTimer>
#include <QUrl>

#include <algorithm>
#include <memory>

#include <report.h>
#include <widgetutility.h>

#include "copyeventfilter.h"
#include "fluenticons.h"
#include "genericicondelegate.h"
#include "mainwindow.h"
#include "modelutils.h"
#include "modlistview.h"
#include "modlistviewactions.h"
#include "organizercore.h"
#include "pluginlistcontextmenu.h"
#include "pluginlistsortproxy.h"
#include "ui_mainwindow.h"

namespace
{
// the theme styles every row, and a styled row ignores the option's background:
// the plugins of the selected mod are tinted here, as the mod list does
class PluginRowDelegate : public QStyledItemDelegate
{
public:
  using QStyledItemDelegate::QStyledItemDelegate;

  void paint(QPainter* painter, const QStyleOptionViewItem& option,
             const QModelIndex& index) const override
  {
    QStyleOptionViewItem opt(option);
    const QColor color = index.data(Qt::BackgroundRole).value<QColor>();
    if (color.isValid()) {
      painter->fillRect(opt.rect,
                        (opt.state & QStyle::State_Selected)
                            ? color.lighter(ModListView::SelectedLighter)
                        : (opt.state & QStyle::State_MouseOver)
                            ? color.lighter(ModListView::HoverLighter)
                            : color);
      opt.state &= ~(QStyle::State_MouseOver | QStyle::State_Selected);
    }
    QStyledItemDelegate::paint(painter, opt, index);
  }
};
}  // namespace

using namespace MOBase;

PluginListView::PluginListView(QWidget* parent)
    : QTreeView(parent), m_sortProxy(nullptr),
      m_Scrollbar(new ViewMarkingScrollBar(this, Qt::BackgroundRole)),
      m_didUpdateMasterList(false)
{
  setVerticalScrollBar(m_Scrollbar);
  MOBase::setCustomizableColumns(this);
  header()->setTextElideMode(Qt::ElideRight);
  installEventFilter(new CopyEventFilter(this));
}

int PluginListView::sortColumn() const
{
  return m_sortProxy ? m_sortProxy->sortColumn() : -1;
}

QModelIndex PluginListView::indexModelToView(const QModelIndex& index) const
{
  return MOShared::indexModelToView(index, this);
}

QModelIndexList PluginListView::indexModelToView(const QModelIndexList& index) const
{
  return MOShared::indexModelToView(index, this);
}

QModelIndex PluginListView::indexViewToModel(const QModelIndex& index) const
{
  return MOShared::indexViewToModel(index, m_core->pluginList());
}

QModelIndexList PluginListView::indexViewToModel(const QModelIndexList& index) const
{
  return MOShared::indexViewToModel(index, m_core->pluginList());
}

void PluginListView::updatePluginCount()
{
  int activeMasterCount       = 0;
  int activeMediumMasterCount = 0;
  int activeLightMasterCount  = 0;
  int activeRegularCount      = 0;
  int masterCount             = 0;
  int mediumMasterCount       = 0;
  int lightMasterCount        = 0;
  int regularCount            = 0;
  int activeVisibleCount      = 0;

  PluginList* list = m_core->pluginList();

  for (int row = 0; row < list->rowCount(); ++row) {
    const QString& plugin = list->getName(row);
    const bool active = list->isEnabled(row);
    const bool visible = m_sortProxy->filterMatchesPlugin(plugin);
    if (list->isMediumFlagged(plugin)) {
      mediumMasterCount++;
      activeMediumMasterCount += active;
      activeVisibleCount += visible && active;
    } else if (list->hasLightExtension(plugin) || list->isLightFlagged(plugin)) {
      lightMasterCount++;
      activeLightMasterCount += active;
      activeVisibleCount += visible && active;
    } else if (list->hasMasterExtension(plugin) || list->isMasterFlagged(plugin)) {
      masterCount++;
      activeMasterCount += active;
      activeVisibleCount += visible && active;
    } else {
      regularCount++;
      activeRegularCount += active;
      activeVisibleCount += visible && active;
    }
  }

  int activeCount = activeMasterCount + activeMediumMasterCount +
                    activeLightMasterCount + activeRegularCount;
  int totalCount = masterCount + mediumMasterCount + lightMasterCount + regularCount;

  ui.counter->display(activeVisibleCount);
  ui.counter->updateGeometry();
  ui.counter->setToolTip(
      tr("<table cellspacing=\"6\">"
         "<tr><th>Type</th><th>Active      </th><th>Total</th></tr>"
         "<tr><td>All plugins:</td><td align=right>%1    </td><td "
         "align=right>%2</td></tr>"
         "<tr><td>ESMs:</td><td align=right>%3    </td><td align=right>%4</td></tr>"
         "<tr><td>ESPs:</td><td align=right>%7    </td><td align=right>%8</td></tr>"
         "<tr><td>ESMs+ESPs:</td><td align=right>%9    </td><td "
         "align=right>%10</td></tr>"
         "<tr><td>ESHs:</td><td align=right>%11   </td><td align=right>%12</td></tr>"
         "<tr><td>ESLs:</td><td align=right>%5    </td><td align=right>%6</td></tr>"
         "</table>")
          .arg(activeCount)
          .arg(totalCount)
          .arg(activeMasterCount)
          .arg(masterCount)
          .arg(activeLightMasterCount)
          .arg(lightMasterCount)
          .arg(activeRegularCount)
          .arg(regularCount)
          .arg(activeMasterCount + activeRegularCount)
          .arg(masterCount + regularCount)
          .arg(activeMediumMasterCount)
          .arg(mediumMasterCount));
}

void PluginListView::showEvent(QShowEvent* event)
{
  QTreeView::showEvent(event);
  queueFit();
  // updateFilter() does nothing unless the text or the options changed
  if (m_sortProxy != nullptr && ui.filter != nullptr) {
    m_sortProxy->updateFilter(ui.filter->text());
  }
}

void PluginListView::resizeEvent(QResizeEvent* event)
{
  QTreeView::resizeEvent(event);
  queueFit();
}

void PluginListView::queueFit()
{
  // after the header has laid itself out (a new width, a restored layout)
  if (!m_fitQueued) {
    m_fitQueued = true;
    QTimer::singleShot(0, this, [this] {
      m_fitQueued = false;
      fitColumnsToWidth();
    });
  }
}

void PluginListView::fitColumnsToWidth()
{
  QHeaderView* h = header();
  const bool wine = mo2r::wine::nativeWine();
  if (h == nullptr || h->count() < 2 ||
      (h->sectionResizeMode(0) != QHeaderView::Stretch &&
       !(wine && h->sectionResizeMode(0) == QHeaderView::Fixed))) {
    return;
  }

  // a saved width from another language can cut a column's title: once per start,
  // when the list is first seen, such a column gets the room its title needs
  if (!m_titlesFitted && isVisible()) {
    m_titlesFitted = true;
    for (int i = 1; i < h->count(); ++i) {
      if (!h->isSectionHidden(i) && h->sectionSize(i) < h->sectionSizeHint(i)) {
        h->resizeSection(i, h->sectionSizeHint(i));
      }
    }
  }

  const int available = viewport()->width();
  // the names need room for most plugin names, not the whole list
  const int nameWanted = std::max(wine ? 176 : 160, available * (wine ? 40 : 45) / 100);
  // Qt's sectionSizeHint can exclude the QSS insets and the active sort
  // indicator. Reserve both before giving the remaining space to filenames.
  const auto minimum = [h, wine](int column) {
    if (!wine) return 72;
    const auto text = h->model()->headerData(column, Qt::Horizontal).toString();
    QFont font = h->font();
    font.setWeight(QFont::DemiBold);
    const int arrow = h->isSortIndicatorShown() && h->sortIndicatorSection() == column ? 16 : 0;
    return std::clamp(QFontMetrics(font).horizontalAdvance(text) + 24 + arrow, 68, 112);
  };
  int others           = 0;
  for (int i = 1; i < h->count(); ++i) {
    if (!h->isSectionHidden(i)) {
      if (wine && h->sectionSize(i) < minimum(i)) {
        h->resizeSection(i, minimum(i));
      }
      others += h->sectionSize(i);
    }
  }
  int missing = nameWanted - (available - others);
  if (missing <= 0) {
    if (wine && h->sectionResizeMode(0) == QHeaderView::Fixed) {
      h->setSectionResizeMode(0, QHeaderView::Stretch);
    }
    return;
  }

  // each column gives back what it has beyond its title and its contents
  for (int i = 1; i < h->count() && missing > 0; ++i) {
    if (h->isSectionHidden(i)) {
      continue;
    }
    const int content = std::max(h->sectionSizeHint(i), sizeHintForColumn(i)) + 8;
    const int least = wine ? std::max(minimum(i), content) : content;
    const int spare = h->sectionSize(i) - least;
    if (spare > 0) {
      const int give = std::min(spare, missing);
      h->resizeSection(i, h->sectionSize(i) - give);
      missing -= give;
    }
  }

  // still short of names (long titles in some languages): the titles end in "…",
  // the icons and numbers under them stay whole
  for (int i = 1; i < h->count() && missing > 0; ++i) {
    if (h->isSectionHidden(i)) {
      continue;
    }
    const int give =
        std::min(h->sectionSize(i) - std::max(minimum(i), sizeHintForColumn(i) + 8), missing);
    if (give > 0) {
      h->resizeSection(i, h->sectionSize(i) - give);
      missing -= give;
    }
  }

  if (wine && !h->isSectionHidden(0)) {
    // Stretch ignores the requested width once the pane is very narrow.
    // Keep the switch and filename legible, with horizontal scrolling for
    // the metadata instead of hiding any of the user's chosen columns.
    constexpr int minName = 176;
    const auto mode = nameWanted - missing < minName ? QHeaderView::Fixed
                                                      : QHeaderView::Stretch;
    if (h->sectionResizeMode(0) != mode) h->setSectionResizeMode(0, mode);
    if (mode == QHeaderView::Fixed && h->sectionSize(0) != minName) {
      h->resizeSection(0, minName);
    }
  }
}

void PluginListView::onFilterChanged(const QString& filter)
{
    // Fluent: the theme draws an accent edge around a filtered list
  const bool active = !filter.isEmpty();
  if (property("filterActive").toBool() != active) {
    setProperty("filterActive", active);
    style()->unpolish(this);
    style()->polish(this);
    update();
  }

  updatePluginCount();
}

void PluginListView::onSortButtonClicked()
{
  const bool offline = m_core->settings().network().offlineMode();

  auto r = QMessageBox::No;

  if (offline) {
    r = QMessageBox::question(topLevelWidget(), tr("Sorting plugins"),
                              tr("Sort the plugins with LOOT? The current order will "
                                 "be replaced.") +
                                  "\r\n\r\n" +
                                  tr("Note: You are currently in offline mode and LOOT "
                                     "will not update the master list."),
                              QMessageBox::Yes | QMessageBox::No);
  } else {
    r = QMessageBox::question(topLevelWidget(), tr("Sorting plugins"),
                              tr("Sort the plugins with LOOT? The current order will "
                                 "be replaced."),
                              QMessageBox::Yes | QMessageBox::No);
  }

  if (r != QMessageBox::Yes) {
    return;
  }

  m_core->savePluginList();

  topLevelWidget()->setEnabled(false);
  Guard g([=]() {
    topLevelWidget()->setEnabled(true);
  });

  // don't try to update the master list in offline mode
  const bool didUpdateMasterList = offline ? true : m_didUpdateMasterList;

  if (runLoot(topLevelWidget(), *m_core, didUpdateMasterList)) {
    // don't assume the master list was updated in offline mode
    if (!offline) {
      m_didUpdateMasterList = true;
    }

    m_core->refreshESPList(false);
    m_core->savePluginList();
  }
}

std::pair<QModelIndex, QModelIndexList> PluginListView::selected() const
{
  return {indexViewToModel(currentIndex()),
          indexViewToModel(selectionModel()->selectedRows())};
}

void PluginListView::setSelected(const QModelIndex& current,
                                 const QModelIndexList& selected)
{
  // Ctrl+click can leave focus on a deselected plugin. Restoring focus
  // through QTreeView::setCurrentIndex would silently select it again.
  selectionModel()->setCurrentIndex(indexModelToView(current), QItemSelectionModel::NoUpdate);
  // MO2 Revamped: one selection change for all of them; one per row made the
  // mod list highlight run once per plugin (quadratic on a big selection)
  QItemSelection selection;
  for (auto idx : selected) {
    const QModelIndex view = indexModelToView(idx);
    if (view.isValid()) {
      selection.select(view, view);
    }
  }
  selectionModel()->select(selection, QItemSelectionModel::ClearAndSelect |
                                         QItemSelectionModel::Rows);
}

void PluginListView::setup(OrganizerCore& core, MainWindow* mw, Ui::MainWindow* mwui)
{
  m_core       = &core;
  ui           = {mwui->activePluginsCounter, mwui->espFilterEdit};
  m_modActions = &mwui->modList->actions();

  m_sortProxy = new PluginListSortProxy(&core);
  m_sortProxy->setSourceModel(core.pluginList());
  setModel(m_sortProxy);

  sortByColumn(PluginList::COL_PRIORITY, Qt::AscendingOrder);
  setItemDelegate(new PluginRowDelegate(this));
  // a restored layout or a column the user widened: the name keeps its room
  connect(header(), &QHeaderView::sectionResized, this, [this] { queueFit(); });
  if (mo2r::wine::nativeWine()) {
    setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    connect(header(), &QHeaderView::sortIndicatorChanged, this, [this] { queueFit(); });
  }
  setItemDelegateForColumn(PluginList::COL_FLAGS, new GenericIconDelegate(this));

  // counter
  connect(core.pluginList(), &PluginList::writePluginsList, this, [=] {
    updatePluginCount();
  });
  connect(core.pluginList(), &PluginList::esplist_changed, this, [=] {
    updatePluginCount();
  });

  // sort
  connect(mwui->sortButton, &QPushButton::clicked, [=] {
    onSortButtonClicked();
  });

  // filter
  connect(ui.filter, &QLineEdit::textChanged, m_sortProxy,
          &PluginListSortProxy::updateFilter);
  connect(ui.filter, &QLineEdit::textChanged, this, &PluginListView::onFilterChanged);

  // a forced refresh resets the model, which drops the selection: keep it by
  // plugin name across the reset, and the scroll position with it
  auto* plugins = core.pluginList();
  auto keptSelection = std::make_shared<std::pair<QString, QStringList>>();
  auto keptScroll    = std::make_shared<int>(0);
  connect(plugins, &QAbstractItemModel::modelAboutToBeReset, this,
          [this, plugins, keptSelection, keptScroll] {
            keptSelection->first.clear();
            keptSelection->second.clear();
            const QModelIndex current = indexViewToModel(currentIndex());
            if (current.isValid()) {
              keptSelection->first = plugins->getName(current.row());
            }
            for (const auto& idx : indexViewToModel(selectionModel()->selectedRows())) {
              keptSelection->second.append(plugins->getName(idx.row()));
            }
            *keptScroll = verticalScrollBar()->value();
          });
  connect(plugins, &QAbstractItemModel::modelReset, this,
          [this, plugins, keptSelection, keptScroll] {
            const auto current = plugins->indicesForNames({keptSelection->first});
            const auto selected = plugins->indicesForNames(keptSelection->second);
            if (!current.isEmpty() || !selected.isEmpty()) {
              setSelected(current.isEmpty() ? QModelIndex() : current.front(), selected);
            }
            verticalScrollBar()->setValue(*keptScroll);
          });

  // highligth mod list when selected
  connect(selectionModel(), &QItemSelectionModel::selectionChanged,
          [=](auto&& selected) {
            std::vector<unsigned int> pluginIndices;
            for (auto& idx : indexViewToModel(selectionModel()->selectedRows())) {
              pluginIndices.push_back(idx.row());
            }
            mwui->modList->setHighlightedMods(pluginIndices);
          });

  // using a lambda here to avoid storing the mod list actions
  connect(this, &QTreeView::customContextMenuRequested, [=](auto&& pos) {
    onCustomContextMenuRequested(pos);
  });
  connect(this, &QTreeView::doubleClicked, [=](auto&& index) {
    onDoubleClicked(index);
  });
}

void PluginListView::setBackupActions(std::function<void()> create,
                                      std::function<void()> restore)
{
  m_createBackup  = std::move(create);
  m_restoreBackup = std::move(restore);
}

void PluginListView::onCustomContextMenuRequested(const QPoint& pos)
{
  try {
    PluginListContextMenu menu(indexViewToModel(indexAt(pos)), *m_core, this);
    connect(&menu, &PluginListContextMenu::openModInformation, [=](auto&& modIndex) {
      m_modActions->displayModInformation(modIndex);
    });

    // upstream had these as buttons over the list; the Mods menu has them too
    if (m_createBackup && m_restoreBackup) {
      menu.addSeparator();
      QMenu* backups = menu.addMenu(tr("Plugin order backups"));
      backups->addAction(tr("Create plugin order backup"), this, [this] {
        m_createBackup();
      });
      backups->addAction(tr("Restore plugin order backup…"), this, [this] {
        m_restoreBackup();
      });
    }

    menu.exec(viewport()->mapToGlobal(pos));
  } catch (const std::exception& e) {
    reportError(tr("Exception: %1").arg(e.what()));
  } catch (...) {
    reportError(tr("Unknown exception"));
  }
}

void PluginListView::onDoubleClicked(const QModelIndex& index)
{
  if (!index.isValid()) {
    return;
  }

  if (m_core->pluginList()->timeElapsedSinceLastChecked() <=
      QApplication::doubleClickInterval()) {
    // don't interpret double click if we only just checked a plugin
    return;
  }

  try {
    {
      // the plugin double-clicked, whichever column; MO2 Revamped: not the
      // selection, which Ctrl's first click had just toggled
      QModelIndex idx  = index.siblingAtColumn(PluginList::COL_NAME);
      QString fileName = idx.data().toString();

      if (ModInfo::getIndex(m_core->pluginList()->origin(fileName)) == UINT_MAX) {
        return;
      }

      auto modIndex        = ModInfo::getIndex(m_core->pluginList()->origin(fileName));
      ModInfo::Ptr modInfo = ModInfo::getByIndex(modIndex);

      if (modInfo->isRegular() || modInfo->isOverwrite()) {

        Qt::KeyboardModifiers modifiers = QApplication::queryKeyboardModifiers();
        if (modifiers.testFlag(Qt::ControlModifier)) {
          m_modActions->openExplorer({m_core->modList()->index(modIndex, 0)});
        } else {
          m_modActions->displayModInformation(
              ModInfo::getIndex(m_core->pluginList()->origin(fileName)));
        }

        // workaround to cancel the editor that might have opened because of
        // selection-click
        closePersistentEditor(index);
      }
    }
  } catch (const std::exception& e) {
    reportError(e.what());
  }
}

bool PluginListView::moveSelection(int key)
{
  auto [cindex, sourceRows] = selected();

  int offset = key == Qt::Key_Up ? -1 : 1;
  if (m_sortProxy->sortOrder() == Qt::DescendingOrder) {
    offset = -offset;
  }

  m_core->pluginList()->shiftPluginsPriority(sourceRows, offset);

  // reset the selection and the index
  setSelected(cindex, sourceRows);

  return true;
}

bool PluginListView::toggleSelectionState()
{
  if (!selectionModel()->hasSelection()) {
    return true;
  }
  m_core->pluginList()->toggleState(indexViewToModel(selectionModel()->selectedRows()));
  return true;
}

bool PluginListView::event(QEvent* event)
{
  if (event->type() == QEvent::KeyPress) {
    QKeyEvent* keyEvent = static_cast<QKeyEvent*>(event);

    if ((keyEvent->modifiers() & ~Qt::KeypadModifier) == Qt::ControlModifier &&
        (keyEvent->key() == Qt::Key_Return || keyEvent->key() == Qt::Key_Enter)) {
      // Ctrl+click can leave the current cell outside the selected row.
      const auto rows = selectionModel()->selectedRows(PluginList::COL_NAME);
      if (rows.size() == 1) {
        const QString fileName = rows.front().data().toString();
        const auto modIndex = ModInfo::getIndex(m_core->pluginList()->origin(fileName));
        if (modIndex == UINT_MAX) {
          return false;
        }

        const auto mod = m_core->modList()->index(modIndex, 0);
        if (mod.isValid()) {
          m_modActions->openExplorer({mod});
        }
        return true;
      }
    } else if (keyEvent->modifiers() == Qt::ControlModifier &&
               (sortColumn() == PluginList::COL_PRIORITY ||
                sortColumn() == PluginList::COL_MODINDEX) &&
               (keyEvent->key() == Qt::Key_Up || keyEvent->key() == Qt::Key_Down)) {
      return moveSelection(keyEvent->key());
    } else if (keyEvent->key() == Qt::Key_Space &&
               (keyEvent->modifiers() & ~Qt::KeypadModifier) == Qt::NoModifier) {
      // Alt+Space is the window menu
      return toggleSelectionState();
    }
    return QTreeView::event(event);
  }
  return QTreeView::event(event);
}
