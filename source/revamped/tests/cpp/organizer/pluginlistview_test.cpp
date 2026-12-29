// MO2 Revamped: tests for pluginlistview.cpp (not shipped), the plugin list of the main window:
// what is saved around sorting with LOOT (also when it is refused or fails), the keys that move
// and switch plugins, opening a plugin's mod, the menu with the plugin order backups, the
// counter, the highlighted mods, the selection kept over a refresh and the column widths. The
// real view, scroll bar and Ctrl+C filter; the lists, the core, the menu and LOOT are
// stand-ins (pluginlistview_fakes.h; fixtures\pluginlistview). pluginlistview.cpp is part of
// this source. Offscreen platform: the clipboard is the process's own.
// Build and run: coverage.ps1 -Only organizer -OnlyTests pluginlistview_test
#include "pluginlistview.h"

#include "testdialogs.h"
#include "testkit.h"
#include "testlog.h"
#include "ui_mainwindow.h"   // fixtures/pluginlistview: only the widgets the view uses

#include <QApplication>
#include <QHeaderView>
#include <QMenu>
#include <QMessageBox>
#include <QScrollBar>
#include <QTest>
#include <QTimer>
#include <QVBoxLayout>

#include <deque>
#include <functional>

void setExceptionHandlers() {}

// ---- LOOT

namespace
{
bool g_lootWorks = true;
std::function<void(QWidget*)> g_duringLoot;
}  // namespace

bool runLoot(QWidget* parent, OrganizerCore&, bool didUpdateMasterList)
{
  fake::calls << QString("loot updated=%1 enabled=%2")
                     .arg(didUpdateMasterList)
                     .arg(parent->isEnabled());
  if (g_duringLoot) {
    g_duringLoot(parent);
  }
  return g_lootWorks;
}

#include "pluginlistview.cpp"

namespace
{
using N = QStringList;

class View : public PluginListView
{
public:
  using PluginListView::indexModelToView;
  using PluginListView::indexViewToModel;
  using PluginListView::selected;
};

struct Rig
{
  OrganizerCore core;
  std::unique_ptr<QWidget> window;
  ModListView* mods;
  Ui::MainWindow ui;
  View* view;

  // savedFlags: the Flags column's width as a saved layout restores it, before the
  // window is shown
  explicit Rig(int savedFlags = 0)
  {
    fake::calls.clear();
    g_lootWorks  = true;
    g_duringLoot = nullptr;
    PluginListContextMenu::s_throws        = false;
    PluginListContextMenu::s_throwsUnknown = false;
    ModInfo::all.clear();
    for (const char* name : {"data", "ModA", "Overwrite", "DLC"}) {
      auto m       = ModInfo::Ptr::create();
      m->m_name    = name;
      m->regular   = QString(name) == "ModA";
      m->overwrite = QString(name) == "Overwrite";
      ModInfo::all.push_back(m);
    }
    core.m_plugins.fill({{"Base.esm", "data", true, "masterext"},
                         {"Flagged.esp", "ModA", false, "masterflag"},
                         {"Light.esl", "ModA", true, "lightext"},
                         {"LightFlag.esp", "Overwrite", true, "lightflag"},
                         {"Medium.esm", "ModA", false, "medium"},
                         {"Plain.esp", "ModA", true, ""},
                         {"Made.esp", "Overwrite", false, ""},
                         {"Foreign.esp", "DLC", true, ""},
                         {"Lost.esp", "nowhere", true, ""}});
    window              = std::make_unique<QWidget>();
    auto* layout        = new QVBoxLayout(window.get());
    ui.activePluginsCounter = new QLCDNumber;
    ui.espFilterEdit    = new QLineEdit;
    ui.sortButton       = new QPushButton("Sort");
    mods                = new ModListView;
    ui.modList          = mods;
    view                = new View;
    for (QWidget* w : std::initializer_list<QWidget*>{
             ui.activePluginsCounter, ui.sortButton, view, ui.espFilterEdit, mods}) {
      layout->addWidget(w);
    }
    view->setSelectionMode(QAbstractItemView::ExtendedSelection);
    view->setContextMenuPolicy(Qt::CustomContextMenu);
    view->setRootIsDecorated(false);
    view->setup(core, nullptr, &ui);
    view->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    if (savedFlags > 0) {
      view->header()->setMinimumSectionSize(1);
      view->header()->resizeSection(PluginList::COL_FLAGS, savedFlags);
    }
    window->resize(700, 600);
    window->show();
    window->activateWindow();
    view->updatePluginCount();
    QCoreApplication::processEvents();
  }

  QModelIndex index(const QString& name, int column = 0)
  {
    auto* m = view->model();
    for (int row = 0; row < m->rowCount(); ++row) {
      if (m->index(row, 0).data().toString() == name) {
        return m->index(row, column);
      }
    }
    return {};
  }

  void select(const QStringList& names)
  {
    view->selectionModel()->clearSelection();
    for (int i = 0; i < names.size(); ++i) {
      if (i == 0) {
        view->selectionModel()->setCurrentIndex(index(names[i]),
                                                QItemSelectionModel::NoUpdate);
      }
      view->selectionModel()->select(index(names[i]), QItemSelectionModel::Select |
                                                          QItemSelectionModel::Rows);
    }
  }

  QString selection()
  {
    return core.m_plugins.names(view->selected().second);
  }

  void key(Qt::Key k, Qt::KeyboardModifiers m = Qt::NoModifier)
  {
    QKeyEvent press(QEvent::KeyPress, k, m);
    QApplication::sendEvent(view, &press);
  }
};

void counter()
{
  Rig r;
  CHECK(r.ui.activePluginsCounter->intValue() == 6);
  const QString tip = r.ui.activePluginsCounter->toolTip();
  CHECK(tip.contains("All plugins:</td><td align=right>6    </td><td align=right>9<"));
  r.ui.espFilterEdit->setText("light");
  CHECK(r.ui.activePluginsCounter->intValue() == 2);
  CHECK(r.view->property("filterActive").toBool());
  CHECK(r.view->model()->rowCount() == 2);
  r.ui.espFilterEdit->clear();
  CHECK(!r.view->property("filterActive").toBool());
  r.core.m_plugins.plugins[0].enabled = false;
  emit r.core.m_plugins.esplist_changed();
  CHECK(r.ui.activePluginsCounter->intValue() == 5);
  r.core.m_plugins.plugins[0].enabled = true;
  emit r.core.m_plugins.writePluginsList();
  CHECK(r.ui.activePluginsCounter->intValue() == 6);
  // shown again: the search follows
  r.view->hide();
  r.view->show();
  CHECK(r.view->sortColumn() == PluginList::COL_PRIORITY);
}

void sorting(kit::DialogCloser& boxes)
{
  Rig r;
  // refused: the order isn't saved or touched
  boxes.answers = {QMessageBox::No};
  boxes.texts.clear();
  r.ui.sortButton->click();
  CHECK(fake::calls.isEmpty());
  CHECK(boxes.texts.size() == 1 && !boxes.texts[0].contains("offline"));

  // saved before LOOT, read again and saved after it; the window is off meanwhile
  boxes.answers = {QMessageBox::Yes};
  r.ui.sortButton->click();
  CHECK(fake::calls ==
        N({"save", "loot updated=0 enabled=0", "refresh 0", "save"}));
  CHECK(r.window->isEnabled());
  // the master list was updated once: not again
  fake::calls.clear();
  boxes.answers = {QMessageBox::Yes};
  r.ui.sortButton->click();
  CHECK(fake::calls.value(1) == "loot updated=1 enabled=0");

  // a failed sort leaves the saved order as it was
  Rig f;
  g_lootWorks   = false;
  boxes.answers = {QMessageBox::Yes};
  f.ui.sortButton->click();
  CHECK(fake::calls == N({"save", "loot updated=0 enabled=0"}));
  CHECK(f.window->isEnabled());
  fake::calls.clear();
  boxes.answers = {QMessageBox::Yes};
  f.ui.sortButton->click();
  CHECK(fake::calls.value(1) == "loot updated=0 enabled=0");

  // offline: said, no update asked for, and not counted as updated
  Rig off;
  off.core.m_settings.m_network.offline = true;
  boxes.texts.clear();
  boxes.answers = {QMessageBox::Yes};
  off.ui.sortButton->click();
  CHECK(boxes.texts.size() == 1 && boxes.texts[0].contains("offline mode"));
  CHECK(fake::calls.value(1) == "loot updated=1 enabled=0");
  fake::calls.clear();
  off.core.m_settings.m_network.offline = false;
  boxes.answers = {QMessageBox::Yes};
  off.ui.sortButton->click();
  CHECK(fake::calls.value(1) == "loot updated=0 enabled=0");
}

void keys()
{
  Rig r;
  r.select({"Plain.esp", "Light.esl"});
  r.key(Qt::Key_Up, Qt::ControlModifier);
  CHECK(fake::calls == N{"shift Light.esl,Plain.esp -1"});
  CHECK(r.selection() == "Light.esl,Plain.esp");
  fake::calls.clear();
  r.key(Qt::Key_Down, Qt::ControlModifier);
  CHECK(fake::calls == N{"shift Light.esl,Plain.esp 1"});

  // A Ctrl+click left focus outside the selection. Moving, then pressing
  // Space must only toggle the plugin that was selected before the move.
  r.select({"Plain.esp"});
  r.view->selectionModel()->setCurrentIndex(r.index("Made.esp", PluginList::COL_PRIORITY),
                                            QItemSelectionModel::NoUpdate);
  fake::calls.clear();
  r.key(Qt::Key_Up, Qt::ControlModifier);
  CHECK(r.selection() == "Plain.esp");
  CHECK(r.view->currentIndex() == r.index("Made.esp", PluginList::COL_PRIORITY));
  r.key(Qt::Key_Space);
  CHECK(fake::calls == N({"shift Plain.esp -1", "toggle Plain.esp"}));

  // upside down, Up moves the other way in the load order
  fake::calls.clear();
  r.view->sortByColumn(PluginList::COL_MODINDEX, Qt::DescendingOrder);
  r.select({"Plain.esp"});
  r.key(Qt::Key_Up, Qt::ControlModifier);
  CHECK(fake::calls == N{"shift Plain.esp 1"});

  // sorted by name there is no order to move in
  fake::calls.clear();
  r.view->sortByColumn(PluginList::COL_NAME, Qt::AscendingOrder);
  r.select({"Plain.esp"});
  r.key(Qt::Key_Up, Qt::ControlModifier);
  CHECK(fake::calls.isEmpty());

  r.select({"Plain.esp", "Made.esp"});
  r.key(Qt::Key_Space);
  CHECK(fake::calls == N{"toggle Made.esp,Plain.esp"});
  fake::calls.clear();
  r.key(Qt::Key_Space, Qt::AltModifier);
  CHECK(fake::calls.isEmpty());
  r.view->selectionModel()->clearSelection();
  r.key(Qt::Key_Space);
  CHECK(fake::calls.isEmpty());

  // Ctrl+Enter opens the folder of the one selected plugin's mod
  r.select({"Plain.esp"});
  r.key(Qt::Key_Return, Qt::ControlModifier);
  CHECK(fake::calls == N{"explore 1"});
  fake::calls.clear();
  r.key(Qt::Key_Enter, Qt::ControlModifier | Qt::KeypadModifier);
  CHECK(fake::calls == N{"explore 1"});
  fake::calls.clear();
  // Keep the focus on another plugin's priority without selecting it.
  auto* selection = r.view->selectionModel();
  selection->setCurrentIndex(r.index("Made.esp", PluginList::COL_PRIORITY),
                             QItemSelectionModel::NoUpdate);
  CHECK(r.selection() == "Plain.esp");
  r.key(Qt::Key_Return, Qt::ControlModifier);
  CHECK(fake::calls == N{"explore 1"});
  fake::calls.clear();

  r.select({"Made.esp"});
  selection->setCurrentIndex(r.index("Plain.esp"), QItemSelectionModel::NoUpdate);
  r.key(Qt::Key_Enter, Qt::ControlModifier | Qt::KeypadModifier);
  CHECK(fake::calls == N{"explore 2"});
  fake::calls.clear();

  // A focused plugin with an origin cannot stand in for a missing selection
  // or an unavailable origin. Never pass an invalid mod index to Explorer.
  selection->clearSelection();
  r.key(Qt::Key_Return, Qt::ControlModifier);
  r.select({"Lost.esp"});
  selection->setCurrentIndex(r.index("Plain.esp"), QItemSelectionModel::NoUpdate);
  r.key(Qt::Key_Return, Qt::ControlModifier);
  r.select({"Plain.esp", "Made.esp"});
  r.key(Qt::Key_Return, Qt::ControlModifier);
  r.key(Qt::Key_A);
  CHECK(fake::calls.isEmpty());

  r.select({"Plain.esp"});
  r.core.m_mods.setRowCount(1);
  r.key(Qt::Key_Return, Qt::ControlModifier);
  CHECK(fake::calls.isEmpty());
}

void opening(kit::DialogCloser& boxes)
{
  Rig r;
  emit r.view->doubleClicked(r.index("Plain.esp", PluginList::COL_PRIORITY));
  CHECK(fake::calls == N{"information 1"});
  fake::calls.clear();
  emit r.view->doubleClicked(r.index("Made.esp"));
  CHECK(fake::calls == N{"information 2"});
  fake::calls.clear();
  // a game file, a plugin of no mod, nothing, or right after its check box
  emit r.view->doubleClicked(r.index("Foreign.esp"));
  emit r.view->doubleClicked(r.index("Lost.esp"));
  emit r.view->doubleClicked(QModelIndex());
  r.core.m_plugins.checkedAgo = 0;
  emit r.view->doubleClicked(r.index("Plain.esp"));
  CHECK(fake::calls.isEmpty());
  r.core.m_plugins.checkedAgo   = 100000;
  r.core.m_plugins.originThrows = true;
  boxes.texts.clear();
  emit r.view->doubleClicked(r.index("Plain.esp"));
  CHECK(boxes.texts.size() == 1 && boxes.texts[0].contains("no origin"));
  r.core.m_plugins.originThrows = false;

  // with Ctrl, the mod's folder instead of its window
  fake::calls.clear();
  QTest::keyPress(r.window->windowHandle(), Qt::Key_Control, Qt::ControlModifier);
  emit r.view->doubleClicked(r.index("Made.esp"));
  QTest::keyRelease(r.window->windowHandle(), Qt::Key_Control, Qt::NoModifier);
  std::printf("ctrl: %s\n", qPrintable(fake::calls.join(';')));
  CHECK(fake::calls.size() == 1 && !fake::calls[0].startsWith("information") &&
        fake::calls[0].contains("2"));

  // several rows at once, from the list's model to what is shown
  const QModelIndexList sources{r.core.m_plugins.index(5, 0),
                                r.core.m_plugins.index(6, 0)};
  const QModelIndexList shown = r.view->indexModelToView(sources);
  CHECK(shown.size() == 2 && shown[0].data().toString() == "Plain.esp" &&
        shown[1].data().toString() == "Made.esp");
}

// the columns give room to the names only while the names stretch, hidden ones none
void fitting()
{
  Rig r;
  auto* h = r.view->header();
  h->setStretchLastSection(false);
  h->resizeSection(PluginList::COL_PRIORITY, 220);
  h->hideSection(PluginList::COL_FLAGS);
  r.view->setFixedWidth(420);
  QTest::qWait(60);
  CHECK(h->isSectionHidden(PluginList::COL_FLAGS));
  CHECK(h->sectionSize(PluginList::COL_PRIORITY) < 220);

  h->setSectionResizeMode(0, QHeaderView::Interactive);
  h->resizeSection(PluginList::COL_PRIORITY, 220);
  r.view->setFixedWidth(400);
  QTest::qWait(60);
  CHECK(h->sectionSize(PluginList::COL_PRIORITY) == 220);
}

void menu(kit::DialogCloser& boxes)
{
  Rig r;
  QStringList entries;
  std::deque<QString> choose;
  QTimer picker;
  QObject::connect(&picker, &QTimer::timeout, [&] {
    auto* m = qobject_cast<QMenu*>(QApplication::activePopupWidget());
    if (!m) {
      return;
    }
    const QString wanted = choose.empty() ? QString() : choose.front();
    if (!choose.empty()) {
      choose.pop_front();
    }
    entries.clear();
    QAction* target = nullptr;
    const std::function<void(QMenu*)> walk = [&](QMenu* menu) {
      for (QAction* a : menu->actions()) {
        if (a->isSeparator()) {
          continue;
        }
        entries << a->text();
        if (a->text() == wanted) {
          target = a;
        }
        if (a->menu()) {
          walk(a->menu());
        }
      }
    };
    walk(m);
    if (target) {
      target->trigger();
    }
    m->close();
  });
  picker.start(15);
  const auto open = [&](const QString& name, const QString& entry) {
    choose = {entry};
    emit r.view->customContextMenuRequested(
        r.view->visualRect(r.index(name)).center());
  };

  open("Plain.esp", "Information");
  CHECK(fake::calls == N({"menu Plain.esp", "information 5"}));
  CHECK(!entries.contains("Plugin order backups"));

  QStringList backups;
  r.view->setBackupActions(
      [&] {
        backups << "create";
      },
      [&] {
        backups << "restore";
      });
  open("Plain.esp", {});
  CHECK(entries.contains("Plugin order backups") && backups.isEmpty());
  open("Plain.esp", "Create plugin order backup");
  open("Plain.esp", QString::fromUtf8("Restore plugin order backup\xe2\x80\xa6"));
  CHECK(backups == N({"create", "restore"}));

  boxes.texts.clear();
  PluginListContextMenu::s_throws = true;
  open("Plain.esp", {});
  CHECK(boxes.texts.size() == 1 && boxes.texts[0].contains("menu failed"));
  PluginListContextMenu::s_throws        = false;
  PluginListContextMenu::s_throwsUnknown = true;
  open("Plain.esp", {});
  CHECK(boxes.texts.size() == 2 && boxes.texts[1].contains("Unknown exception"));
}

void selectionAndColumns()
{
  Rig r;
  r.select({"Plain.esp", "Base.esm"});
  CHECK(r.mods->highlighted == "0,5");
  r.view->selectionModel()->clearSelection();
  CHECK(r.mods->highlighted.isEmpty());

  // a refresh drops the model's rows: the same plugins stay selected
  r.select({"Plain.esp", "Made.esp"});
  r.view->selectionModel()->setCurrentIndex(r.index("Made.esp"),
                                            QItemSelectionModel::NoUpdate);
  r.core.m_plugins.reset();
  CHECK(r.selection() == "Made.esp,Plain.esp");
  CHECK(r.view->currentIndex().siblingAtColumn(0).data().toString() == "Made.esp");
  r.view->selectionModel()->clearSelection();
  r.core.m_plugins.reset();
  CHECK(r.selection().isEmpty());
  CHECK(r.view->currentIndex().siblingAtColumn(0).data().toString() == "Made.esp");
  r.view->selectionModel()->clear();
  r.core.m_plugins.reset();
  CHECK(r.selection().isEmpty());

  // a tinted row (a plugin of the selected mod) paints, selected or not
  r.core.m_plugins.item(5, 0)->setBackground(QColor(Qt::darkGreen));
  r.select({"Plain.esp"});
  CHECK(!r.view->grab().isNull());

  // narrow: the other columns give room back to the name, never more than they have
  auto* h = r.view->header();
  h->setStretchLastSection(false);
  h->resizeSection(PluginList::COL_FLAGS, 200);
  h->resizeSection(PluginList::COL_PRIORITY, 200);
  h->hideSection(PluginList::COL_MODINDEX);
  r.view->setFixedWidth(420);
  QTest::qWait(60);
  CHECK(h->sectionSize(PluginList::COL_FLAGS) < 200);
  CHECK(h->sectionSize(0) >= 150);
  r.view->setFixedWidth(900);
  const int flags = h->sectionSize(PluginList::COL_FLAGS);
  QTest::qWait(60);
  CHECK(h->sectionSize(PluginList::COL_FLAGS) == flags);

  // too narrow for the names even so: a long title is cut, what is under it isn't
  r.core.m_plugins.setHorizontalHeaderItem(
      PluginList::COL_FLAGS, new QStandardItem("A title as long as the Ukrainian ones"));
  h->resizeSection(PluginList::COL_FLAGS, h->sectionSizeHint(PluginList::COL_FLAGS));
  r.view->setFixedWidth(330);
  QTest::qWait(60);
  CHECK(h->sectionSize(PluginList::COL_FLAGS) < h->sectionSizeHint(PluginList::COL_FLAGS));
  CHECK(h->sectionSize(PluginList::COL_FLAGS) >= 72);

  // so narrow that every shown column is cut to its least and the names are still
  // short: a hidden column is passed over
  r.view->setFixedWidth(200);
  QTest::qWait(60);
  CHECK(h->isSectionHidden(PluginList::COL_MODINDEX));
  CHECK(h->sectionSize(PluginList::COL_FLAGS) >= 72);
}

void savedColumnTitles()
{
  // a saved width too small for the title (made in another language) is widened once
  Rig r(3);
  QTest::qWait(60);
  auto* h = r.view->header();
  CHECK(h->sectionSizeHint(PluginList::COL_FLAGS) > 3);
  CHECK(h->sectionSize(PluginList::COL_FLAGS) >=
        h->sectionSizeHint(PluginList::COL_FLAGS));
  // narrowed by hand afterwards, it stays narrow
  h->resizeSection(PluginList::COL_FLAGS, 3);
  r.view->setFixedWidth(640);
  QTest::qWait(60);
  CHECK(h->sectionSize(PluginList::COL_FLAGS) == 3);
}
}  // namespace

int main(int argc, char** argv)
{
  kit::redirect(argc, argv);
  QApplication app(argc, argv);
  app.setQuitOnLastWindowClosed(false);
  kit::captureLog("pluginlistview_test");

  {
    kit::DialogCloser boxes;
    counter();
    sorting(boxes);
    keys();
    opening(boxes);
    boxes.enabled = true;
    menu(boxes);
    selectionAndColumns();
    savedColumnTitles();
    fitting();
  }
  return kit::finish("pluginlistview_test");
}
