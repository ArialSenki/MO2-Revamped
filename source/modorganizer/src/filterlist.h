#ifndef MODORGANIZER_CATEGORIESLIST_INCLUDED
#define MODORGANIZER_CATEGORIESLIST_INCLUDED

#include "modlistsortproxy.h"
#include <QTreeWidgetItem>
#include <set>
#include <vector>

namespace Ui
{
class MainWindow;
};
class CategoryFactory;
class Settings;
class OrganizerCore;

class FilterList : public QObject
{
  Q_OBJECT;

public:
  FilterList(Ui::MainWindow* ui, OrganizerCore& organizer, CategoryFactory& factory);

  void restoreState(const Settings& s);
  void saveState(Settings& s) const;

  void setSelection(const std::vector<ModListSortProxy::Criteria>& criteria);
  void clearSelection();
  // like setSelection(), and applies the criteria to the mod list
  void select(const std::vector<ModListSortProxy::Criteria>& criteria);
  void refresh();

signals:
  void criteriaChanged(std::vector<ModListSortProxy::Criteria> criteria);
  void optionsChanged(ModListSortProxy::FilterMode mode,
                      ModListSortProxy::SeparatorsMode sep);

private:
  class CriteriaItem;

  Ui::MainWindow* ui;
  OrganizerCore& m_core;
  CategoryFactory& m_factory;
  std::vector<std::vector<int>> m_modCategories;
  bool m_refreshQueued = false;

  void onItemActivated(QTreeWidgetItem* item);
  void onOptionsChanged();
  void queueRefresh();

  void editCategories();
  void checkCriteria();
  std::vector<ModListSortProxy::Criteria> selectedCriteria() const;
  bool cycleItem(QTreeWidgetItem* item, int direction);

  QTreeWidgetItem* addCriteriaItem(QTreeWidgetItem* root, const QString& name,
                                   int categoryID, ModListSortProxy::CriteriaType type);

  void addContentCriteria();
  void addCategoryCriteria(const std::set<int>& categoriesUsed);
  void addSpecialCriteria(int type);
};

#endif  // MODORGANIZER_CATEGORIESLIST_INCLUDED
