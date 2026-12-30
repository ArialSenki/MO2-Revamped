// MO2 Revamped: tests for the filter pane (filterlist.cpp) (not shipped): which filters it
// lists (the special ones, the contents, the categories the mods use, those whose parent is
// gone or that loop), ticking them with the mouse and Space, selecting and clearing, Manage
// categories, the options, and what is saved and restored. The real categories and settings on
// files in the temp folder; the mods, the core and the categories window are stand-ins
// (filterlist_fakes.h; fixtures\filterlist). Offscreen.
// Build and run: coverage.ps1 -Only organizer -OnlyTests filterlist_test
#include "filterlist.h"

#include "categories.h"
#include "instancemanager.h"
#include "selfupdater.h"
#include "settings.h"
#include "testkit.h"
#include "testlog.h"
#include "ui_mainwindow.h"

#include <QApplication>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLocale>
#include <QMouseEvent>
#include <QScopeGuard>
#include <QSettings>
#include <QTest>
#include <QVBoxLayout>

#include <memory>

// what settings.cpp and the env sources ask of the rest of the program
void setExceptionHandlers() {}

InstanceManager::InstanceManager() {}

InstanceManager& InstanceManager::singleton()
{
  static InstanceManager manager;
  return manager;
}

QString InstanceManager::globalInstancesRootPath() const
{
  return {};
}

#include "no_current_instance.inc"

UpdateChannel SelfUpdater::buildChannel()
{
  return UpdateChannel::Stable;
}

namespace
{
using Criteria = ModListSortProxy::Criteria;
using P        = ModListSortProxy;
using F        = CategoryFactory;

constexpr int StateRole = Qt::UserRole + 2;
constexpr int Off       = 0;
constexpr int Include   = 1;
constexpr int Exclude   = 2;

QString g_root;

const QByteArray Categories =
    "1|Armour|0\n"
    "2|Power Armour|1\n"
    "3|Weapons|0\n"
    "4|Unused|0\n"
    "5|Lost child|99\n"
    "6|Grandchild|5\n";

void loadCategories(const QByteArray& file = Categories)
{
  kit::write(g_root + "/categories.dat", file);
  CategoryFactory::instance().loadCategories();
}

// one mod per set of categories
void mods(std::initializer_list<std::set<int>> categories)
{
  ModInfo::all.clear();
  for (const auto& c : categories) {
    auto mod        = ModInfo::Ptr::create();
    mod->categories = c;
    ModInfo::all.push_back(mod);
  }
}

// the filter pane as the main window has it
struct Pane
{
  QWidget window;
  Ui::MainWindow ui;
  Settings settings;
  OrganizerCore core;
  std::unique_ptr<FilterList> list;
  std::vector<std::vector<Criteria>> criteria;
  std::vector<std::pair<P::FilterMode, P::SeparatorsMode>> options;

  explicit Pane(const QString& ini = "pane.ini") : settings(g_root + "/" + ini)
  {
    core.m_settings = &settings;
    window.setObjectName("MainWindow");
    auto* layout = new QVBoxLayout(&window);
    ui.filters   = new QTreeWidget(&window);
    ui.filters->setObjectName("filters");
    ui.filters->setColumnCount(2);
    ui.filtersClear      = new QPushButton(&window);
    ui.filtersEdit       = new QPushButton(&window);
    ui.filtersAnd        = new QRadioButton(&window);
    ui.filtersOr         = new QRadioButton(&window);
    ui.filtersSeparators = new QComboBox(&window);
    ui.modFilterEdit     = new QLineEdit(&window);
    ui.filtersAnd->setObjectName("filtersAnd");
    ui.filtersOr->setObjectName("filtersOr");
    ui.filtersSeparators->setObjectName("filtersSeparators");
    ui.filtersAnd->setChecked(true);
    layout->addWidget(ui.filters, 1);
    for (QWidget* w : std::initializer_list<QWidget*>{
             ui.filtersClear, ui.filtersEdit, ui.filtersAnd, ui.filtersOr,
             ui.filtersSeparators, ui.modFilterEdit}) {
      layout->addWidget(w);
    }
    window.resize(300, 900);

    list = std::make_unique<FilterList>(&ui, core, CategoryFactory::instance());
    QObject::connect(list.get(), &FilterList::criteriaChanged,
                     [this](std::vector<Criteria> c) {
                       criteria.push_back(c);
                     });
    QObject::connect(list.get(), &FilterList::optionsChanged,
                     [this](P::FilterMode mode, P::SeparatorsMode separators) {
                       options.push_back({mode, separators});
                     });
  }
  ~Pane() { list.reset(); }

  QStringList names() const
  {
    QStringList out;
    for (int i = 0; i < ui.filters->topLevelItemCount(); ++i) {
      out << ui.filters->topLevelItem(i)->text(1);
    }
    return out;
  }
  QTreeWidgetItem* item(const QString& name) const
  {
    for (int i = 0; i < ui.filters->topLevelItemCount(); ++i) {
      if (ui.filters->topLevelItem(i)->text(1) == name) {
        return ui.filters->topLevelItem(i);
      }
    }
    return nullptr;
  }
  int state(const QString& name) const
  {
    QTreeWidgetItem* i = item(name);
    return i != nullptr ? i->data(0, StateRole).toInt() : -1;
  }
  void press(const QPoint& at, Qt::MouseButton button,
             QEvent::Type type = QEvent::MouseButtonPress)
  {
    QWidget* viewport = ui.filters->viewport();
    QMouseEvent e(type, at, viewport->mapToGlobal(at), button, button, Qt::NoModifier);
    QApplication::sendEvent(viewport, &e);
  }
  void press(const QString& name, Qt::MouseButton button,
             QEvent::Type type = QEvent::MouseButtonPress)
  {
    QTreeWidgetItem* i = item(name);
    kit::check(i != nullptr, "the filter is listed", __LINE__);
    if (i != nullptr) {
      press(ui.filters->visualItemRect(i).center(), button, type);
    }
  }
};

const QStringList Special{"Active",
                          "Update available",
                          "Has backup",
                          "Managed",
                          "Has category",
                          "Conflicted",
                          "Has hidden files",
                          "Endorsed",
                          "Tracked on Nexus",
                          "Has Nexus ID",
                          "Has valid game data"};

void testSetup()
{
  Pane p;
  CHECK(p.ui.filtersClear->text() == "Clear filters");
  CHECK(p.ui.filtersClear->toolTip().contains("clear the search"));
  CHECK(p.ui.filtersEdit->text() == "Manage categories");
  CHECK(!p.ui.filtersEdit->toolTip().isEmpty());
  CHECK(p.ui.filtersAnd->text() == "All" && p.ui.filtersOr->text() == "Any");
  CHECK(!p.ui.filtersAnd->toolTip().isEmpty() && !p.ui.filtersOr->toolTip().isEmpty());
  CHECK(p.ui.filtersSeparators->count() == 3);
  CHECK(p.ui.filtersSeparators->itemText(0) == "Follow filters");
  CHECK(p.ui.filtersSeparators->itemText(1) == "Always show separators");
  CHECK(p.ui.filtersSeparators->itemText(2) == "Always hide separators");
  for (int i = 0; i < 3; ++i) {
    CHECK(p.ui.filtersSeparators->itemData(i).toInt() == i);
    CHECK(!p.ui.filtersSeparators->itemData(i, Qt::ToolTipRole).toString().isEmpty());
  }
  CHECK(p.ui.filters->header()->sectionSize(0) == 32);
  CHECK(p.ui.filters->indentation() == 0);
  CHECK(p.ui.filters->topLevelItemCount() == 0);
}

void testListed()
{
  loadCategories();
  mods({{2}, {3}, {}});
  Pane p;
  p.core.contents.contents = {{1, "plugins"}, {2, "meshes"}};
  p.list->refresh();
  // the categories the mods use, and their parents, children after their parent
  CHECK(p.names() == Special + QStringList{"Contains plugins", "Contains meshes",
                                           "Armour", "Power Armour", "Weapons"});
  CHECK(p.core.contents.filterOnly);
  CHECK(p.item("Active")->toolTip(0).startsWith("Active\nLeft-click cycles"));
  CHECK(p.state("Active") == Off);
  CHECK(p.criteria.empty());

  // a game without unmanaged mods has no Managed filter
  p.core.plugins.features.unmanaged = false;
  p.list->refresh();
  CHECK(!p.names().contains("Managed"));
  CHECK(p.names().contains("Has category"));
}

void testMissingParent()
{
  // categories.dat can name a parent that is gone (the Categories window shows such a
  // category as a top one); a mod can keep a category that is gone
  loadCategories();
  mods({{6, 3}, {1234}});
  Pane p;
  bool threw = false;
  try {
    p.list->refresh();
  } catch (const std::exception& e) {
    threw = true;
    std::printf("refresh threw: %s\n", e.what());
  }
  CHECK(!threw);
  // in alphabetical order, each child after its parent
  CHECK(p.names() == Special + QStringList{"Lost child", "Grandchild", "Weapons"});
}

void testLoop()
{
  kit::logLines().clear();
  loadCategories("3|Weapons|0\n7|Loop A|8\n8|Loop B|7\n");
  CHECK(kit::logHas("cycle in category: 7"));
  mods({{8}, {3}});
  Pane p;
  p.list->refresh();
  CHECK(p.names().contains("Weapons"));
  CHECK(p.names().count("Loop A") == 1 && p.names().count("Loop B") == 1);
  CHECK(p.names().indexOf("Loop A") < p.names().indexOf("Loop B"));
}

void testLiveCategories()
{
  loadCategories("9|Gameplay|0\n48|Overhauls|9\n17|UI|0\n");
  mods({{}, {}});
  Pane p;
  p.list->refresh();
  CHECK(!p.item("UI") && !p.item("Overhauls"));
  p.ui.filters->setCurrentItem(p.item("Has category"));

  // The two mods gain their first category in the same assignment batch.
  ModInfo::all[0]->categories = {17};
  p.core.list.notifyChange(0, 0);
  ModInfo::all[1]->categories = {17};
  p.core.list.notifyChange(1, 1);
  CHECK(!p.item("UI") && p.criteria.empty());
  QCoreApplication::processEvents();
  CHECK(p.item("UI") && p.criteria.size() == 1);
  CHECK(p.ui.filters->currentItem() == p.item("Has category"));

  p.list->select({{P::TypeCategory, 17, true}});
  const auto changes = p.criteria.size();
  // Marker changes notify the whole row too. They must not rebuild the pane.
  p.core.list.notifyChange(0, 1);
  QCoreApplication::processEvents();
  CHECK(p.criteria.size() == changes && p.state("UI") == Exclude);

  ModInfo::all[0]->categories = {48};
  p.core.list.notifyChange(0, 0);
  QCoreApplication::processEvents();
  CHECK(p.names() == Special + QStringList{"Gameplay", "Overhauls", "UI"});
  CHECK(p.state("UI") == Exclude);
  ModInfo::all[1]->categories.clear();
  p.core.list.notifyChange(1, 1);
  QCoreApplication::processEvents();
  CHECK(!p.item("UI") && !p.criteria.empty() && p.criteria.back().empty());

  // A new child must be listed immediately, before reloading categories.dat.
  const int child = F::instance().addCategory("Tweaks", {}, 48);
  ModInfo::all[1]->categories.insert(child);
  p.core.list.notifyChange(1, 1);
  QCoreApplication::processEvents();
  CHECK(p.names() == Special + QStringList{"Gameplay", "Overhauls", "Tweaks"});
  p.list->select({{P::TypeCategory, 48, false}});
  const auto beforeRename = p.criteria.size();
  loadCategories("9|Gameplay|0\n48|Reworks|9\n");
  F::instance().saveCategories();
  QCoreApplication::processEvents();
  CHECK(p.state("Reworks") == Include && !p.item("Overhauls"));
  CHECK(p.criteria.size() == beforeRename + 1);

  mods({{}});
  p.core.list.removeRow(1);
  QCoreApplication::processEvents();
  CHECK(p.names() == Special && p.criteria.back().empty());
  mods({{}, {48}});
  p.core.list.insertRow(1);
  QCoreApplication::processEvents();
  CHECK(p.item("Gameplay") && p.item("Reworks"));
  mods({});
  p.core.list.clear();
  QCoreApplication::processEvents();
  CHECK(p.names() == Special);
}

void testClicks()
{
  loadCategories();
  mods({{3}});
  Pane p;
  p.list->refresh();
  p.window.show();
  QCoreApplication::processEvents();

  // Scrolling or using a mouse's side buttons must not invert a filter.
  p.press("Active", Qt::MiddleButton);
  p.press("Active", Qt::BackButton);
  CHECK(p.state("Active") == Off && p.criteria.empty());

  // left: off, include, exclude, off
  p.press("Active", Qt::LeftButton);
  CHECK(p.state("Active") == Include);
  CHECK(p.ui.filters->currentItem() == p.item("Active"));
  CHECK(p.criteria.size() == 1 &&
        p.criteria.back() == std::vector<Criteria>{{P::TypeSpecial, F::Checked, false}});
  p.press("Active", Qt::LeftButton);
  CHECK(p.state("Active") == Exclude);
  CHECK(p.criteria.back() == std::vector<Criteria>{{P::TypeSpecial, F::Checked, true}});
  p.press("Active", Qt::LeftButton);
  CHECK(p.state("Active") == Off);
  CHECK(p.criteria.back().empty());

  // right: the other way round
  p.press("Weapons", Qt::RightButton);
  CHECK(p.state("Weapons") == Exclude);
  CHECK(p.criteria.back() == std::vector<Criteria>{{P::TypeCategory, 3, true}});
  p.press("Weapons", Qt::RightButton);
  CHECK(p.state("Weapons") == Include);
  p.press("Weapons", Qt::RightButton);
  CHECK(p.state("Weapons") == Off);

  // a double click's second press is one more step
  p.press("Active", Qt::LeftButton, QEvent::MouseButtonDblClick);
  CHECK(p.state("Active") == Include);

  // below the last filter there is nothing to tick
  const size_t before = p.criteria.size();
  p.press(QPoint(40, p.ui.filters->viewport()->height() - 3), Qt::LeftButton);
  CHECK(p.criteria.size() == before);

  // Space steps forward, with Shift back
  p.ui.filters->setCurrentItem(p.item("Weapons"));
  QTest::keyClick(p.ui.filters, Qt::Key_Space);
  CHECK(p.state("Weapons") == Include);
  CHECK(p.criteria.back() == std::vector<Criteria>{{P::TypeSpecial, F::Checked, false},
                                                   {P::TypeCategory, 3, false}});
  QTest::keyClick(p.ui.filters, Qt::Key_Space, Qt::ShiftModifier);
  QTest::keyClick(p.ui.filters, Qt::Key_Space, Qt::ShiftModifier);
  CHECK(p.state("Weapons") == Exclude);

  // other keys move about without ticking
  const size_t kept = p.criteria.size();
  QTest::keyClick(p.ui.filters, Qt::Key_Up);
  CHECK(p.ui.filters->currentItem() != p.item("Weapons"));
  p.ui.filters->setCurrentItem(nullptr);
  QTest::keyClick(p.ui.filters, Qt::Key_Space);
  CHECK(p.criteria.size() == kept);

  // the state is the item's data, which restoring a saved list writes
  const QModelIndex first = p.ui.filters->model()->index(0, 0);
  p.ui.filters->model()->setData(first, Exclude, StateRole);
  CHECK(p.state("Active") == Exclude);
  CHECK(first.data(StateRole).toInt() == Exclude);

  // a row that isn't a filter is left alone
  auto* other = new QTreeWidgetItem(QStringList{"", "other"});
  p.ui.filters->addTopLevelItem(other);
  QCoreApplication::processEvents();
  const size_t count = p.criteria.size();
  p.press("other", Qt::LeftButton);
  CHECK(p.criteria.size() == count);
  p.list->clearSelection();
  CHECK(p.criteria.back().empty());
  p.list->setSelection({{P::TypeSpecial, F::Checked, false}});
  CHECK(p.state("Active") == Include);
}

void testSelect()
{
  loadCategories();
  mods({{3}});
  Pane p;
  p.list->refresh();

  p.list->setSelection({{P::TypeSpecial, F::Checked, false}});
  CHECK(p.state("Active") == Include && p.criteria.empty());

  p.list->select({{P::TypeSpecial, F::Backup, false},
                  {P::TypeCategory, 3, true},
                  {P::TypeContent, 99, false}});
  CHECK(p.state("Active") == Off);
  CHECK(p.state("Has backup") == Include);
  CHECK(p.state("Weapons") == Exclude);
  CHECK(p.criteria.size() == 1 &&
        p.criteria.back() == std::vector<Criteria>{{P::TypeSpecial, F::Backup, false},
                                                   {P::TypeCategory, 3, true}});

  // listing again keeps the ticks and says nothing
  p.list->refresh();
  CHECK(p.state("Has backup") == Include && p.state("Weapons") == Exclude);
  CHECK(p.criteria.size() == 1);

  // a ticked filter that went away is no longer applied
  mods({});
  p.list->refresh();
  CHECK(p.state("Weapons") == -1);
  CHECK(p.criteria.size() == 2 &&
        p.criteria.back() ==
            std::vector<Criteria>{{P::TypeSpecial, F::Backup, false}});

  // Clear filters empties the search too
  p.ui.modFilterEdit->setText("search");
  p.ui.filtersClear->click();
  CHECK(p.ui.modFilterEdit->text().isEmpty());
  CHECK(p.state("Has backup") == Off);
  CHECK(p.criteria.size() == 3 && p.criteria.back().empty());
}

void testManageCategories()
{
  loadCategories();
  mods({{3}});
  Pane p;
  p.list->refresh();
  p.window.show();
  p.window.activateWindow();
  QCoreApplication::processEvents();
  const QStringList listed = p.names();

  CategoriesDialog::shown   = 0;
  CategoriesDialog::commits = 0;
  CategoriesDialog::answer  = QDialog::Rejected;
  CategoriesDialog::onCommit = [] {
    const int id = CategoryFactory::instance().addCategory("Added", {}, 0);
    ModInfo::all.front()->categories.insert(id);
  };
  p.ui.filtersEdit->click();
  CHECK(CategoriesDialog::shown == 1 && CategoriesDialog::commits == 0);
  CHECK(CategoriesDialog::shownOver == QApplication::activeWindow());
  CHECK(p.names() == listed);

  CategoriesDialog::answer = QDialog::Accepted;
  p.ui.filtersEdit->click();
  CHECK(CategoriesDialog::commits == 1);
  // the new category is listed too, in its alphabetical place
  QStringList withAdded = p.names();
  CHECK(withAdded.removeOne("Added") && withAdded == listed);
  CategoriesDialog::onCommit = {};
}

void testOptions()
{
  Pane p;
  p.ui.filtersOr->click();
  CHECK(!p.options.empty() &&
        p.options.back() == std::pair(P::FilterOr, P::SeparatorFilter));
  p.ui.filtersSeparators->setCurrentIndex(2);
  CHECK(p.options.back() == std::pair(P::FilterOr, P::SeparatorHide));
  p.ui.filtersAnd->click();
  CHECK(p.options.back() == std::pair(P::FilterAnd, P::SeparatorHide));
  p.ui.filtersSeparators->setCurrentIndex(1);
  CHECK(p.options.back() == std::pair(P::FilterAnd, P::SeparatorShow));
}

void testSaveAndRestore()
{
  loadCategories();
  mods({{3}});
  {
    Pane p("saved.ini");
    p.list->refresh();
    p.list->select({{P::TypeSpecial, F::Checked, false}, {P::TypeCategory, 3, true}});
    p.ui.filtersOr->setChecked(true);
    p.ui.filtersSeparators->setCurrentIndex(1);
    p.list->saveState(p.settings);
  }
  {
    Pane p("saved.ini");
    p.list->refresh();
    p.settings.interface().setSaveFilters(true);
    p.list->restoreState(p.settings);
    CHECK(p.ui.filtersOr->isChecked() && !p.ui.filtersAnd->isChecked());
    CHECK(p.ui.filtersSeparators->currentIndex() == 1);
    CHECK(p.state("Active") == Include && p.state("Weapons") == Exclude);
    CHECK(!p.criteria.empty() &&
          p.criteria.back() == std::vector<Criteria>{{P::TypeSpecial, F::Checked, false},
                                                     {P::TypeCategory, 3, true}});
    CHECK(!p.options.empty() &&
          p.options.back() == std::pair(P::FilterOr, P::SeparatorShow));
  }
  // filters not kept between runs: the options are, the ticks aren't
  {
    Pane p("saved.ini");
    p.list->refresh();
    p.settings.interface().setSaveFilters(false);
    p.list->restoreState(p.settings);
    CHECK(p.ui.filtersOr->isChecked());
    CHECK(p.ui.filtersSeparators->currentIndex() == 1);
    CHECK(p.state("Active") == Off && p.state("Weapons") == Off);
    CHECK(p.criteria.size() == 1 && p.criteria.back().empty());
  }
}

void testSavedCategoryIds()
{
  const QLocale previous;
  const auto restoreLocale = qScopeGuard([previous] { QLocale::setDefault(previous); });
  QLocale::setDefault(QLocale(QLocale::English, QLocale::UnitedStates));
  loadCategories("1|Weapons|0\n3|Armour|0\n4|Clothing|0\n");
  mods({{1}, {3}});
  {
    Pane p("ids.ini");
    p.core.contents.contents = {{1, "plugins"}};
    p.list->refresh();
    CHECK(p.names().indexOf("Armour") >= 0 &&
          p.names().indexOf("Armour") < p.names().indexOf("Weapons"));
    p.settings.interface().setSaveFilters(true);
    p.list->setSelection({{P::TypeSpecial, F::HasCategory, false},
                          {P::TypeContent, 1, false}, {P::TypeCategory, 1, true}});
    p.list->saveState(p.settings);
  }
  {
    // An older version can still read its positional list.
    Pane p("ids.ini");
    p.core.contents.contents = {{1, "plugins"}};
    p.list->refresh();
    p.settings.widgets().restoreTreeCheckState(p.ui.filters, StateRole);
    CHECK(p.state("Weapons") == Exclude && p.state("Armour") == Off);
    CHECK(p.state("Contains plugins") == Include && p.state("Has category") == Include);
  }

  QLocale::setDefault(QLocale(QLocale::Spanish, QLocale::Spain));
  loadCategories("1|Armas|0\n3|Blindaje|0\n4|Ropa|0\n");
  const auto restored = [](bool managed) {
    Pane p("ids.ini");
    p.core.plugins.features.unmanaged = managed;
    p.core.contents.contents = {{1, "complementos"}};
    p.list->refresh();
    p.list->restoreState(p.settings);
    CHECK(p.state("Blindaje") == Off && p.state("Contains complementos") == Include);
    if (p.item("Armas")) {
      CHECK(p.names().indexOf("Armas") < p.names().indexOf("Blindaje"));
      CHECK(p.state("Armas") == Exclude);
    }
    if (p.item("Ropa")) {
      CHECK(p.state("Ropa") == Off);
    }
    CHECK(p.criteria.size() == 1);
    return p.criteria.empty() ? std::vector<Criteria>{} : p.criteria.back();
  };
  // A content filter shares ID 1 with a category. The order is reversed.
  const std::vector<Criteria> all{{P::TypeSpecial, F::HasCategory, false},
                                  {P::TypeContent, 1, false}, {P::TypeCategory, 1, true}};
  CHECK(restored(true) == all);
  mods({{3}, {4}});  // the excluded category disappeared
  CHECK(restored(true) == std::vector<Criteria>{{P::TypeSpecial, F::HasCategory, false},
                                                {P::TypeContent, 1, false}});
  mods({{1}, {3}, {4}});
  CHECK(restored(true) == all);   // more rows than saved
  CHECK(restored(false) == all);  // one fewer special filter, same total as saved
}

void testChangedCategoryId()
{
  // The label, position and row count are unchanged. Only the ID changed.
  loadCategories("1|Armour|0\n3|Weapons|0\n");
  mods({{1}, {3}});
  QStringList before;
  {
    Pane p("changed-id.ini");
    p.settings.interface().setSaveFilters(true);
    p.list->refresh();
    before = p.names();
    p.list->select({{P::TypeCategory, 1, false}, {P::TypeCategory, 3, true}});
    CHECK(p.state("Armour") == Include && p.state("Weapons") == Exclude);
    p.list->saveState(p.settings);
  }
  loadCategories("1|Armour|0\n4|Weapons|0\n");
  mods({{1}, {4}});
  Pane p("changed-id.ini");
  p.list->refresh();
  CHECK(p.names() == before);
  CHECK(p.settings.interface().saveFilters());
  p.list->restoreState(p.settings);
  CHECK(p.state("Armour") == Include && p.state("Weapons") == Off);
  CHECK(p.criteria.size() == 1 &&
        p.criteria.back() == std::vector<Criteria>{{P::TypeCategory, 1, false}});
}

void testLegacyFilterPositions()
{
  loadCategories("1|Armour|0\n3|Weapons|0\n");
  mods({{1}, {3}});
  {
    Pane p("legacy.ini");
    p.settings.interface().setSaveFilters(true);
    p.list->refresh();
    p.list->setSelection({{P::TypeCategory, 3, true}});
    p.settings.widgets().saveTreeCheckState(p.ui.filters, StateRole);
  }
  {
    Pane p("legacy.ini");
    p.core.plugins.features.unmanaged = false;
    p.list->refresh();
    p.list->restoreState(p.settings);
    CHECK(p.criteria.size() == 1 && p.criteria.back().empty());
  }
  {
    Pane p("legacy.ini");
    p.list->refresh();
    p.list->restoreState(p.settings);
    CHECK(p.state("Weapons") == Exclude && p.state("Armour") == Off);
    p.list->saveState(p.settings);  // upgrade on the next save
  }
  loadCategories("1|Zinc|0\n3|Weapons|0\n");
  {
    Pane p("legacy.ini");
    p.list->refresh();
    p.list->restoreState(p.settings);
    CHECK(p.state("Weapons") == Exclude && p.state("Zinc") == Off);
  }
}

void testMismatchedFilterState()
{
  loadCategories("1|Armour|0\n3|Weapons|0\n");
  mods({{1}, {3}});
  const auto positions = QStringLiteral("Widgets/MainWindow_filters_index");
  const auto identities = positions + QStringLiteral("_criteria_v1");
  const auto save = [] {
    Pane p("mismatch.ini");
    p.settings.interface().setSaveFilters(true);
    p.list->refresh();
    p.list->setSelection({{P::TypeCategory, 1, false}, {P::TypeCategory, 3, true}});
    p.list->saveState(p.settings);
  };
  const auto expectNone = [] {
    Pane p("mismatch.ini");
    p.list->refresh();
    p.list->restoreState(p.settings);
    CHECK(p.state("Armour") == Off && p.state("Weapons") == Off);
    CHECK(p.criteria.size() == 1 && p.criteria.back().empty());
  };
  save();
  {
    // A previous build updates only the positions. Even the count still fits.
    Pane p("mismatch.ini");
    p.list->refresh();
    p.list->setSelection({{P::TypeCategory, 1, true}, {P::TypeCategory, 3, false}});
    p.settings.widgets().saveTreeCheckState(p.ui.filters, StateRole);
  }
  expectNone();

  save();
  {
    QSettings ini(g_root + "/mismatch.ini", QSettings::IniFormat);
    auto rows = ini.value(identities).toStringList();
    CHECK(rows.size() == Special.size() + 2);
    if (!rows.isEmpty()) {
      rows.removeLast();
      ini.setValue(identities, rows);
    }
  }
  expectNone();  // truncated companion, never fall back to row numbers

  save();
  {
    QSettings ini(g_root + "/mismatch.ini", QSettings::IniFormat);
    auto rows = ini.value(identities).toStringList();
    const auto index = rows.indexOf(QStringLiteral("2/category/3"));
    CHECK(index >= 0);
    if (index >= 0) {
      rows[index] = QStringLiteral("2/category/1");
      ini.setValue(identities, rows);
    }
  }
  expectNone();  // the same category was both included and excluded

  {
    QSettings ini(g_root + "/mismatch.ini", QSettings::IniFormat);
    ini.remove(identities);
    auto states = ini.value(positions).toList();
    CHECK(states.size() == Special.size() + 2);
    if (!states.isEmpty()) {
      states.last() = 3;
      ini.setValue(positions, states);
    }
  }
  expectNone();  // an invalid legacy state is not a filter
}
}  // namespace

int main(int argc, char** argv)
{
  kit::redirect(argc, argv);
  QApplication app(argc, argv);
  kit::captureLog("filterlist_test");
  g_root = kit::scratch("filterlist");
  app.setProperty("dataPath", g_root);

  testSetup();
  testListed();
  testMissingParent();
  testLoop();
  testLiveCategories();
  testClicks();
  testSelect();
  testManageCategories();
  testOptions();
  testSaveAndRestore();
  testSavedCategoryIds();
  testChangedCategoryId();
  testLegacyFilterPositions();
  testMismatchedFilterState();

  ModInfo::all.clear();
  QDir(g_root).removeRecursively();
  return kit::finish("filterlist_test");
}
