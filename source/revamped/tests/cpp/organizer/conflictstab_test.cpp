// MO2 Revamped: tests for modinfodialogconflicts.cpp (not shipped), the Conflicts tab of the mod
// information window: the winning, losing and non-conflicting lists, the advanced list, and the
// commands of their menus, above all Hide, which renames the mod's real files. Real files in the
// temp folder read into a real directory structure, under the real lists and the real renamer;
// the mod, the core and the settings are stand-ins (conflictstab_fakes.h) and the window's
// widgets come from fixtures\conflictstab. Explorer is a stand-in: modinfodialogconflicts.cpp is
// part of this source.
// Build and run: coverage.ps1 -Only organizer -OnlyTests conflictstab_test
#include "modinfodialogtab.h"

#include "filerenamer.h"
#include "fluenticons.h"
#include "fluentmotion.h"
#include "shared/fileentry.h"
#include "shared/fileregister.h"
#include "shared/filesorigin.h"
#include "testdialogs.h"
#include "testkit.h"
#include "testlog.h"
#include "ui_modinfodialog.h"   // fixtures/conflictstab: only the widgets the tab uses

#include <dataarchives.h>
#include <expanderwidget.h>
#include <filterwidget.h>
#include <log.h>
#include <utility.h>

#include <QApplication>
#include <QCheckBox>
#include <QHeaderView>
#include <QLCDNumber>
#include <QLineEdit>
#include <QMenu>
#include <QRadioButton>
#include <QSignalSpy>
#include <QSortFilterProxyModel>
#include <QStandardItemModel>
#include <QTabWidget>
#include <QTimer>
#include <QToolButton>
#include <QTreeView>
#include <QVBoxLayout>

#include <deque>
#include <set>

using namespace MOBase;
using namespace MOShared;

void setExceptionHandlers() {}

namespace
{
QList<QWidget*> g_pagedIn;
}

namespace FluentMotion
{
void pageIn(QWidget* page, int)
{
  g_pagedIn << page;
}
}  // namespace FluentMotion

// ---- the tab's base, as modinfodialogtab.cpp has it

ModInfoDialogTab::ModInfoDialogTab(ModInfoDialogTabContext cx)
    : ui(cx.ui), m_core(cx.core), m_plugin(cx.plugin), m_parent(cx.parent),
      m_mod(cx.mod), m_origin(cx.origin), m_tabID(cx.id), m_hasData(false),
      m_firstActivation(true)
{}
void ModInfoDialogTab::activated() {}
void ModInfoDialogTab::update() {}
bool ModInfoDialogTab::feedFile(const QString&, const QString&)
{
  return false;
}
void ModInfoDialogTab::firstActivation() {}
void ModInfoDialogTab::selected() {}
bool ModInfoDialogTab::canClose()
{
  return true;
}
void ModInfoDialogTab::saveState(Settings&) {}
void ModInfoDialogTab::restoreState(const Settings&) {}
bool ModInfoDialogTab::deleteRequested()
{
  return false;
}
bool ModInfoDialogTab::canHandleSeparators() const
{
  return false;
}
bool ModInfoDialogTab::canHandleUnmanaged() const
{
  return false;
}
bool ModInfoDialogTab::usesOriginFiles() const
{
  return true;
}
void ModInfoDialogTab::setMod(ModInfoPtr mod, MOShared::FilesOrigin* origin)
{
  m_mod    = mod;
  m_origin = origin;
}
ModInfo& ModInfoDialogTab::mod() const
{
  return *m_mod;
}
MOShared::FilesOrigin* ModInfoDialogTab::origin() const
{
  return m_origin;
}
OrganizerCore& ModInfoDialogTab::core()
{
  return m_core;
}
PluginContainer& ModInfoDialogTab::plugin()
{
  return m_plugin;
}
QWidget* ModInfoDialogTab::parentWidget()
{
  return m_parent;
}
bool ModInfoDialogTab::hasData() const
{
  return m_hasData;
}
void ModInfoDialogTab::emitOriginModified()
{
  emit originModified(m_origin ? m_origin->getID() : -1);
}
void ModInfoDialogTab::emitModOpen(QString name)
{
  emit modOpen(name);
}
void ModInfoDialogTab::setHasData(bool b)
{
  if (m_hasData != b) {
    m_hasData = b;
    emit hasDataChanged();
  }
}

// ---- which files can do what, as modinfodialog.cpp says

bool canPreviewFile(const PluginContainer& pc, bool isArchive, const QString& filename)
{
  const auto& formats = isArchive ? pc.archivePreviews : pc.previews;
  return formats.contains(QFileInfo(filename).suffix().toLower());
}
static bool isExecutableName(const QString& filename)
{
  static const std::set<QString> exeExtensions = {"exe", "cmd", "bat"};
  return exeExtensions.contains(QFileInfo(filename).suffix().toLower());
}
bool canRunFile(bool isArchive, const QString& filename)
{
  return !isArchive && isExecutableName(filename);
}
bool canOpenFile(bool isArchive, const QString& filename)
{
  return !isArchive && !isExecutableName(filename);
}
bool canExploreFile(bool isArchive, const QString&)
{
  return !isArchive;
}
bool canHideFile(bool isArchive, const QString& filename)
{
  return !isArchive && !filename.endsWith(ModInfo::s_HiddenExt, Qt::CaseInsensitive);
}
bool canUnhideFile(bool isArchive, const QString& filename)
{
  return !isArchive && filename.endsWith(ModInfo::s_HiddenExt, Qt::CaseInsensitive);
}
FileRenamer::RenameResults hideFile(FileRenamer& renamer, const QString& oldName)
{
  return renamer.rename(oldName, oldName + ModInfo::s_HiddenExt);
}
FileRenamer::RenameResults unhideFile(FileRenamer& renamer, const QString& oldName)
{
  return renamer.rename(oldName,
                        oldName.left(oldName.length() - ModInfo::s_HiddenExt.length()));
}

namespace
{
QStringList g_explored;
}

// the source names MOBase::shell "shell" itself, so its call is renamed
namespace MOBase::shell
{
void testExplore(const QString& path)
{
  g_explored << path;
}
}  // namespace MOBase::shell

// the settings are asked for interface(); the test emits the signals of the tab's two halves
#undef interface
#define Explore testExplore
#define private public
#include "modinfodialogconflicts.h"
#undef private
#include "modinfodialogconflicts.cpp"
#undef Explore

namespace
{
QString g_root;

std::wstring W(const QString& s)
{
  return QDir::toNativeSeparators(s).toStdWString();
}

QString mod(const QString& name, const QString& file = {})
{
  return file.isEmpty() ? g_root + "/mods/" + name : g_root + "/mods/" + name + "/" + file;
}

class MenuPicker : public QObject
{
public:
  // the entry to trigger in the next menu; "Menu>Entry" is one of a submenu
  std::deque<QString> choose;
  QStringList entries;
  QStringList disabled;
  // the entries of the submenus
  QStringList sub;
  QString bold;
  int menus = 0;

  MenuPicker()
  {
    m_timer.setInterval(10);
    connect(&m_timer, &QTimer::timeout, this, [this] {
      auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
      if (!menu) {
        return;
      }
      ++menus;
      entries.clear();
      disabled.clear();
      sub.clear();
      bold.clear();
      const QString wanted = choose.empty() ? QString() : choose.front();
      if (!choose.empty()) {
        choose.pop_front();
      }
      QAction* target = nullptr;
      for (QAction* a : menu->actions()) {
        if (a->isSeparator()) {
          continue;
        }
        entries << a->text();
        if (!a->isEnabled()) {
          disabled << a->text();
        }
        if (a->font().bold()) {
          bold += a->text();
        }
        if (a->text() == wanted) {
          target = a;
        }
        if (a->menu()) {
          for (QAction* child : a->menu()->actions()) {
            sub << child->text();
            if (a->text() + ">" + child->text() == wanted) {
              target = child;
            }
          }
        }
      }
      menu->close();
      if (target) {
        target->trigger();
      }
    });
    m_timer.start();
  }

private:
  QTimer m_timer;
};

using N = QStringList;

struct Rig
{
  OrganizerCore core;
  PluginContainer plugins;
  std::unique_ptr<DirectoryEntry> root;
  std::unique_ptr<QWidget> window;
  Ui::ModInfoDialog ui;
  std::unique_ptr<ConflictsTab> tab;
  std::unique_ptr<QSignalSpy> modified;
  QSharedPointer<ModInfo> info;

  explicit Rig(const QString& shown, const QStringList& mods = {"A", "B"})
  {
    fake::calls.clear();
    g_explored.clear();
    DirectoryStats stats;
    root = std::make_unique<DirectoryEntry>(L"data", nullptr, 0);
    root->addFromOrigin(L"data", W(g_root + "/data"), 0, stats);
    int priority = 1;
    for (const QString& name : mods) {
      root->addFromOrigin(name.toStdWString(), W(mod(name)), priority++, stats);
    }
    root->getFileRegister()->sortOrigins();
    core.directory = root.get();

    window    = std::make_unique<QWidget>();
    auto* lay = new QVBoxLayout(window.get());
    const auto add = [&](auto*& w) {
      using T = std::remove_pointer_t<std::remove_reference_t<decltype(w)>>;
      w       = new T(window.get());
      lay->addWidget(w);
    };
    add(ui.tabWidget);
    add(ui.tabConflictsTabs);
    for (auto** t : {&ui.overwriteTree, &ui.overwrittenTree, &ui.noConflictTree,
                     &ui.conflictsAdvancedList}) {
      add(*t);
      (*t)->setSelectionMode(QAbstractItemView::ExtendedSelection);
      (*t)->setSelectionBehavior(QAbstractItemView::SelectRows);
      (*t)->setContextMenuPolicy(Qt::CustomContextMenu);
    }
    add(ui.overwriteExpander);
    add(ui.overwrittenExpander);
    add(ui.noConflictExpander);
    add(ui.overwriteLineEdit);
    add(ui.overwrittenLineEdit);
    add(ui.noConflictLineEdit);
    add(ui.overwriteCount);
    add(ui.overwrittenCount);
    add(ui.noConflictCount);
    add(ui.conflictsAdvancedFilter);
    add(ui.conflictsAdvancedShowNoConflict);
    add(ui.conflictsAdvancedShowAll);
    add(ui.conflictsAdvancedShowNearest);
    ui.conflictsAdvancedShowNearest->setChecked(true);
    // the settings keep what is saved by these names (a header's by its list's)
    const std::pair<QWidget*, const char*> names[] = {
        {ui.tabConflictsTabs, "tabs"},
        {ui.overwriteTree, "overwrite"},
        {ui.overwrittenTree, "overwritten"},
        {ui.noConflictTree, "noConflict"},
        {ui.conflictsAdvancedList, "advanced"},
        {ui.conflictsAdvancedShowNoConflict, "showNoConflict"},
        {ui.conflictsAdvancedShowAll, "showAll"},
        {ui.conflictsAdvancedShowNearest, "showNearest"}};
    for (const auto& [widget, name] : names) {
      widget->setObjectName(name);
    }
    window->resize(700, 900);
    window->show();

    info         = QSharedPointer<ModInfo>::create();
    info->m_path = mod(shown);
    tab          = std::make_unique<ConflictsTab>(ModInfoDialogTabContext(
        core, plugins, window.get(), &ui, ModInfoTabIDs::Conflicts, info,
        &root->getOriginByName(shown.toStdWString())));
    modified     = std::make_unique<QSignalSpy>(tab.get(), &ModInfoDialogTab::originModified);
    tab->update();
  }

  static QStringList rows(QTreeView* tree)
  {
    QStringList result;
    for (int row = 0; row < tree->model()->rowCount(); ++row) {
      result << QDir::fromNativeSeparators(tree->model()->index(row, 0).data().toString());
    }
    result.sort(Qt::CaseInsensitive);
    return result;
  }

  void select(QTreeView* tree, const QStringList& names)
  {
    tree->selectionModel()->clearSelection();
    for (const QString& name : names) {
      bool found = false;
      for (int row = 0; row < tree->model()->rowCount(); ++row) {
        const QModelIndex i = tree->model()->index(row, 0);
        if (QDir::fromNativeSeparators(i.data().toString()) == name) {
          tree->selectionModel()->select(i, QItemSelectionModel::Select |
                                                QItemSelectionModel::Rows);
          tree->selectionModel()->setCurrentIndex(i, QItemSelectionModel::NoUpdate);
          found = true;
        }
      }
      CHECK(found);
    }
  }

  // the right-click menu on the first selected row
  void menu(QTreeView* tree)
  {
    const auto rows = tree->selectionModel()->selectedRows();
    const QRect r   = rows.isEmpty() ? QRect() : tree->visualRect(rows.first());
    emit tree->customContextMenuRequested(r.center());
  }
};

void fresh()
{
  g_root = kit::scratch("conflictstab");
  QDir().mkpath(g_root + "/data");
  kit::write(mod("A", "shared.esp"), "A shared");
  kit::write(mod("A", "own.esp"), "A own");
  kit::write(mod("A", "textures/t.dds"), "A t");
  kit::write(mod("A", "tool.exe"), "MZ");
  kit::write(mod("A", "old.esp.mohidden"), "A old");
  kit::write(mod("B", "shared.esp"), "B shared");
  kit::write(mod("B", "extra.esp"), "B extra");
}

void testLists()
{
  fresh();
  Rig a("A");
  // hidden files are left out of every list
  CHECK(Rig::rows(a.ui.overwrittenTree) == N{"shared.esp"});
  CHECK(Rig::rows(a.ui.overwriteTree).isEmpty());
  CHECK(Rig::rows(a.ui.noConflictTree) == N({"own.esp", "textures/t.dds", "tool.exe"}));
  CHECK(a.ui.overwrittenCount->intValue() == 1);
  CHECK(a.ui.noConflictCount->intValue() == 3);
  CHECK(a.tab->hasData());

  Rig b("B");
  CHECK(Rig::rows(b.ui.overwriteTree) == N{"shared.esp"});
  CHECK(Rig::rows(b.ui.noConflictTree) == N{"extra.esp"});
  CHECK(b.ui.overwriteCount->intValue() == 1);

  // the advanced list fills once it is on screen
  a.ui.tabWidget->addTab(a.ui.tabConflictsTabs, "Conflicts");
  auto* page = new QWidget;
  auto* lay  = new QVBoxLayout(page);
  lay->addWidget(a.ui.conflictsAdvancedList);
  a.ui.tabConflictsTabs->addTab(page, "Advanced");
  a.ui.tabWidget->setCurrentWidget(a.ui.tabConflictsTabs);
  a.ui.tabConflictsTabs->setCurrentWidget(page);
  QApplication::processEvents();
  a.tab->selected();
  CHECK(a.ui.conflictsAdvancedList->model()->rowCount() >= 1);
}

void testMenus()
{
  fresh();
  Rig a("A");
  a.plugins.previews = {"dds"};
  MenuPicker picker;

  a.select(a.ui.overwrittenTree, {"shared.esp"});
  // Closing a popup should release its actions, including Go to targets.
  const auto popups = a.window->findChildren<QMenu*>().size();
  const auto actions = a.window->findChildren<QAction*>().size();
  a.menu(a.ui.overwrittenTree);
  CHECK(a.window->findChildren<QMenu*>().size() == popups);
  CHECK(a.window->findChildren<QAction*>().size() == actions);
  CHECK(picker.menus == 1);
  CHECK(picker.entries.contains("&Hide"));
  CHECK(picker.entries.contains("&Un-hide"));
  CHECK(!picker.disabled.contains("&Hide"));
  CHECK(picker.disabled.contains("&Un-hide"));
  CHECK(picker.disabled.contains("&Preview"));
  CHECK(picker.entries.contains("&Open"));
  CHECK(!picker.disabled.contains("&Go to"));

  a.select(a.ui.noConflictTree, {"tool.exe"});
  a.menu(a.ui.noConflictTree);
  CHECK(picker.entries.contains("&Execute"));
  CHECK(picker.entries.contains("Execute with &VFS"));
  CHECK(picker.disabled.contains("&Go to"));

  // several rows: nothing opened at once, Hide still offered
  a.select(a.ui.noConflictTree, {"own.esp", "textures/t.dds"});
  a.menu(a.ui.noConflictTree);
  CHECK(!picker.entries.contains("&Open"));
  CHECK(picker.disabled.contains("Show in &folder"));
  CHECK(!picker.disabled.contains("&Hide"));
  CHECK(picker.disabled.contains("&Preview") && picker.bold.isEmpty());
  a.tab->openItems(a.ui.noConflictTree, false);
  a.tab->openItems(a.ui.noConflictTree, true);
  a.tab->previewItems(a.ui.noConflictTree);
  a.tab->exploreItems(a.ui.noConflictTree);
  CHECK(fake::calls.isEmpty() && g_explored.isEmpty());

  // the entries do what they say
  a.select(a.ui.noConflictTree, {"textures/t.dds"});
  picker.choose = {"&Preview"};
  a.menu(a.ui.noConflictTree);
  CHECK(fake::calls == N{"preview t.dds"});
  fake::calls.clear();

  picker.choose = {"Open with &VFS"};
  a.menu(a.ui.noConflictTree);
  CHECK(fake::calls == N{"run t.dds vfs"});
  fake::calls.clear();

  picker.choose = {"Show in &folder"};
  a.menu(a.ui.noConflictTree);
  CHECK(g_explored.size() == 1 &&
        QDir::fromNativeSeparators(g_explored[0]) == mod("A", "textures/t.dds"));

  // a double click opens, or previews when they open previews
  a.ui.noConflictTree->doubleClicked(a.ui.noConflictTree->currentIndex());
  CHECK(fake::calls == N{"run t.dds plain"});
  fake::calls.clear();
  a.core.settings().m_interface.previews = true;
  a.ui.noConflictTree->doubleClicked(a.ui.noConflictTree->currentIndex());
  CHECK(fake::calls == N{"preview t.dds"});
  a.core.settings().m_interface.previews = false;
  fake::calls.clear();

  // Go to names the other mod
  QSignalSpy opened(a.tab.get(), &ModInfoDialogTab::modOpen);
  a.select(a.ui.overwrittenTree, {"shared.esp"});
  a.tab->showContextMenu(
      a.ui.overwrittenTree->visualRect(a.ui.overwrittenTree->currentIndex()).center(),
      a.ui.overwrittenTree);
  CHECK(opened.isEmpty());

  // empty space: no menu, whatever stayed selected
  const int before = picker.menus;
  a.tab->showContextMenu(QPoint(5, 5000), a.ui.overwrittenTree);
  CHECK(picker.menus == before);
}

void testHide()
{
  fresh();
  Rig a("A");
  MenuPicker picker;
  kit::DialogCloser boxes;

  // a losing file: the mod's own copy is renamed, the winner's stays
  a.select(a.ui.overwrittenTree, {"shared.esp"});
  picker.choose = {"&Hide"};
  a.menu(a.ui.overwrittenTree);
  CHECK(!QFileInfo::exists(mod("A", "shared.esp")));
  CHECK(kit::read(mod("A", "shared.esp.mohidden")) == "A shared");
  CHECK(kit::read(mod("B", "shared.esp")) == "B shared");
  CHECK(a.modified->size() == 1);
  CHECK(boxes.texts.empty());

  // several at once
  a.select(a.ui.noConflictTree, {"own.esp", "textures/t.dds"});
  a.tab->changeItemsVisibility(a.ui.noConflictTree, false);
  CHECK(kit::read(mod("A", "own.esp.mohidden")) == "A own");
  CHECK(kit::read(mod("A", "textures/t.dds.mohidden")) == "A t");
  CHECK(a.modified->size() == 2);

  // nothing selected: nothing renamed, nothing to refresh
  a.ui.noConflictTree->selectionModel()->clearSelection();
  a.tab->changeItemsVisibility(a.ui.noConflictTree, false);
  CHECK(a.modified->size() == 2);
  // Un-hide on visible files skips them
  a.select(a.ui.noConflictTree, {"tool.exe"});
  a.tab->changeItemsVisibility(a.ui.noConflictTree, true);
  CHECK(QFileInfo::exists(mod("A", "tool.exe")));
  CHECK(a.modified->size() == 2);
}

// a hidden copy that is already there: the user decides; Cancel stops the rest
void testHideOverHidden()
{
  fresh();
  kit::write(mod("A", "own.esp.mohidden"), "older hidden");
  kit::write(mod("A", "tool.exe.mohidden"), "older tool");
  Rig a("A");

  {
    kit::DialogCloser boxes;
    boxes.answers = {QMessageBox::No};
    a.select(a.ui.noConflictTree, {"own.esp"});
    a.tab->changeItemsVisibility(a.ui.noConflictTree, false);
    CHECK(boxes.texts.size() == 1);
    CHECK(kit::read(mod("A", "own.esp")) == "A own");
    CHECK(kit::read(mod("A", "own.esp.mohidden")) == "older hidden");
    CHECK(a.modified->isEmpty());
  }
  {
    // two files, the first one asks: Cancel leaves both
    kit::DialogCloser boxes;
    boxes.answers = {QMessageBox::Cancel};
    a.select(a.ui.noConflictTree, {"own.esp", "tool.exe", "textures/t.dds"});
    a.tab->changeItemsVisibility(a.ui.noConflictTree, false);
    CHECK(boxes.texts.size() == 1);
    CHECK(kit::read(mod("A", "own.esp")) == "A own");
    CHECK(kit::read(mod("A", "tool.exe")) == "MZ");
    CHECK(kit::read(mod("A", "textures/t.dds")) == "A t");
    CHECK(a.modified->isEmpty());
  }
  {
    kit::DialogCloser boxes;
    boxes.answers = {QMessageBox::Yes};
    a.select(a.ui.noConflictTree, {"own.esp"});
    a.tab->changeItemsVisibility(a.ui.noConflictTree, false);
    CHECK(!QFileInfo::exists(mod("A", "own.esp")));
    CHECK(kit::read(mod("A", "own.esp.mohidden")) == "A own");
    CHECK(a.modified->size() == 1);
  }
}

// the advanced list on screen: its own page of the tabs
void showAdvanced(Rig& r)
{
  r.ui.tabWidget->addTab(r.ui.tabConflictsTabs, "Conflicts");
  auto* general = new QWidget;
  r.ui.tabConflictsTabs->addTab(general, "General");
  auto* page = new QWidget;
  auto* lay  = new QVBoxLayout(page);
  lay->addWidget(r.ui.conflictsAdvancedList);
  r.ui.tabConflictsTabs->addTab(page, "Advanced");
  r.ui.tabWidget->setCurrentWidget(r.ui.tabConflictsTabs);
  r.ui.tabConflictsTabs->setCurrentWidget(page);
  QApplication::processEvents();
}

// "file | before | after" of every row of the advanced list
QStringList advancedRows(Rig& r)
{
  QStringList result;
  auto* model = r.ui.conflictsAdvancedList->model();
  for (int row = 0; row < model->rowCount(); ++row) {
    const auto text = [&](int column) {
      return model->index(row, column).data().toString();
    };
    result << QDir::fromNativeSeparators(text(1)) + " | " + text(0) + " | " + text(2);
  }
  result.sort(Qt::CaseInsensitive);
  return result;
}

FileEntryPtr fileOf(Rig& r, const std::wstring& modName, const QString& relative)
{
  for (const auto& file : r.root->getOriginByName(modName).getFiles()) {
    QString path =
        QDir::fromNativeSeparators(QString::fromStdWString(file->getRelativePath()));
    if (path == "/" + relative) {
      return file;
    }
  }
  CHECK(false);
  return {};
}

int originID(Rig& r, const std::wstring& modName)
{
  return r.root->getOriginByName(modName).getID();
}

// a list of the test's own, for rows the tab's lists never hold
struct OwnList
{
  QTreeView tree;
  QSortFilterProxyModel proxy;
  ConflictListModel* model = nullptr;

  OwnList()
  {
    tree.setSelectionMode(QAbstractItemView::ExtendedSelection);
    tree.setSelectionBehavior(QAbstractItemView::SelectRows);
    model = new NoConflictListModel(&tree);
  }

  void add(const QString& path, bool alts = false, FileIndex index = 0)
  {
    model->add(ConflictItem({}, QFileInfo(path).fileName(), {}, index, path, alts, {},
                            false));
  }

  void show()
  {
    model->finished();
    proxy.setSourceModel(model);
    tree.setModel(&proxy);
    tree.resize(400, 400);
    tree.show();
    QApplication::processEvents();
  }

  QPoint first() { return tree.visualRect(proxy.index(0, 0)).center(); }
};

// a model that says it has one row more than it has
class GhostModel : public NoConflictListModel
{
public:
  using NoConflictListModel::NoConflictListModel;
  int rowCount(const QModelIndex& parent = {}) const override
  {
    return parent.isValid() ? 0 : NoConflictListModel::rowCount(parent) + 1;
  }
};

int logged(const std::string& text)
{
  return static_cast<int>(std::count_if(
      kit::logLines().begin(), kit::logLines().end(), [&](const std::string& line) {
        return line.find(text) != std::string::npos;
      }));
}

// several mods give the same file: who wins and who loses, in every list
void testAlternatives()
{
  fresh();
  for (const QString name : {"C", "D", "E"}) {
    kit::write(mod(name, "shared.esp"), name.toUtf8() + " shared");
  }
  kit::write(mod("C", "c.esp"), "c");
  Rig c("C", {"A", "B", "C", "D", "E"});

  // the overwritten list names the winner
  CHECK(Rig::rows(c.ui.overwrittenTree) == N{"shared.esp"});
  CHECK(c.ui.overwrittenTree->model()->index(0, 1).data().toString() == "E");

  showAdvanced(c);
  c.tab->selected();
  CHECK(advancedRows(c) == N{"shared.esp | B | D"});

  // all of them, and the winner last
  c.ui.conflictsAdvancedShowAll->click();
  CHECK(advancedRows(c) == N{"shared.esp | A, B | D, E"});

  // with and without the files no other mod has
  c.ui.conflictsAdvancedShowNoConflict->click();
  CHECK(advancedRows(c) == N({"c.esp |  | ", "shared.esp | A, B | D, E"}));
  c.ui.conflictsAdvancedShowNoConflict->click();
  CHECK(advancedRows(c) == N{"shared.esp | A, B | D, E"});

  c.ui.conflictsAdvancedShowNearest->click();
  CHECK(advancedRows(c) == N{"shared.esp | B | D"});

  // the winner: what it overwrites
  Rig e("E", {"A", "B", "C", "D", "E"});
  CHECK(Rig::rows(e.ui.overwriteTree) == N{"shared.esp"});
  CHECK(e.ui.overwriteTree->model()->index(0, 1).data().toString() == "A, B, C, D");
  showAdvanced(e);
  e.tab->selected();
  CHECK(advancedRows(e) == N{"shared.esp | D | "});
  e.ui.conflictsAdvancedShowAll->click();
  CHECK(advancedRows(e) == N{"shared.esp | A, B, C, D | "});

  // the last of those it loses to: the winner is the nearest after it
  Rig d("D", {"A", "B", "C", "D", "E"});
  showAdvanced(d);
  d.tab->selected();
  CHECK(advancedRows(d) == N{"shared.esp | C | E"});
  // several on both sides
  Rig b("B", {"A", "B", "C", "D", "E"});
  showAdvanced(b);
  b.ui.conflictsAdvancedShowAll->click();
  CHECK(advancedRows(b) == N{"shared.esp | A | C, D, E"});
  // the first of them: nothing before it
  Rig a("A", {"A", "B", "C"});
  showAdvanced(a);
  a.tab->selected();
  CHECK(advancedRows(a).contains("shared.esp |  | B"));

  // Go to: every other mod that has the file, by name
  MenuPicker picker;
  QSignalSpy opened(c.tab.get(), &ModInfoDialogTab::modOpen);
  c.ui.tabConflictsTabs->setCurrentIndex(0);
  c.select(c.ui.overwrittenTree, {"shared.esp"});
  picker.choose = {"&Go to>D"};
  c.tab->showContextMenu(
      c.ui.overwrittenTree->visualRect(c.ui.overwrittenTree->currentIndex()).center(),
      c.ui.overwrittenTree);
  CHECK(picker.sub == N({"A", "B", "D", "E"}));
  CHECK(opened.size() == 1 && opened[0][0].toString() == "D");
}

// an "&" in a mod's name is part of the name, not an accelerator
void testAmpersand()
{
  fresh();
  kit::write(mod("Arms & Armor", "shared.esp"), "AA");
  Rig a("A", {"A", "Arms & Armor"});
  MenuPicker picker;
  QSignalSpy opened(a.tab.get(), &ModInfoDialogTab::modOpen);
  a.select(a.ui.overwrittenTree, {"shared.esp"});
  picker.choose = {"&Go to>Arms && Armor"};
  a.menu(a.ui.overwrittenTree);
  CHECK(picker.sub == N{"Arms && Armor"});
  CHECK(opened.size() == 1 && opened[0][0].toString() == "Arms & Armor");
}

void testActivatedRow()
{
  fresh();
  kit::write(mod("A", "other.esp"), "A");
  kit::write(mod("B", "other.esp"), "B");
  Rig a("A");
  Rig b("B");

  auto* files = a.ui.noConflictTree;
  a.select(files, {"textures/t.dds"});
  const auto texture = files->currentIndex();
  a.select(files, {"textures/t.dds", "own.esp"});
  const auto current = files->currentIndex();
  CHECK(files->selectionModel()->selectedRows().size() == 2);
  CHECK(texture.isValid() && texture != current);
  files->doubleClicked(texture);
  // Windows can emit both signals for one gesture. Only one should dispatch.
  files->activated(texture);
  CHECK(fake::calls == N{"run t.dds plain"});
  fake::calls.clear();

  a.plugins.previews = {"dds"};
  a.core.settings().m_interface.previews = true;
  files->doubleClicked(texture);
  CHECK(fake::calls == N{"preview t.dds"});
  CHECK(files->currentIndex() == current);
  CHECK(files->selectionModel()->selectedRows().size() == 2);
  fake::calls.clear();
  files->doubleClicked(QModelIndex());
  files->doubleClicked(a.ui.overwrittenTree->model()->index(0, 0));
  CHECK(fake::calls.isEmpty());

  files->selectionModel()->clearSelection();
  files->doubleClicked(texture);
  CHECK(fake::calls == N{"preview t.dds"});
  CHECK(!files->selectionModel()->hasSelection());
  fake::calls.clear();

  // A double click can also land on a row outside the retained selection.
  a.select(files, {"own.esp"});
  files->doubleClicked(texture);
  CHECK(fake::calls == N{"preview t.dds"});
  fake::calls.clear();
  a.core.settings().m_interface.previews = false;
  a.select(files, {"tool.exe"});
  files->doubleClicked(files->currentIndex());
  CHECK(fake::calls == N{"run tool.exe plain"});
  fake::calls.clear();

  // Both conflict lists can be activated in the other mod's column.
  for (auto* tree : {a.ui.overwrittenTree, b.ui.overwriteTree}) {
    tree->selectAll();
    CHECK(tree->selectionModel()->selectedRows().size() == 2);
    const auto row = tree->model()->index(0, 1);
    tree->doubleClicked(row);
    CHECK(fake::calls == N{"run " + row.siblingAtColumn(0).data().toString() + " plain"});
    fake::calls.clear();
  }

  // A filter can put source row 1 in the first visible row.
  OwnList filtered;
  filtered.add(mod("A", "own.esp"));
  filtered.add(mod("A", "tool.exe"));
  filtered.show();
  auto* previous = files->model();
  const auto name = filtered.model->index(1, 0).data().toString();
  filtered.proxy.setFilterFixedString(name);
  files->setModel(&filtered.proxy);
  CHECK(files->model()->rowCount() == 1);
  files->doubleClicked(files->model()->index(0, 0));
  CHECK(fake::calls == N{"run " + name + " plain"});
  files->setModel(previous);
}

// files in archives: counted apart, in italics, and nothing to do with them on disk
void testArchives()
{
  fresh();
  kit::write(mod("A", "packed.dds"), "x");
  kit::write(mod("A", "only.dds"), "x");
  kit::write(mod("A", "under.dds"), "x");
  kit::write(mod("B", "packed.dds"), "x");
  kit::write(mod("B", "under.dds"), "x");
  Rig a("A");
  const int idA = originID(a, L"A");
  const int idB = originID(a, L"B");

  // packed.dds: both have it in an archive, A's wins
  auto packed = fileOf(a, L"A", "packed.dds");
  packed->removeOrigin(idA);
  packed->removeOrigin(idB);
  packed->addOrigin(idB, FILETIME{}, L"B.bsa", 1);
  packed->addOrigin(idA, FILETIME{}, L"A.bsa", 2);
  packed->sortOrigins();
  // only.dds: in A's archive, no other mod
  auto only = fileOf(a, L"A", "only.dds");
  only->removeOrigin(idA);
  only->addOrigin(idA, FILETIME{}, L"A.bsa", 2);
  // under.dds: B's loose file wins over A's archive
  auto under = fileOf(a, L"A", "under.dds");
  under->removeOrigin(idA);
  under->addOrigin(idA, FILETIME{}, L"A.bsa", 2);

  a.core.features.archives = true;
  a.tab->update();
  CHECK(Rig::rows(a.ui.overwriteTree) == N{"packed.dds"});
  CHECK(Rig::rows(a.ui.noConflictTree).contains("only.dds"));
  CHECK(Rig::rows(a.ui.overwrittenTree) == N({"shared.esp", "under.dds"}));

  // winning: 1 file, of an archive (3 of the 6 are); losing: 1 loose and 1 archived
  const QString winning = a.ui.overwriteCount->toolTip();
  CHECK(winning.contains("Archive files:"));
  CHECK(winning.contains("<td align=right>1</td><td align=right>3</td>"
                         "<td align=right>33.33%</td>"));
  const QString losing = a.ui.overwrittenCount->toolTip();
  CHECK(losing.contains("Combined:"));
  CHECK(losing.contains("<td align=right>2</td><td align=right>7</td>"));

  // the archived rows are in italics and can't be hidden, opened or shown
  MenuPicker picker;
  a.select(a.ui.overwriteTree, {"packed.dds"});
  CHECK(a.ui.overwriteTree->currentIndex().data(Qt::FontRole).value<QFont>().italic());
  a.menu(a.ui.overwriteTree);
  CHECK(picker.disabled.contains("&Hide"));
  CHECK(picker.disabled.contains("Show in &folder"));
  CHECK(picker.disabled.contains("&Preview"));
  CHECK(picker.bold.isEmpty() && !picker.entries.contains("&Open"));

  // The fake origins have loose namesakes on disk. Neither route may run one.
  fake::calls.clear();
  a.ui.overwriteTree->doubleClicked(a.ui.overwriteTree->currentIndex());
  a.tab->openItems(a.ui.overwriteTree, true);
  a.tab->previewItems(a.ui.overwriteTree);
  a.tab->exploreItems(a.ui.overwriteTree);
  CHECK(fake::calls.isEmpty() && g_explored.isEmpty());
  a.select(a.ui.overwrittenTree, {"shared.esp", "under.dds"});
  a.ui.overwrittenTree->doubleClicked(a.ui.overwrittenTree->currentIndex());
  CHECK(fake::calls.isEmpty());
  a.select(a.ui.noConflictTree, {"own.esp", "only.dds"});
  const auto packedOnly = a.ui.noConflictTree->currentIndex();
  a.plugins.previews = {"dds"};
  a.core.settings().m_interface.previews = true;
  a.ui.noConflictTree->doubleClicked(packedOnly);
  CHECK(fake::calls.isEmpty());
  a.plugins.archivePreviews = {"dds"};
  a.ui.noConflictTree->doubleClicked(packedOnly);
  CHECK(fake::calls == N{"preview only.dds"});
  fake::calls.clear();
  a.core.settings().m_interface.previews = false;
  a.ui.noConflictTree->doubleClicked(packedOnly);
  CHECK(fake::calls.isEmpty());

  // A supported archive preview remains available on request. Only the
  // preference determines whether activation previews it automatically.
  picker.choose = {"&Preview"};
  a.menu(a.ui.overwriteTree);
  CHECK(!picker.disabled.contains("&Preview") && picker.bold.isEmpty());
  CHECK(fake::calls == N{"preview packed.dds"});
  fake::calls.clear();
  a.core.settings().m_interface.previews = true;
  a.menu(a.ui.overwriteTree);
  CHECK(picker.bold == "&Preview");
  a.core.settings().m_interface.previews = false;

  showAdvanced(a);
  a.tab->selected();
  auto* list = a.ui.conflictsAdvancedList;
  list->selectAll();
  CHECK(list->selectionModel()->selectedRows().size() >= 3);
  const auto find = [list](const QString& name) {
    for (int i = 0; i < list->model()->rowCount(); ++i) {
      const auto item = list->model()->index(i, 1);
      if (item.data().toString() == name) {
        return item;
      }
    }
    return QModelIndex();
  };
  const auto archived = find("under.dds");
  CHECK(archived.isValid());
  list->activated(archived);
  CHECK(fake::calls.isEmpty());
  const auto loose = find("shared.esp");
  CHECK(loose.isValid());
  list->doubleClicked(loose);
  list->activated(loose);
  CHECK(fake::calls == N{"run shared.esp plain"});
  fake::calls.clear();
  a.core.settings().m_interface.previews = true;
  list->activated(archived.siblingAtColumn(2));
  CHECK(fake::calls == N{"preview under.dds"});
  a.core.settings().m_interface.previews = false;

  // a mod with archived files only has no loose file to take a share of
  fresh();
  Rig b("B", {"B"});
  b.core.features.archives = true;
  for (const QString name : {"shared.esp", "extra.esp"}) {
    auto file = fileOf(b, L"B", name);
    file->removeOrigin(originID(b, L"B"));
    file->addOrigin(originID(b, L"B"), FILETIME{}, L"B.bsa", 1);
  }
  b.tab->update();
  CHECK(b.ui.noConflictCount->intValue() == 2);
  CHECK(b.ui.noConflictCount->toolTip().contains(
      "<td align=right>0</td><td align=right>0</td><td align=right>0.00%</td>"));
}

// a file the mod's list names although the mod is none of its origins is left out
void testBrokenStructure()
{
  fresh();
  kit::write(mod("C", "shared.esp"), "C");
  Rig a("A", {"A", "B", "C"});
  const auto foreign = fileOf(a, L"B", "extra.esp");
  const auto both    = fileOf(a, L"B", "shared.esp");
  both->removeOrigin(originID(a, L"A"));
  a.root->getOriginByName(L"A").addFile(foreign->getIndex());
  showAdvanced(a);
  kit::logLines().clear();
  a.tab->update();
  CHECK(!Rig::rows(a.ui.overwrittenTree).contains("extra.esp"));
  CHECK(!Rig::rows(a.ui.overwrittenTree).contains("shared.esp"));
  for (const QString& row : advancedRows(a)) {
    CHECK(!row.startsWith("shared.esp"));
  }
  CHECK(logged("not found in the list of origins") >= 3);
}

// what the tab saves comes back; a column wider than the file would leave room for doesn't
void testState()
{
  fresh();
  Settings& s  = Settings::instance();
  s.m_geometry = {};
  s.m_widgets  = {};
  {
    Rig a("A");
    showAdvanced(a);
    a.tab->restoreState(s);  // nothing saved yet: the widths of a new window
    CHECK(a.ui.overwriteTree->header()->sectionSize(1) == 240);
    CHECK(a.ui.overwrittenTree->header()->sectionSize(1) == 240);
    CHECK(a.ui.conflictsAdvancedList->header()->sectionSize(0) == 200);
    CHECK(a.ui.conflictsAdvancedList->header()->sectionSize(2) == 200);
    CHECK(a.ui.overwriteTree->header()->sectionResizeMode(0) == QHeaderView::Stretch);
    CHECK(a.ui.conflictsAdvancedList->header()->sectionResizeMode(1) ==
          QHeaderView::Stretch);

    a.ui.tabConflictsTabs->setCurrentIndex(1);
    a.ui.overwriteTree->header()->resizeSection(1, 130);
    a.ui.overwrittenTree->header()->resizeSection(1, 600);
    a.ui.conflictsAdvancedList->header()->resizeSection(0, 150);
    a.ui.conflictsAdvancedList->header()->resizeSection(2, 500);
    a.ui.conflictsAdvancedShowAll->click();
    a.ui.conflictsAdvancedShowNoConflict->setChecked(true);
    a.ui.overwriteExpander->click();   // closed
    a.ui.noConflictExpander->click();  // opened
    a.tab->saveState(s);
  }
  CHECK(s.m_widgets.values.value("tabs") == 1);
  {
    Rig a("A");
    showAdvanced(a);
    a.ui.tabConflictsTabs->setCurrentIndex(0);
    CHECK(a.ui.noConflictTree->isHidden());
    a.tab->restoreState(s);
    CHECK(a.ui.tabConflictsTabs->currentIndex() == 1);
    CHECK(a.ui.overwriteTree->isHidden());
    CHECK(!a.ui.noConflictTree->isHidden());
    CHECK(a.ui.overwriteTree->header()->sectionSize(1) == 130);
    CHECK(a.ui.overwrittenTree->header()->sectionSize(1) == 240);
    CHECK(a.ui.conflictsAdvancedList->header()->sectionSize(0) == 150);
    CHECK(a.ui.conflictsAdvancedList->header()->sectionSize(2) == 200);
    CHECK(a.ui.conflictsAdvancedShowAll->isChecked());
    CHECK(a.ui.conflictsAdvancedShowNoConflict->isChecked());
    CHECK(!a.ui.conflictsAdvancedShowNearest->isChecked());

    // an expander that opens slides its list in, one that closes doesn't
    QApplication::processEvents();
    g_pagedIn.clear();
    a.ui.overwriteExpander->click();
    QApplication::processEvents();
    CHECK(g_pagedIn == QList<QWidget*>{a.ui.overwriteTree});
    a.ui.overwriteExpander->click();
    QApplication::processEvents();
    CHECK(g_pagedIn.size() == 1);

    // cleared: empty lists and counters, nothing to show
    a.tab->clear();
    CHECK(Rig::rows(a.ui.noConflictTree).isEmpty());
    CHECK(a.ui.noConflictCount->intValue() == 0);
    CHECK(!a.tab->hasData());
    CHECK(a.tab->canHandleUnmanaged());
    a.tab->selected();
    CHECK(a.ui.conflictsAdvancedList->model()->rowCount() == 0);
  }
  s.m_geometry = {};
  s.m_widgets  = {};
}

// every list answers a double click and a right click; the advanced one an activation
void testEveryList()
{
  fresh();
  Rig a("A");
  Rig b("B");
  MenuPicker picker;

  fake::calls.clear();
  b.select(b.ui.overwriteTree, {"shared.esp"});
  b.ui.overwriteTree->doubleClicked(b.ui.overwriteTree->currentIndex());
  CHECK(fake::calls == N{"run shared.esp plain"});
  b.menu(b.ui.overwriteTree);
  CHECK(picker.menus == 1 && picker.entries.contains("&Open"));
  CHECK(picker.bold == "&Open");
  fake::calls.clear();
  picker.choose = {"&Open"};
  b.menu(b.ui.overwriteTree);
  CHECK(fake::calls == N{"run shared.esp plain"});
  fake::calls.clear();

  a.select(a.ui.overwrittenTree, {"shared.esp"});
  a.ui.overwrittenTree->doubleClicked(a.ui.overwrittenTree->currentIndex());
  CHECK(fake::calls == N{"run shared.esp plain"});
  fake::calls.clear();

  // the preview first, when a double click previews
  a.plugins.previews                      = {"dds"};
  Settings::instance().m_interface.previews = true;
  a.select(a.ui.noConflictTree, {"textures/t.dds"});
  a.menu(a.ui.noConflictTree);
  CHECK(picker.entries.indexOf("&Preview") == 0 && picker.entries.indexOf("&Open") == 1);
  CHECK(picker.bold == "&Preview");
  Settings::instance().m_interface.previews = false;
  a.menu(a.ui.noConflictTree);
  CHECK(picker.entries.indexOf("&Open") == 0 && picker.entries.indexOf("&Preview") == 1);

  showAdvanced(a);
  a.tab->selected();
  auto* list              = a.ui.conflictsAdvancedList;
  const QModelIndex first = list->model()->index(0, 0);
  list->selectionModel()->select(
      first, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
  const QString name = QFileInfo(QDir::fromNativeSeparators(
                                     list->model()->index(0, 1).data().toString()))
                           .fileName();
  fake::calls.clear();
  list->activated(first);
  CHECK(fake::calls == N{"run " + name + " plain"});
  const int before = picker.menus;
  emit list->customContextMenuRequested(list->visualRect(first).center());
  CHECK(picker.menus == before + 1);

  // a right click on a row when nothing is selected: no menu
  a.ui.noConflictTree->selectionModel()->clearSelection();
  const QModelIndex row = a.ui.noConflictTree->model()->index(0, 0);
  a.tab->showContextMenu(a.ui.noConflictTree->visualRect(row).center(),
                         a.ui.noConflictTree);
  CHECK(picker.menus == before + 1);

  // what a half of the tab asks for with modOpen reaches the window
  QSignalSpy opened(a.tab.get(), &ModInfoDialogTab::modOpen);
  emit a.tab->m_general.modOpen("from general");
  emit a.tab->m_advanced.modOpen("from advanced");
  CHECK(opened.size() == 2 && opened[0][0].toString() == "from general" &&
        opened[1][0].toString() == "from advanced");
}

// many rows at once: the menu offers both without looking at each, and Un-hide only
// renames what is hidden
void testManyRows()
{
  fresh();
  for (int i = 0; i < 60; ++i) {
    kit::write(mod("A", QString("f%1.txt").arg(i, 2, 10, QChar('0'))), "x");
  }
  Rig a("A");
  MenuPicker picker;
  kit::DialogCloser boxes;
  a.ui.noConflictTree->selectAll();
  CHECK(a.ui.noConflictTree->selectionModel()->selectedRows().size() >= 60);
  CHECK(smallSelectionSize(a.ui.noConflictTree) ==
        std::numeric_limits<std::size_t>::max());
  picker.choose = {"&Un-hide"};
  a.menu(a.ui.noConflictTree);
  CHECK(!picker.disabled.contains("&Hide"));
  CHECK(!picker.disabled.contains("&Un-hide"));
  CHECK(picker.disabled.contains("Show in &folder"));
  CHECK(a.modified->isEmpty());
  CHECK(QFileInfo::exists(mod("A", "f00.txt")) &&
        QFileInfo::exists(mod("A", "f59.txt")));

  a.ui.noConflictTree->selectAll();
  a.tab->changeItemsVisibility(a.ui.noConflictTree, false);
  CHECK(QFileInfo::exists(mod("A", "f00.txt.mohidden")) &&
        QFileInfo::exists(mod("A", "f59.txt.mohidden")));
  CHECK(!QFileInfo::exists(mod("A", "f00.txt")));
  CHECK(a.modified->size() == 1);
  CHECK(boxes.texts.empty());

  // hidden files in a list: Un-hide gives them their names back; a visible one beside
  // them stays
  kit::write(mod("A", "x.esp.mohidden"), "x");
  kit::write(mod("A", "y.esp.mohidden"), "y");
  kit::write(mod("A", "z.esp"), "z");
  OwnList own;
  own.add(mod("A", "x.esp.mohidden"));
  own.add(mod("A", "y.esp.mohidden"));
  own.add(mod("A", "z.esp"));
  own.show();
  own.tree.selectAll();
  // Hide skips what is hidden already
  kit::logLines().clear();
  OwnList hidden;
  hidden.add(mod("A", "x.esp.mohidden"));
  hidden.show();
  hidden.tree.selectAll();
  a.tab->changeItemsVisibility(&hidden.tree, false);
  CHECK(logged("cannot hide x.esp.mohidden, skipping") == 1);
  CHECK(kit::read(mod("A", "x.esp.mohidden")) == "x");
  CHECK(!QFileInfo::exists(mod("A", "x.esp.mohidden.mohidden")));
  CHECK(a.modified->size() == 1);
  picker.choose = {"&Un-hide"};
  a.tab->showContextMenu(own.first(), &own.tree);
  CHECK(!picker.disabled.contains("&Un-hide") && !picker.disabled.contains("&Hide"));
  CHECK(kit::read(mod("A", "x.esp")) == "x");
  CHECK(kit::read(mod("A", "y.esp")) == "y");
  CHECK(kit::read(mod("A", "z.esp")) == "z");
  CHECK(!QFileInfo::exists(mod("A", "x.esp.mohidden")));
  CHECK(a.modified->size() == 2);

  // a hidden file whose name is taken: both stay when the answer is No
  kit::write(mod("A", "x.esp.mohidden"), "older x");
  OwnList again;
  again.add(mod("A", "x.esp.mohidden"));
  again.show();
  again.tree.selectAll();
  boxes.answers = {QMessageBox::No};
  a.tab->changeItemsVisibility(&again.tree, true);
  CHECK(boxes.texts.size() == 1);
  CHECK(kit::read(mod("A", "x.esp")) == "x");
  CHECK(kit::read(mod("A", "x.esp.mohidden")) == "older x");
  CHECK(a.modified->size() == 2);
}

// lists that aren't the tab's, or rows it can't answer for: nothing is done
void testForeignLists()
{
  fresh();
  Rig a("A");
  MenuPicker picker;
  kit::logLines().clear();
  fake::calls.clear();

  QStandardItemModel bare;
  bare.appendRow(new QStandardItem("own.esp"));
  QSortFilterProxyModel proxy;
  proxy.setSourceModel(&bare);
  QTreeView plain;
  plain.setSelectionMode(QAbstractItemView::ExtendedSelection);
  plain.setSelectionBehavior(QAbstractItemView::SelectRows);
  plain.resize(200, 200);
  plain.show();
  for (QAbstractItemModel* model :
       {static_cast<QAbstractItemModel*>(&bare),
        static_cast<QAbstractItemModel*>(&proxy)}) {
    plain.setModel(model);
    plain.selectAll();
    QApplication::processEvents();
    a.tab->openItems(&plain, false);
    a.tab->changeItemsVisibility(&plain, false);
    a.tab->showContextMenu(plain.visualRect(model->index(0, 0)).center(), &plain);
  }

  CHECK(fake::calls.isEmpty());
  CHECK(picker.menus == 0);
  CHECK(a.modified->isEmpty());
  CHECK(QFileInfo::exists(mod("A", "own.esp")));
  CHECK(logged("tree doesn't have a SortProxyModel") >= 3);
  CHECK(logged("tree doesn't have a ConflictListModel") >= 3);

  // a row past the model's files
  OwnList ghost;
  ghost.model = new GhostModel(&ghost.tree);
  ghost.show();
  ghost.tree.selectAll();
  a.tab->showContextMenu(ghost.first(), &ghost.tree);
  CHECK(picker.menus == 0);

  // a file the structure no longer knows: nowhere to go to
  OwnList unknown;
  unknown.add(mod("A", "own.esp"), true, 99999);
  unknown.show();
  unknown.tree.selectAll();
  a.tab->showContextMenu(unknown.first(), &unknown.tree);
  CHECK(picker.menus == 1 && picker.entries.contains("&Go to") && picker.sub.isEmpty());

  // nor for a mod that has no place in the structure
  a.select(a.ui.overwrittenTree, {"shared.esp"});
  const QPoint at =
      a.ui.overwrittenTree->visualRect(a.ui.overwrittenTree->currentIndex()).center();
  a.tab->setMod(a.info, nullptr);
  a.tab->showContextMenu(at, a.ui.overwrittenTree);
  CHECK(picker.menus == 2 && picker.sub.isEmpty());
}
}  // namespace

int main(int argc, char** argv)
{
  kit::redirect(argc, argv);
  QApplication app(argc, argv);
  kit::captureLog("conflictstab_test");

  testLists();
  testMenus();
  testHide();
  testHideOverHidden();
  testAlternatives();
  testAmpersand();
  testActivatedRow();
  testArchives();
  testBrokenStructure();
  testState();
  testEveryList();
  testManyRows();
  testForeignLists();

  return kit::finish("conflictstab_test");
}
