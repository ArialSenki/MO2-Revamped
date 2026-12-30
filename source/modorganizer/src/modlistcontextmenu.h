#ifndef MODLISTCONTEXTMENU_H
#define MODLISTCONTEXTMENU_H

#include <vector>
#include <functional>

#include <QMenu>
#include <QModelIndex>
#include <QTreeView>

#include "modinfo.h"

class CategoryFactory;
class ModListView;
class ModListViewActions;
class OrganizerCore;

class ModListGlobalContextMenu : public QMenu
{
  Q_OBJECT
public:
  ModListGlobalContextMenu(OrganizerCore& core, ModListView* view,
                           QWidget* parent = nullptr);
  ModListGlobalContextMenu(OrganizerCore& core, ModListView* view,
                           QWidget* parent,
                           std::function<void()> profileBackupRemoval);
  ModListGlobalContextMenu(OrganizerCore& core, ModListView* view,
                           QWidget* parent,
                           std::function<void()> profileBackupCreation,
                           std::function<void()> profileBackupRestoration,
                           std::function<void()> profileBackupRemoval);
  ModListGlobalContextMenu(OrganizerCore& core, ModListView* view,
                           QWidget* parent,
                           std::function<void()> profileBackupCreation,
                           std::function<void()> profileBackupRestoration,
                           std::function<void()> profileBackupRemoval,
                           std::function<void()> loadOrderBackupCreation,
                           std::function<void()> loadOrderBackupRestoration,
                           std::function<void()> loadOrderBackupRemoval);

protected:
  friend class ModListContextMenu;

  // populate the menu
  void populate(OrganizerCore& core, ModListView* view, const QModelIndex& index);

  // install, create an empty mod or a separator next to the given mod
  static void addInsertActions(QMenu* menu, ModListView* view, ModInfo::Ptr info,
                               const QModelIndex& index,
                               std::function<bool()> stillSelected = {});
  static void addInstallAction(QMenu* menu, ModListView* view);
  static void addMaintenanceActions(QMenu* menu, ModListView* view);

  // creates a "All mods" context menu for the given index (can be invalid).
  ModListGlobalContextMenu(OrganizerCore& core, ModListView* view,
                           const QModelIndex& index, QWidget* parent = nullptr);
  ModListGlobalContextMenu(OrganizerCore& core, ModListView* view,
                           const QModelIndex& index, QWidget* parent,
                           std::function<void()> profileBackupRemoval);
  ModListGlobalContextMenu(OrganizerCore& core, ModListView* view,
                           const QModelIndex& index, QWidget* parent,
                           std::function<void()> profileBackupCreation,
                           std::function<void()> profileBackupRestoration,
                           std::function<void()> profileBackupRemoval);
  ModListGlobalContextMenu(OrganizerCore& core, ModListView* view,
                           const QModelIndex& index, QWidget* parent,
                           std::function<void()> profileBackupCreation,
                           std::function<void()> profileBackupRestoration,
                           std::function<void()> profileBackupRemoval,
                           std::function<void()> loadOrderBackupCreation,
                           std::function<void()> loadOrderBackupRestoration,
                           std::function<void()> loadOrderBackupRemoval);

private:
  std::function<void()> m_ProfileBackupCreation;
  std::function<void()> m_ProfileBackupRestoration;
  std::function<void()> m_ProfileBackupRemoval;
  std::function<void()> m_LoadOrderBackupCreation;
  std::function<void()> m_LoadOrderBackupRestoration;
  std::function<void()> m_LoadOrderBackupRemoval;
};

class ModListChangeCategoryMenu : public QMenu
{
  Q_OBJECT
public:
  ModListChangeCategoryMenu(CategoryFactory* categories, ModInfo::Ptr mod,
                            QMenu* parent = nullptr);

  // return a list of pair <category id, enabled> from the menu
  //
  std::vector<std::pair<int, bool>> categories() const;

private:
  // populate the tree with the category, using the enabled/disabled state from the
  // given mod
  //
  bool populate(QMenu* menu, CategoryFactory* categories, ModInfo::Ptr mod,
                int targetId = 0);

  // internal implementation of categories() for recursion
  //
  std::vector<std::pair<int, bool>> categories(const QMenu* menu) const;
};

class ModListPrimaryCategoryMenu : public QMenu
{
  Q_OBJECT
public:
  ModListPrimaryCategoryMenu(CategoryFactory* categories, ModInfo::Ptr mod,
                             QMenu* parent = nullptr);

  // return the selected primary category
  //
  int primaryCategory() const;

private:
  // populate the categories
  //
  void populate(const CategoryFactory* categories, ModInfo::Ptr mod);
};

class ModListContextMenu : public QMenu
{
  Q_OBJECT

public:
  // creates a new context menu, the given index is the one for the click and should be
  // valid
  //
  ModListContextMenu(const QModelIndex& index, OrganizerCore& core,
                     CategoryFactory* categories, ModListView* modListView);

  static void populateAllModsMenu(QMenu* menu, ModListView* view);
  static void populateAddToListMenu(QMenu* menu, ModListView* view);

private:
  // adds the "Send to... " context menu
  //
  void addSendToContextMenu();

  // adds the categories menu (change/primary)
  //
  QModelIndexList categoryTargets() const;
  void addCategoryContextMenus(ModInfo::Ptr mod);

  // add actions/menus to this menu for each type of mod
  //
  void addOverwriteActions(ModInfo::Ptr mod);
  void addSeparatorActions(ModInfo::Ptr mod);
  void addForeignActions(ModInfo::Ptr mod);
  void addBackupActions(ModInfo::Ptr mod);
  void addRegularActions(ModInfo::Ptr mod);

  // shared pieces of the per-type menus
  void addEnableActions();
  void addVisitActions(ModInfo::Ptr mod);
  void addColorActions(ModInfo::Ptr mod);
  void addFolderActions(ModInfo::Ptr mod);
  void addNexusMenu(ModInfo::Ptr mod);

  // the mods inside the selected separators, by name
  QStringList modsUnderSelectedSeparators() const;

  // the mod's archive in the downloads folder, empty without one
  QString downloadPath(ModInfo::Ptr mod) const;

  OrganizerCore& m_core;
  CategoryFactory* m_categories;
  QModelIndex m_index;
  QModelIndexList m_selected;
  ModListView* m_view;
  ModListViewActions& m_actions;  // shortcut for m_view->actions()

  // the type's remove command, added last
  QAction* m_remove = nullptr;
};

#endif
