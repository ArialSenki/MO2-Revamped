#include "modinfodialogcategories.h"
#include "categories.h"
#include "modinfo.h"
#include "ui_modinfodialog.h"
#include <QSignalBlocker>
#include <QTreeWidgetItemIterator>

#include <algorithm>
#include <vector>

CategoriesTab::CategoriesTab(ModInfoDialogTabContext cx)
    : ModInfoDialogTab(std::move(cx))
{
  connect(ui->categories, &QTreeWidget::itemChanged, [&](auto* item, int col) {
    onCategoryChanged(item, col);
  });

  connect(ui->primaryCategories,
          static_cast<void (QComboBox::*)(int)>(&QComboBox::currentIndexChanged),
          [&](int index) {
            onPrimaryChanged(index);
          });
}

void CategoriesTab::clear()
{
  ui->categories->clear();
  ui->primaryCategories->clear();
  setHasData(false);
}

void CategoriesTab::update()
{
  clear();

  add(CategoryFactory::instance(), mod().getCategories(),
      ui->categories->invisibleRootItem(), 0);

  // Auto-assignment and the context menu can select a child on its own.
  // Expand after insertion, when Qt has attached the items to the tree.
  for (QTreeWidgetItemIterator it(ui->categories, QTreeWidgetItemIterator::Checked);
       *it; ++it) {
    for (auto* parent = (*it)->parent(); parent; parent = parent->parent()) {
      parent->setExpanded(true);
    }
  }
  updatePrimary();
}

bool CategoriesTab::canHandleSeparators() const
{
  return true;
}

bool CategoriesTab::usesOriginFiles() const
{
  return false;
}

void CategoriesTab::add(const CategoryFactory& factory,
                        const std::set<int>& enabledCategories, QTreeWidgetItem* root,
                        int rootLevel)
{
  // MO2 Revamped: from A to Z, not in the order of categories.dat
  std::vector<int> indices;
  for (int i = 0; i < static_cast<int>(factory.numCategories()); ++i) {
    // As in the filters, keep a category with a deleted parent reachable.
    const int parent = factory.getParentID(i);
    if (parent == rootLevel || (rootLevel == 0 && !factory.categoryExists(parent))) {
      indices.push_back(i);
    }
  }
  // "None", the first one, stays first
  const bool none = !indices.empty() && factory.getCategoryID(indices.front()) == 0;
  std::stable_sort(indices.begin() + (none ? 1 : 0), indices.end(), [&](int a, int b) {
    return factory.getCategoryDisplayName(a).localeAwareCompare(
               factory.getCategoryDisplayName(b)) < 0;
  });

  for (const int i : indices) {
    int categoryID = factory.getCategoryID(i);

    QTreeWidgetItem* newItem =
        new QTreeWidgetItem(QStringList(factory.getCategoryDisplayName(i)));

    newItem->setFlags(newItem->flags() | Qt::ItemIsUserCheckable);

    newItem->setCheckState(0,
                           enabledCategories.find(categoryID) != enabledCategories.end()
                               ? Qt::Checked
                               : Qt::Unchecked);

    newItem->setData(0, Qt::UserRole, categoryID);

    if (factory.hasChildren(i)) {
      add(factory, enabledCategories, newItem, categoryID);
    }

    root->addChild(newItem);
  }
}

void CategoriesTab::updatePrimary()
{
  // Display the stored primary without modifying the mod just by opening it.
  {
    QSignalBlocker blocker(ui->primaryCategories);
    ui->primaryCategories->clear();
    addChecked(ui->categories->invisibleRootItem());
    const int index = ui->primaryCategories->findData(mod().primaryCategory());
    if (index >= 0) {
      ui->primaryCategories->setCurrentIndex(index);
    }
  }
  setHasData(ui->primaryCategories->count() > 0);
}

void CategoriesTab::addChecked(QTreeWidgetItem* tree)
{
  for (int i = 0; i < tree->childCount(); ++i) {
    QTreeWidgetItem* child = tree->child(i);
    if (child->checkState(0) == Qt::Checked) {
      ui->primaryCategories->addItem(child->text(0), child->data(0, Qt::UserRole));
    }
    addChecked(child);
  }
}

void CategoriesTab::save(QTreeWidgetItem* currentNode)
{
  for (int i = 0; i < currentNode->childCount(); ++i) {
    QTreeWidgetItem* childNode = currentNode->child(i);

    mod().setCategory(childNode->data(0, Qt::UserRole).toInt(),
                      childNode->checkState(0));

    save(childNode);
  }
}

void CategoriesTab::onCategoryChanged(QTreeWidgetItem* item, int)
{
  // Explicitly checking a child still checks its parents. Removing a
  // standalone child must not assign unrelated parent categories.
  if (item->checkState(0) == Qt::Checked) {
    QSignalBlocker blocker(ui->categories);
    auto* parent = item->parent();
    while (parent && (parent->flags() & Qt::ItemIsUserCheckable) &&
           parent->checkState(0) == Qt::Unchecked) {
      parent->setCheckState(0, Qt::Checked);
      parent = parent->parent();
    }
  }

  updatePrimary();
  // Only edits can elect a replacement when the old primary is absent.
  if (ui->primaryCategories->currentIndex() >= 0 &&
      ui->primaryCategories->currentData().toInt() != mod().primaryCategory()) {
    onPrimaryChanged(ui->primaryCategories->currentIndex());
  }
  save(ui->categories->invisibleRootItem());
}

void CategoriesTab::onPrimaryChanged(int index)
{
  if (index != -1) {
    mod().setPrimaryCategory(ui->primaryCategories->itemData(index).toInt());
  }
}
