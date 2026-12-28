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
#include <QMouseEvent>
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
  loadCategories("3|Weapons|0\n7|Loop A|8\n8|Loop B|7\n");
  mods({{7}, {3}});
  Pane p;
  kit::logLines().clear();
  p.list->refresh();
  CHECK(kit::logHas("cycle in categories"));
  CHECK(p.names().contains("Weapons"));
}

void testClicks()
{
  loadCategories();
  mods({{3}});
  Pane p;
  p.list->refresh();
  p.window.show();
  QCoreApplication::processEvents();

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
  testClicks();
  testSelect();
  testManageCategories();
  testOptions();
  testSaveAndRestore();

  ModInfo::all.clear();
  QDir(g_root).removeRecursively();
  return kit::finish("filterlist_test");
}
