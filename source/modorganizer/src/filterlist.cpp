#include "filterlist.h"
#include "fluenticons.h"
#include "categories.h"
#include "categoriesdialog.h"
#include "organizercore.h"
#include "plugincontainer.h"
#include "game_features.h"
#include <unmanagedmods.h>
#include "settings.h"
#include "settingsutilities.h"
#include "ui_mainwindow.h"
#include <QHash>
#include <QHeaderView>
#include <QScrollBar>
#include <QSettings>
#include <QTimer>
#include <utility.h>
#include <algorithm>
#include <vector>

using namespace MOBase;
using CriteriaType = ModListSortProxy::CriteriaType;
using Criteria     = ModListSortProxy::Criteria;

class FilterList::CriteriaItem : public QTreeWidgetItem
{

  static constexpr int IDRole   = Qt::UserRole;
  static constexpr int TypeRole = Qt::UserRole + 1;

public:
  static constexpr int StateRole = Qt::UserRole + 2;

  enum States
  {
    FirstState = 0,

    Inactive = FirstState,
    Active,
    Inverted,

    LastState = Inverted
  };

  CriteriaItem(FilterList* list, QString name, CriteriaType type, int id)
      : QTreeWidgetItem({"", name}), m_list(list), m_state(Inactive)
  {
    setTextAlignment(0, Qt::AlignCenter);
    setData(0, Qt::ToolTipRole,
            QStringLiteral("%1\n%2")
                .arg(name,
                     QObject::tr("Left-click cycles through off, include, and exclude. "
                                 "Right-click reverses; Space advances.")));
    setData(0, TypeRole, type);
    setData(0, IDRole, id);
    setData(0, Qt::DecorationRole, FluentIcons::icon(":/MO/gui/unchecked-checkbox"));
  }

  CriteriaType type() const
  {
    return static_cast<CriteriaType>(data(0, TypeRole).toInt());
  }

  int id() const { return data(0, IDRole).toInt(); }

  States state() const { return m_state; }

  static bool validState(const QVariant& value)
  {
    const auto text = value.toString();
    return text == QStringLiteral("0") || text == QStringLiteral("1") ||
           text == QStringLiteral("2");
  }

  // Neither translated labels nor row numbers identify a filter. The game
  // can also assign a content ID that coincides with a category ID.
  QString identity() const
  {
    const auto number = QString::number(id());
    switch (type()) {
    case ModListSortProxy::TypeSpecial:
      return QStringLiteral("special/") + number;
    case ModListSortProxy::TypeCategory:
      return QStringLiteral("category/") + number;
    case ModListSortProxy::TypeContent:
      return QStringLiteral("content/") + number;
    }
    return {};
  }

  static QHash<QString, States> savedSelection(const QVariantList& positions,
                                              const QStringList& rows)
  {
    // Older versions update only the positional list. Check the original
    // state of every row before trusting the accompanying identities.
    if (positions.size() != rows.size()) {
      return {};
    }
    QHash<QString, States> checked;
    for (qsizetype i = 0; i < rows.size(); ++i) {
      if (!validState(positions.at(i))) {
        return {};
      }
      const auto state = static_cast<States>(positions.at(i).toInt());
      const auto& row  = rows.at(i);
      if (state == Inactive && row == QStringLiteral("0")) {
        continue;
      }
      if (state == Inactive || !row.startsWith(QString::number(state) + QLatin1Char('/'))) {
        return {};
      }
      const auto key = row.mid(2);
      if (key.isEmpty() || checked.contains(key)) {
        return {};
      }
      checked.insert(key, state);
    }
    return checked;
  }

  void setState(States s)
  {
    if (m_state != s) {
      m_state = s;
      updateState();
    }
  }

  void nextState()
  {
    auto s = static_cast<States>(m_state + 1);
    if (s > LastState) {
      s = FirstState;
    }
    setState(s);
  }

  void previousState()
  {
    auto s = static_cast<States>(m_state - 1);
    if (s < FirstState) {
      s = LastState;
    }
    setState(s);
  }

  QVariant data(int column, int role) const
  {
    if (role == StateRole) {
      return m_state;
    }
    return QTreeWidgetItem::data(column, role);
  }

  void setData(int column, int role, const QVariant& value)
  {
    if (role == StateRole) {
      setState(static_cast<States>(value.toInt()));
    } else {
      QTreeWidgetItem::setData(column, role, value);
    }
  }

private:
  FilterList* m_list;
  States m_state;

  void updateState()
  {
    QIcon i;

    switch (m_state) {
    case Inactive: {
      i = FluentIcons::icon(":/MO/gui/unchecked-checkbox");
      break;
    }

    case Active: {
      i = FluentIcons::icon(":/MO/gui/checked-checkbox");
      break;
    }

    case Inverted: {
      i = FluentIcons::icon(":/MO/gui/indeterminate-checkbox");
      break;
    }
    }
    setData(0, Qt::DecorationRole, i);
  }
};

class CriteriaItemFilter : public QObject
{
public:
  using Callback = std::function<bool(QTreeWidgetItem*, int)>;

  CriteriaItemFilter(QTreeWidget* tree, Callback f)
      : QObject(tree), m_tree(tree), m_f(std::move(f))
  {}

  bool eventFilter(QObject* o, QEvent* e) override
  {
    // careful: this filter is installed on both the tree and the viewport
    //
    // no check is currently necessary because mouse events originate from the
    // viewport only and keyboard events from the tree only

    if (m_f) {
      if (e->type() == QEvent::MouseButtonPress ||
          e->type() == QEvent::MouseButtonDblClick) {
        if (handleMouse(static_cast<QMouseEvent*>(e))) {
          return true;
        }
      } else if (e->type() == QEvent::KeyPress) {
        if (handleKeyboard(static_cast<QKeyEvent*>(e))) {
          return true;
        }
      }
    }

    return QObject::eventFilter(o, e);
  }

private:
  QTreeWidget* m_tree;
  Callback m_f;

  bool handleMouse(QMouseEvent* e)
  {
    if (e->button() != Qt::LeftButton && e->button() != Qt::RightButton) {
      return false;
    }
    auto* item = m_tree->itemAt(e->pos());
    if (!item) {
      return false;
    }

    m_tree->setCurrentItem(item);

    const auto dir = (e->button() == Qt::LeftButton ? 1 : -1);

    return m_f(item, dir);
  }

  bool handleKeyboard(QKeyEvent* e)
  {
    if (e->key() == Qt::Key_Space) {
      auto* item = m_tree->currentItem();
      if (!item) {
        return false;
      }

      const auto shiftPressed = (e->modifiers() & Qt::ShiftModifier);
      const auto dir          = (shiftPressed ? -1 : 1);

      return m_f(item, dir);
    }

    return false;
  }
};

FilterList::FilterList(Ui::MainWindow* ui, OrganizerCore& core,
                       CategoryFactory& factory)
    : ui(ui), m_core(core), m_factory(factory)
{
  auto* eventFilter = new CriteriaItemFilter(ui->filters, [&](auto* item, int dir) {
    return cycleItem(item, dir);
  });

  ui->filters->installEventFilter(eventFilter);
  ui->filters->viewport()->installEventFilter(eventFilter);

  // The pane only lists categories currently in use. The first assignment
  // and the removal of the last one can both change its rows. ModList also
  // notifies changes to markers and flags, so compare only the affected rows.
  auto* mods = m_core.modList();
  connect(mods, &QAbstractItemModel::dataChanged, this,
          [this](const QModelIndex& first, const QModelIndex& last) {
            if (m_refreshQueued || first.column() > ModList::COL_CATEGORY ||
                last.column() < ModList::COL_CATEGORY) {
              return;
            }
            if (m_modCategories.size() != ModInfo::getNumMods()) {
              queueRefresh();
              return;
            }
            for (int row = first.row(); row >= 0 && row <= last.row() &&
                                        static_cast<size_t>(row) < m_modCategories.size();
                 ++row) {
              const auto mod = ModInfo::getByIndex(row);
              const auto& ids = mod->getCategories();
              const auto& previous = m_modCategories[row];
              if (!std::equal(ids.begin(), ids.end(), previous.begin(), previous.end())) {
                queueRefresh();
                return;
              }
            }
          });
  connect(mods, &QAbstractItemModel::modelReset, this, &FilterList::queueRefresh);
  connect(mods, &QAbstractItemModel::rowsInserted, this, &FilterList::queueRefresh);
  connect(mods, &QAbstractItemModel::rowsRemoved, this, &FilterList::queueRefresh);
  connect(&factory, &CategoryFactory::categoriesSaved, this, &FilterList::queueRefresh);

  // the same as the button under the mod list
  connect(ui->filtersClear, &QPushButton::clicked, [&] {
    this->ui->modFilterEdit->clear();
    clearSelection();
  });
  connect(ui->filtersEdit, &QPushButton::clicked, [&] {
    editCategories();
  });
  connect(ui->filtersAnd, &QCheckBox::toggled, [&] {
    onOptionsChanged();
  });
  connect(ui->filtersOr, &QCheckBox::toggled, [&] {
    onOptionsChanged();
  });

  ui->filtersClear->setText(tr("Clear filters"));
  ui->filtersClear->setToolTip(tr("Remove every active filter and clear the search."));
  ui->filtersEdit->setText(tr("Manage categories"));
  ui->filtersEdit->setToolTip(
      tr("Create, rename, organize, and map categories for this game."));
  ui->filtersAnd->setText(tr("All"));
  ui->filtersAnd->setToolTip(tr("Show mods that match every active filter."));
  ui->filtersOr->setText(tr("Any"));
  ui->filtersOr->setToolTip(
      tr("Show mods that match at least one active filter."));

  connect(ui->filtersSeparators, qOverload<int>(&QComboBox::currentIndexChanged), [&] {
    onOptionsChanged();
  });

  ui->filters->header()->setMinimumSectionSize(0);
  // The first column contains a full checkbox-state icon. Leave enough room
  // for the icon and its padding so it cannot collide with the filter text.
  ui->filters->header()->setSectionResizeMode(0, QHeaderView::Fixed);
  ui->filters->header()->setSectionResizeMode(1, QHeaderView::Stretch);
  ui->filters->setIndentation(0);
  ui->filters->header()->resizeSection(0, 32);

  ui->filtersSeparators->addItem(tr("Follow filters"),
                                 ModListSortProxy::SeparatorFilter);
  ui->filtersSeparators->setItemData(
      0, tr("Show separators only when they match the active filters."),
      Qt::ToolTipRole);
  ui->filtersSeparators->addItem(tr("Always show separators"),
                                 ModListSortProxy::SeparatorShow);
  ui->filtersSeparators->setItemData(
      1, tr("Keep separators visible even when they do not match the filters."),
      Qt::ToolTipRole);
  ui->filtersSeparators->addItem(tr("Always hide separators"),
                                 ModListSortProxy::SeparatorHide);
  ui->filtersSeparators->setItemData(
      2, tr("Hide all separators from the mod list."), Qt::ToolTipRole);
}

void FilterList::restoreState(const Settings& s)
{
  s.widgets().restoreIndex(ui->filtersSeparators);
  s.widgets().restoreChecked(ui->filtersAnd);
  s.widgets().restoreChecked(ui->filtersOr);

  if (m_core.settings().interface().saveFilters()) {
    const QSettings ini(s.filename(), QSettings::IniFormat);
    const auto key = QStringLiteral("Widgets/") + indexSettingName(ui->filters);
    const auto rowsKey = key + QStringLiteral("_criteria_v1");
    const auto positions = ini.value(key).toList();
    if (!ini.contains(rowsKey)) {
      // Old INIs have no identities. Keep the existing equal-length check.
      if (std::all_of(positions.begin(), positions.end(), CriteriaItem::validState)) {
        s.widgets().restoreTreeCheckState(ui->filters, CriteriaItem::StateRole);
      }
    } else {
      const auto saved =
          CriteriaItem::savedSelection(positions, ini.value(rowsKey).toStringList());
      for (int i = 0; i < ui->filters->topLevelItemCount(); ++i) {
        if (auto* item = dynamic_cast<CriteriaItem*>(ui->filters->topLevelItem(i))) {
          item->setState(saved.value(item->identity(), CriteriaItem::Inactive));
        }
      }
    }
  }
  checkCriteria();
}

void FilterList::saveState(Settings& s) const
{
  // Keep the original list readable by older versions. The filter tree is
  // flat. Each companion row is either "0" or e.g. "2/category/31".
  s.widgets().saveTreeCheckState(ui->filters, CriteriaItem::StateRole);
  QStringList rows;
  rows.reserve(ui->filters->topLevelItemCount());
  for (int i = 0; i < ui->filters->topLevelItemCount(); ++i) {
    const auto* item = dynamic_cast<CriteriaItem*>(ui->filters->topLevelItem(i));
    if (item && item->state() != CriteriaItem::Inactive) {
      rows.append(QString::number(item->state()) + QLatin1Char('/') + item->identity());
    } else {
      rows.append(QStringLiteral("0"));
    }
  }
  const auto key = QStringLiteral("Widgets/") + indexSettingName(ui->filters);
  s.setInstanceValue(key + QStringLiteral("_criteria_v1"), rows);
  s.widgets().saveChecked(ui->filtersAnd);
  s.widgets().saveChecked(ui->filtersOr);
  s.widgets().saveIndex(ui->filtersSeparators);
}

QTreeWidgetItem* FilterList::addCriteriaItem(QTreeWidgetItem* root, const QString& name,
                                             int categoryID, CriteriaType type)
{
  auto* item = new CriteriaItem(this, name, type, categoryID);

  // For now list all categories flatly without nestling them as there is
  // no way to espand nodes in the filter view since clicking changes state.
  ui->filters->addTopLevelItem(item);

  return item;
}

void FilterList::addContentCriteria()
{
  m_core.modDataContents().forEachContent(
      [this](auto const& content) {
        addCriteriaItem(nullptr,
                        tr("Contains %1").arg(content.name()),
                        content.id(), ModListSortProxy::TypeContent);
      },
      true);
}

void FilterList::addCategoryCriteria(const std::set<int>& categoriesUsed)
{
  // Order the used categories once. A newly added child may not yet be
  // reflected in its parent's cached hasChildren() flag.
  std::vector<unsigned int> indices;
  for (unsigned int i = 1; i < m_factory.numCategories(); ++i) {
    const int id = m_factory.getCategoryID(i);
    if (categoriesUsed.count(id) && m_factory.getCategoryIndex(id) == static_cast<int>(i)) {
      indices.push_back(i);
    }
  }
  std::stable_sort(indices.begin(), indices.end(), [this](unsigned int a, unsigned int b) {
    return QString::localeAwareCompare(m_factory.getCategoryName(a),
                                       m_factory.getCategoryName(b)) < 0;
  });
  QHash<int, std::vector<unsigned int>> children;
  for (const auto i : indices) {
    const int parent = m_factory.getParentID(i);
    children[categoriesUsed.count(parent) ? parent : 0].push_back(i);
  }
  std::set<int> listed;
  const auto add = [&](unsigned int index) {
    const int id = m_factory.getCategoryID(index);
    if (!listed.insert(id).second) {
      return false;
    }
    addCriteriaItem(nullptr, m_factory.getCategoryName(index), id,
                    ModListSortProxy::TypeCategory);
    return true;
  };
  // List each child after its parent, with missing parents treated as roots.
  const auto& roots = children[0];
  std::vector<unsigned int> pending(roots.rbegin(), roots.rend());
  while (!pending.empty()) {
    const auto index = pending.back();
    pending.pop_back();
    if (add(index)) {
      const auto it = children.constFind(m_factory.getCategoryID(index));
      if (it != children.cend()) {
        pending.insert(pending.end(), it->rbegin(), it->rend());
      }
    }
  }
  // Categories linked in a cycle have no root. Keep them accessible once.
  for (const auto i : indices) {
    add(i);
  }
}

void FilterList::addSpecialCriteria(int type)
{
  const auto sc = static_cast<CategoryFactory::SpecialCategories>(type);

  addCriteriaItem(nullptr, m_factory.getSpecialCategoryName(sc), type,
                  ModListSortProxy::TypeSpecial);
}

void FilterList::queueRefresh()
{
  // Do not change filters from inside ModList::notifyChange. One bulk
  // assignment can also issue a notification for each selected mod.
  if (!m_refreshQueued) {
    m_refreshQueued = true;
    QTimer::singleShot(0, this, [this] {
      if (m_refreshQueued) {
        refresh();
      }
    });
  }
}

void FilterList::refresh()
{
  const bool categoriesChanged = m_refreshQueued;
  m_refreshQueued = false;
  const auto oldSelection = selectedCriteria();
  const auto* current = dynamic_cast<CriteriaItem*>(ui->filters->currentItem());
  const QString currentKey = current ? current->identity() : QString();
  const int scroll = ui->filters->verticalScrollBar()->value();

  ui->filters->clear();

  using F = CategoryFactory;
  addSpecialCriteria(F::Checked);
  addSpecialCriteria(F::UpdateAvailable);
  addSpecialCriteria(F::Backup);
  // tells managed mods from unmanaged ones (DLCs, loose plugins), which a game
  // without that feature doesn't have
  if (m_core.pluginContainer().gameFeatures().gameFeature<MOBase::UnmanagedMods>()) {
    addSpecialCriteria(F::Managed);
  }
  addSpecialCriteria(F::HasCategory);
  addSpecialCriteria(F::Conflict);
  addSpecialCriteria(F::HasHiddenFiles);
  addSpecialCriteria(F::Endorsed);
  addSpecialCriteria(F::Tracked);
  addSpecialCriteria(F::HasNexusID);
  addSpecialCriteria(F::HasGameData);

  addContentCriteria();

  std::set<int> categoriesUsed;
  m_modCategories.resize(ModInfo::getNumMods());
  for (unsigned int modIdx = 0; modIdx < m_modCategories.size(); ++modIdx) {
    ModInfo::Ptr modInfo = ModInfo::getByIndex(modIdx);
    const auto& ids = modInfo->getCategories();
    m_modCategories[modIdx].assign(ids.begin(), ids.end());
    for (int categoryID : ids) {
      int currentID = categoryID;
      std::set<int> cycleTest;
      // also add parents so they show up in the tree
      // MO2 Revamped: up to one that is gone (categories.dat can still name it);
      // asking for its parent threw, and no category was listed at all
      while (currentID != 0 && m_factory.categoryExists(currentID)) {
        categoriesUsed.insert(currentID);
        if (!cycleTest.insert(currentID).second) {
          log::warn("cycle in categories: {}", SetJoin(cycleTest, ", "));
          break;
        }
        currentID = m_factory.getParentID(m_factory.getCategoryIndex(currentID));
      }
    }
  }

  addCategoryCriteria(categoriesUsed);
  setSelection(oldSelection);
  if (!currentKey.isEmpty()) {
    for (int i = 0; i < ui->filters->topLevelItemCount(); ++i) {
      auto* item = dynamic_cast<CriteriaItem*>(ui->filters->topLevelItem(i));
      if (item && item->identity() == currentKey) {
        ui->filters->setCurrentItem(item);
        break;
      }
    }
  }
  ui->filters->verticalScrollBar()->setValue(scroll);

  // A selected ID may have been renamed, reparented or removed.
  if (categoriesChanged || selectedCriteria() != oldSelection) {
    checkCriteria();
  }
}

void FilterList::setSelection(const std::vector<Criteria>& criteria)
{
  for (int i = 0; i < ui->filters->topLevelItemCount(); ++i) {
    auto* item = dynamic_cast<CriteriaItem*>(ui->filters->topLevelItem(i));
    if (!item) {
      continue;
    }

    bool found = false;

    for (auto&& c : criteria) {
      if (item->type() == c.type && item->id() == c.id) {
        item->setState(c.inverse ? CriteriaItem::Inverted : CriteriaItem::Active);
        found = true;
        break;
      }
    }

    if (!found) {
      item->setState(CriteriaItem::Inactive);
    }
  }
}

void FilterList::select(const std::vector<Criteria>& criteria)
{
  setSelection(criteria);
  checkCriteria();
}

void FilterList::clearSelection()
{
  for (int i = 0; i < ui->filters->topLevelItemCount(); ++i) {
    auto* ci = dynamic_cast<CriteriaItem*>(ui->filters->topLevelItem(i));
    if (!ci) {
      continue;
    }

    ci->setState(CriteriaItem::Inactive);
  }

  checkCriteria();
}

bool FilterList::cycleItem(QTreeWidgetItem* item, int direction)
{
  auto* ci = dynamic_cast<CriteriaItem*>(item);
  if (!ci) {
    return false;
  }

  if (direction > 0) {
    ci->nextState();
  } else if (direction < 0) {
    ci->previousState();
  } else {
    return false;  // cov-exclude: the event filter only passes 1 or -1
  }

  checkCriteria();
  return true;
}

std::vector<ModListSortProxy::Criteria> FilterList::selectedCriteria() const
{
  std::vector<Criteria> criteria;

  for (int i = 0; i < ui->filters->topLevelItemCount(); ++i) {
    const auto* ci = dynamic_cast<CriteriaItem*>(ui->filters->topLevelItem(i));
    if (!ci) {
      continue;
    }

    if (ci->state() != CriteriaItem::Inactive) {
      criteria.push_back(
          {ci->type(), ci->id(), (ci->state() == CriteriaItem::Inverted)});
    }
  }

  return criteria;
}

void FilterList::checkCriteria()
{
  emit criteriaChanged(selectedCriteria());
}

void FilterList::editCategories()
{
  CategoriesDialog dialog(qApp->activeWindow());

  if (dialog.exec() == QDialog::Accepted) {
    dialog.commitChanges();
    refresh();
  }
}

void FilterList::onOptionsChanged()
{
  const auto mode = ui->filtersAnd->isChecked() ? ModListSortProxy::FilterAnd
                                                : ModListSortProxy::FilterOr;

  const auto separators = static_cast<ModListSortProxy::SeparatorsMode>(
      ui->filtersSeparators->currentData().toInt());

  emit optionsChanged(mode, separators);
}
