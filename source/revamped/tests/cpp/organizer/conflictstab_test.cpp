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

namespace FluentMotion
{
void pageIn(QWidget*, int) {}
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
  return !isArchive && pc.previews.contains(QFileInfo(filename).suffix().toLower());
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

// the settings are asked for interface()
#undef interface
#define Explore testExplore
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
  std::deque<QString> choose;
  QStringList entries;
  QStringList disabled;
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
        if (a->text() == wanted) {
          target = a;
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
  a.menu(a.ui.overwrittenTree);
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

  return kit::finish("conflictstab_test");
}
