// MO2 Revamped: tests for filetree.cpp and datatab.cpp (not shipped), the Data tab: hiding and
// un-hiding files (which renames the real files), opening, previewing and running them, adding
// one as a program, showing it in Explorer, opening its mod, the right-click menus, saving the
// list as text, and the tab's options and filter. Real files in the temp folder read into a real
// directory structure under the real model and the real renamer; the core, the mods, the program
// runner, the programs list and the settings are stand-ins (filetree_fakes.h). Explorer, the
// shell's menu and the save picker are stand-ins: filetree.cpp is part of this source.
// Build and run: coverage.ps1 -Only organizer -OnlyTests filetree_test
#include "modinfodialogfwd.h"
#include <QObject>

// the shell menu is asked for directly: its stand-in keeps what it was given
#define private public
#include "filetree.h"
#undef private

#include "datatab.h"
#include "envshell.h"
#include "filetreeitem.h"
#include "filetreemodel.h"
#include "menuutils.h"
#include "shared/directoryentry.h"
#include "shared/fileentry.h"
#include "shared/fileregister.h"
#include "shared/filesorigin.h"
#include "startupdiagnostics.h"
#include "testdialogs.h"
#include "testkit.h"
#include "testlog.h"
#include "ui_mainwindow.h"   // fixtures/datatab: only the widgets the Data tab uses

#include <iplugingame.h>
#include <log.h>
#include <utility.h>
#include <widgetutility.h>

#include <QApplication>
#include <QFileDialog>
#include <QInputDialog>
#include <QMainWindow>
#include <QMenu>
#include <QSignalSpy>
#include <QSortFilterProxyModel>
#include <QTest>
#include <QTimer>
#include <QTreeView>
#include <QVBoxLayout>

#include <deque>
#include <functional>

void setExceptionHandlers() {}

QString UnmanagedModName()
{
  return "<Unmanaged>";
}

void setStartupDiagnosticPhase(const char*) noexcept {}

bool canPreviewFile(const PluginContainer& pc, bool isArchive, const QString& filename)
{
  return pc.previewGenerator().previewSupported(QFileInfo(filename).suffix().toLower(),
                                                isArchive);
}

bool canRunFile(bool isArchive, const QString& filename)
{
  return !isArchive && filename.endsWith(".exe", Qt::CaseInsensitive);
}

bool canOpenFile(bool isArchive, const QString&)
{
  return !isArchive;
}

namespace spawn
{
FileExecutionTypes getFileExecutionType(const QFileInfo& target)
{
  return target.suffix().compare("exe", Qt::CaseInsensitive) == 0
             ? FileExecutionTypes::Executable
             : FileExecutionTypes::Other;
}

FileExecutionContext getFileExecutionContext(QWidget*, const QFileInfo& target)
{
  return {target, QString(), getFileExecutionType(target)};
}
}  // namespace spawn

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

// ---- the shell's own menu and the save picker: only what they were given is kept (Windows'
// menu offers Delete, which must never run here)

namespace
{
struct ShellShown
{
  QStringList files;      // of a single menu
  QStringList captions;   // of a merged menu
  QString details;
  int single = 0, merged = 0;
  QMainWindow* window = nullptr;  // the one the last single menu was made for
};
ShellShown g_shell;
QString g_saveAs;
}  // namespace

namespace env
{
class TestShellMenu
{
public:
  explicit TestShellMenu(QMainWindow* window) : m_window(window) {}
  void addFile(QFileInfo info)
  {
    m_files << QDir::fromNativeSeparators(info.filePath());
  }
  int fileCount() const { return int(m_files.size()); }
  void exec(const QPoint&)
  {
    ++g_shell.single;
    g_shell.files  = m_files;
    g_shell.window = m_window;
  }

private:
  QMainWindow* m_window = nullptr;
  QStringList m_files;
};

class TestShellMenuCollection
{
public:
  explicit TestShellMenuCollection(QMainWindow*) {}
  void add(QString name, TestShellMenu) { g_shell.captions << name; }
  void addDetails(QString s) { g_shell.details = s; }
  void exec(const QPoint&) { ++g_shell.merged; }
};
}  // namespace env

struct TestFileDialog
{
  static QString getSaveFileName(QWidget*) { return g_saveAs; }
};

// filetree.cpp asks the settings for interface()
#undef interface
#define Explore testExplore
#define ShellMenu TestShellMenu
#define ShellMenuCollection TestShellMenuCollection
#define QFileDialog TestFileDialog
#include "filetree.cpp"
#undef QFileDialog
#undef ShellMenuCollection
#undef ShellMenu
#undef Explore

using namespace MOShared;

namespace
{
QString g_root;

std::wstring W(const QString& s)
{
  return QDir::toNativeSeparators(s).toStdWString();
}

QString game(const QString& file = {})
{
  return file.isEmpty() ? g_root + "/data" : g_root + "/data/" + file;
}

QString mod(const QString& name, const QString& file = {})
{
  return file.isEmpty() ? g_root + "/mods/" + name : g_root + "/mods/" + name + "/" + file;
}

// presses the entry of the open menu that is next in `choose` (none: closes it), and keeps
// what the last menu had
class MenuPicker : public QObject
{
public:
  std::deque<QString> choose;
  QStringList entries;
  QStringList disabled;
  QStringList bold;
  int menus = 0;
  // run after a menu closed, before its chosen entry is pressed
  std::function<void()> before;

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
          bold << a->text();
        }
        if (a->text() == wanted) {
          target = a;
        }
      }
      menu->close();
      if (target) {
        if (before) {
          before();
        }
        target->trigger();
      }
    });
    m_timer.start();
  }

private:
  QTimer m_timer;
};

// answers the name question with the next of `names` (none: cancels it) and presses the
// default button of the message boxes, keeping their texts
class Answerer : public QObject
{
public:
  std::deque<QString> names;
  std::deque<QMessageBox::StandardButton> buttons;
  QStringList texts;
  int asked = 0;

  Answerer()
  {
    m_timer.setInterval(10);
    connect(&m_timer, &QTimer::timeout, this, [this] {
      QWidget* w = QApplication::activeModalWidget();
      if (!w) {
        return;
      }
      if (auto* input = qobject_cast<QInputDialog*>(w)) {
        ++asked;
        if (names.empty()) {
          input->reject();
        } else {
          input->setTextValue(names.front());
          names.pop_front();
          input->accept();
        }
        return;
      }
      if (auto* box = qobject_cast<QMessageBox*>(w)) {
        texts << box->text();
        QAbstractButton* b = nullptr;
        if (!buttons.empty()) {
          b = box->button(buttons.front());
          buttons.pop_front();
        }
        if (!b) {
          b = box->defaultButton();
        }
        if (b) {
          b->click();
        } else {
          box->close();
        }
        return;
      }
      w->close();
    });
    m_timer.start();
  }

private:
  QTimer m_timer;
};

using N = QStringList;

// Explorer was asked for this file only (the item keeps its path with backslashes)
bool explored(const QString& path)
{
  return g_explored.size() == 1 &&
         QDir::fromNativeSeparators(g_explored[0]).compare(path, Qt::CaseInsensitive) == 0;
}

struct Rig
{
  OrganizerCore core;
  PluginContainer plugins;
  std::unique_ptr<DirectoryEntry> root;
  std::unique_ptr<QTreeView> view;
  std::unique_ptr<FileTree> tree;
  std::unique_ptr<QSignalSpy> modified;
  std::unique_ptr<QSignalSpy> modInfo;
  std::unique_ptr<QSignalSpy> programs;
  QStringList mods;

  explicit Rig(const QStringList& m = {"A"}) : mods(m)
  {
    fake::calls.clear();
    g_explored.clear();
    ModInfo::s_mods.clear();
    core.m_game.data = game();
    load();
    view = std::make_unique<QTreeView>();
    view->setSelectionMode(QAbstractItemView::ExtendedSelection);
    view->setSelectionBehavior(QAbstractItemView::SelectRows);
    view->setContextMenuPolicy(Qt::CustomContextMenu);
    tree = std::make_unique<FileTree>(core, plugins, view.get());
    tree->refresh();
    tree->ensureFullyLoaded();
    modified = std::make_unique<QSignalSpy>(tree.get(), &FileTree::originModified);
    modInfo  = std::make_unique<QSignalSpy>(tree.get(), &FileTree::displayModInformation);
    programs = std::make_unique<QSignalSpy>(tree.get(), &FileTree::executablesChanged);
  }

  // the structure as MO2 reads it again after a change
  void load()
  {
    DirectoryStats stats;
    auto next = std::make_unique<DirectoryEntry>(L"data", nullptr, 0);
    next->addFromOrigin(L"data", W(game()), 0, stats);
    int priority = 1;
    for (const QString& name : mods) {
      next->addFromOrigin(name.toStdWString(), W(mod(name)), priority++, stats);
    }
    next->getFileRegister()->sortOrigins();
    core.directory = next.get();
    root           = std::move(next);
  }

  void reload()
  {
    load();
    tree->refresh();
    tree->ensureFullyLoaded();
  }

  FileTreeModel* model() { return tree->model(); }

  QModelIndex find(const QString& path)
  {
    QModelIndex parent;
    const QStringList parts = path.split('/');
    for (int i = 0; i < parts.size(); ++i) {
      if (model()->canFetchMore(parent)) {
        model()->fetchMore(parent);
      }
      QModelIndex found;
      for (int row = 0; row < model()->rowCount(parent); ++row) {
        const QModelIndex index = model()->index(row, 0, parent);
        if (index.data().toString() == parts[i]) {
          found = index;
        }
      }
      if (!found.isValid()) {
        return {};
      }
      if (i + 1 == parts.size()) {
        return found;
      }
      parent = found;
    }
    return {};
  }

  FileTreeItem* item(const QString& path) { return model()->itemFromIndex(find(path)); }

  void select(const QStringList& paths)
  {
    view->selectionModel()->clearSelection();
    for (const QString& p : paths) {
      const QModelIndex index = find(p);
      CHECK(index.isValid());
      view->selectionModel()->select(index, QItemSelectionModel::Select |
                                                QItemSelectionModel::Rows);
    }
  }

  // the right-click menu of the selection
  void menu() { emit view->customContextMenuRequested(QPoint(5, 5)); }
};

void fresh()
{
  g_root = kit::scratch("filetree");
  QDir().mkpath(game());
  QDir().mkpath(mod("A"));
}

void testHide()
{
  fresh();
  kit::write(game("game.esm"), "game");
  kit::write(mod("A", "a.esp"), "a");
  kit::write(mod("A", "b.esp.mohidden"), "b");
  kit::write(mod("A", "c.esp.MOHIDDEN"), "c");
  kit::write(mod("A", "textures/t.dds"), "t");

  Rig r;
  kit::DialogCloser boxes;

  // nothing selected, or more than one row: nothing happens
  r.tree->hide();
  r.select({"a.esp", "b.esp.mohidden"});
  r.tree->hide();
  r.tree->unhide();
  CHECK(QFileInfo::exists(mod("A", "a.esp")));
  CHECK(QFileInfo::exists(mod("A", "b.esp.mohidden")));
  CHECK(r.modified->isEmpty());

  // hiding renames the mod's real file and says which mod changed
  r.select({"a.esp"});
  r.tree->hide();
  CHECK(!QFileInfo::exists(mod("A", "a.esp")));
  CHECK(kit::read(mod("A", "a.esp.mohidden")) == "a");
  CHECK(r.modified->size() == 1);
  CHECK(!r.modified->isEmpty() && r.modified->first().value(0).toInt() == 1);

  // un-hiding takes the extension away again
  r.tree->unhide(r.item("b.esp.mohidden"));
  CHECK(kit::read(mod("A", "b.esp")) == "b");
  CHECK(!QFileInfo::exists(mod("A", "b.esp.mohidden")));

  // the extension in capitals is the same extension: the menu offers Un-hide for it
  r.tree->unhide(r.item("c.esp.MOHIDDEN"));
  CHECK(kit::read(mod("A", "c.esp")) == "c");
  CHECK(!QFileInfo::exists(mod("A", "c.esp.MOHIDDEN")));
  CHECK(r.modified->size() == 3);
  CHECK(boxes.texts.empty());

  // a hidden file is not hidden twice, a visible one not un-hidden
  r.reload();
  kit::logLines().clear();
  r.tree->hide(r.item("a.esp.mohidden"));
  CHECK(kit::logHas("already ends with"));
  r.tree->unhide(r.item("b.esp"));
  CHECK(kit::logHas("doesn't end with"));
  CHECK(QFileInfo::exists(mod("A", "a.esp.mohidden")));
  CHECK(QFileInfo::exists(mod("A", "b.esp")));
  CHECK(r.modified->size() == 3);

  // a file inside a folder
  r.tree->hide(r.item("textures/t.dds"));
  CHECK(kit::read(mod("A", "textures/t.dds.mohidden")) == "t");
}

// a hidden copy that is already there: the user decides, nothing is lost on No
void testHideOverHidden()
{
  fresh();
  kit::write(mod("A", "d.esp"), "visible");
  kit::write(mod("A", "d.esp.mohidden"), "hidden");

  Rig r;
  {
    kit::DialogCloser boxes;
    boxes.answers = {QMessageBox::No};
    r.tree->hide(r.item("d.esp"));
    CHECK(boxes.texts.size() == 1);
    CHECK(kit::read(mod("A", "d.esp")) == "visible");
    CHECK(kit::read(mod("A", "d.esp.mohidden")) == "hidden");
    CHECK(r.modified->isEmpty());
  }
  {
    kit::DialogCloser boxes;
    boxes.answers = {QMessageBox::Yes};
    r.tree->hide(r.item("d.esp"));
    CHECK(boxes.texts.size() == 1);
    CHECK(!QFileInfo::exists(mod("A", "d.esp")));
    CHECK(kit::read(mod("A", "d.esp.mohidden")) == "visible");
    CHECK(r.modified->size() == 1);
  }
}

void testMenus()
{
  fresh();
  kit::write(game("game.esm"), "game");
  kit::write(mod("A", "a.esp"), "a");
  kit::write(mod("A", "b.esp.mohidden"), "b");
  kit::write(mod("A", "tool.exe"), "MZ");
  kit::write(mod("A", "textures/t.dds"), "t");

  Rig r;
  ModInfo::s_mods = {"Other", "A"};
  MenuPicker picker;

  // a mod's file
  r.select({"a.esp"});
  r.menu();
  CHECK(picker.menus == 1);
  CHECK(picker.entries.contains("&Open"));
  CHECK(picker.entries.contains("&Hide"));
  CHECK(!picker.entries.contains("&Un-hide"));
  CHECK(picker.entries.contains("&Refresh"));
  CHECK(picker.disabled.contains("&Preview"));
  CHECK(picker.disabled.contains("&Add as executable"));
  CHECK(!picker.disabled.contains("&Hide"));
  CHECK(!picker.disabled.contains("Mod information…"));
  CHECK(picker.bold == N{"&Open"});

  // a file of the game itself can't be hidden and has no mod
  r.select({"game.esm"});
  r.menu();
  CHECK(picker.disabled.contains("&Hide"));
  CHECK(picker.disabled.contains("Mod information…"));

  // a hidden file
  r.select({"b.esp.mohidden"});
  r.menu();
  CHECK(picker.entries.contains("&Un-hide"));
  CHECK(!picker.entries.contains("&Hide"));
  CHECK(!picker.disabled.contains("&Un-hide"));

  // a program
  r.select({"tool.exe"});
  r.menu();
  CHECK(picker.entries.contains("&Execute"));
  CHECK(picker.entries.contains("Execute with &VFS"));
  CHECK(!picker.disabled.contains("&Add as executable"));
  CHECK(picker.bold == N{"&Execute"});

  // previews first when double clicks open them
  r.core.m_settings.m_interface.previews = true;
  r.plugins.previews.suffixes            = {"dds"};
  r.select({"textures/t.dds"});
  r.menu();
  CHECK(picker.entries.value(0) == "&Preview");
  CHECK(picker.bold == N{"&Preview"});
  CHECK(picker.entries.contains("E&xpand all"));
  r.core.m_settings.m_interface.previews = false;

  // a folder
  r.select({"textures"});
  r.menu();
  CHECK(picker.entries.contains("Expand all below"));
  CHECK(!picker.entries.contains("&Hide"));
  CHECK(picker.entries.contains("E&xpand all"));

  // nothing selected: only the commands for the whole list
  r.view->selectionModel()->clearSelection();
  r.menu();
  CHECK(picker.entries ==
        N({"E&xpand all", "&Collapse all", "&Refresh", "&Save tree as text…"}));

  // the entries do what they say
  r.select({"a.esp"});
  picker.choose = {"Show in folder"};
  r.menu();
  CHECK(explored(mod("A", "a.esp")));

  picker.choose = {"Mod information…"};
  r.menu();
  CHECK(r.modInfo->size() == 1);
  CHECK(!r.modInfo->isEmpty() && r.modInfo->first().value(1).toUInt() == 1);

  picker.choose = {"&Hide"};
  r.menu();
  CHECK(kit::read(mod("A", "a.esp.mohidden")) == "a");

  r.reload();
  r.select({"b.esp.mohidden"});
  picker.choose = {"&Un-hide"};
  r.menu();
  CHECK(kit::read(mod("A", "b.esp")) == "b");

  r.reload();
  r.select({"textures"});
  picker.choose = {"Expand all below"};
  r.menu();
  CHECK(r.view->isExpanded(r.find("textures")));
  picker.choose = {"&Collapse all"};
  r.menu();
  CHECK(!r.view->isExpanded(r.find("textures")));
}

void testOpen()
{
  fresh();
  kit::write(game("game.esm"), "game");
  kit::write(mod("A", "readme.txt"), "r");
  kit::write(mod("A", "tool.exe"), "MZ");
  kit::write(mod("A", "textures/t.dds"), "t");

  Rig r({"A", "Gone"});
  ModInfo::s_mods = {"A"};
  Answerer answers;

  // folders are not opened, previewed or explored
  r.tree->open(r.item("textures"));
  r.tree->openHooked(r.item("textures"));
  r.tree->exploreOrigin(r.item("textures"));
  r.tree->activate(r.item("textures"));
  CHECK(fake::calls.isEmpty());
  CHECK(g_explored.isEmpty());

  r.tree->open(r.item("readme.txt"));
  r.tree->openHooked(r.item("readme.txt"));
  CHECK(fake::calls == N({"run readme.txt plain", "run readme.txt vfs"}));
  fake::calls.clear();

  // a double click: a preview when they open previews and there is one
  r.core.m_settings.m_interface.previews = true;
  r.plugins.previews.suffixes            = {"dds"};
  r.tree->activate(r.item("textures/t.dds"));
  CHECK(fake::calls.size() == 1);
  CHECK(!fake::calls.isEmpty() && fake::calls[0].startsWith("preview ") &&
        fake::calls[0].contains("t.dds"));
  fake::calls.clear();
  r.tree->preview(r.item("readme.txt"));
  CHECK(fake::calls.size() == 1);
  fake::calls.clear();

  // otherwise the file is opened; a program asks first, as it runs without the mods
  r.core.m_settings.m_interface.previews = false;
  r.tree->activate(r.item("readme.txt"));
  CHECK(fake::calls == N{"run readme.txt plain"});
  fake::calls.clear();
  answers.buttons = {QMessageBox::No};
  r.tree->activate(r.item("tool.exe"));
  CHECK(fake::calls.isEmpty());
  CHECK(answers.texts.size() == 1);
  answers.buttons = {QMessageBox::Yes};
  r.tree->activate(r.item("tool.exe"));
  CHECK(fake::calls == N{"run tool.exe plain"});
  fake::calls.clear();
  answers.texts.clear();

  // only the mod's own files have a mod to open
  r.tree->openModInfo(r.item("game.esm"));
  CHECK(r.modInfo->isEmpty());
  r.tree->openModInfo(r.item("readme.txt"));
  CHECK(r.modInfo->size() == 1);
  CHECK(!r.modInfo->isEmpty() && r.modInfo->first().value(1).toUInt() == 0);

  r.tree->exploreOrigin(r.item("game.esm"));
  CHECK(explored(game("game.esm")));

  // a mod MO2 no longer has
  kit::write(mod("Gone", "gone.txt"), "g");
  r.reload();
  kit::logLines().clear();
  r.tree->openModInfo(r.item("gone.txt"));
  CHECK(r.modInfo->size() == 1);
  CHECK(kit::logHas("mod 'Gone' not found"));
}

void testAddProgram()
{
  fresh();
  kit::write(mod("A", "readme.txt"), "r");
  kit::write(mod("A", "tool.exe"), "MZ");

  Rig r;
  Answerer answers;

  r.tree->addAsExecutable(r.item("readme.txt"));
  CHECK(answers.texts == N{"This is not a recognized executable."});
  CHECK(r.core.m_programs.list.empty());

  // cancelled, or a blank name: nothing is added
  answers.texts.clear();
  r.tree->addAsExecutable(r.item("tool.exe"));
  answers.names = {"   "};
  r.tree->addAsExecutable(r.item("tool.exe"));
  CHECK(answers.asked == 2);
  CHECK(r.core.m_programs.list.empty());
  CHECK(r.programs->isEmpty());

  answers.names = {" Tool "};
  r.tree->addAsExecutable(r.item("tool.exe"));
  CHECK(r.core.m_programs.list.size() == 1);
  CHECK(fake::calls == N({"add program Tool tool.exe", "store programs", "sync"}));
  CHECK(r.programs->size() == 1);
  CHECK(!r.core.m_programs.list.empty() &&
        QDir(r.core.m_programs.list[0].m_directory) == QDir(mod("A")));

  // a name in use is asked again
  fake::calls.clear();
  answers.names = {"tool", "Tool 2"};
  r.tree->addAsExecutable(r.item("tool.exe"));
  CHECK(answers.texts.size() == 1);
  CHECK(!answers.texts.isEmpty() && answers.texts[0].contains("already a program"));
  CHECK(r.core.m_programs.list.size() == 2);
  CHECK(r.core.m_programs.list.size() == 2 &&
        r.core.m_programs.list[1].m_title == "Tool 2");
}

// the commands without an item act on the one selected row, and the menu's entries run them
void testSelectionCommands()
{
  fresh();
  kit::write(game("game.esm"), "game");
  kit::write(mod("A", "readme.txt"), "r");
  kit::write(mod("A", "tool.exe"), "MZ");
  kit::write(mod("A", "textures/t.dds"), "t");

  Rig r;
  ModInfo::s_mods = {"A"};
  Answerer answers;

  // nothing selected, or two rows: nothing runs, nothing is renamed
  for (const QStringList& selection :
       {QStringList{}, QStringList{"readme.txt", "tool.exe"}}) {
    r.select(selection);
    r.tree->open();
    r.tree->openHooked();
    r.tree->preview();
    r.tree->addAsExecutable();
    r.tree->exploreOrigin();
    r.tree->openModInfo();
    r.tree->hide();
  }
  CHECK(fake::calls.isEmpty() && g_explored.isEmpty() && r.modInfo->isEmpty());
  CHECK(answers.asked == 0 && answers.texts.isEmpty());
  CHECK(QFileInfo::exists(mod("A", "readme.txt")));

  r.select({"readme.txt"});
  r.tree->open();
  r.tree->openHooked();
  r.tree->preview();
  r.tree->exploreOrigin();
  r.tree->openModInfo();
  CHECK(fake::calls.size() == 3);
  CHECK(fake::calls.value(0) == "run readme.txt plain");
  CHECK(fake::calls.value(1) == "run readme.txt vfs");
  CHECK(fake::calls.value(2).startsWith("preview "));
  CHECK(explored(mod("A", "readme.txt")));
  CHECK(r.modInfo->size() == 1);
  fake::calls.clear();

  // through the menu
  MenuPicker picker;
  r.select({"tool.exe"});
  picker.choose = {"&Execute"};
  r.menu();
  picker.choose = {"Execute with &VFS"};
  r.menu();
  CHECK(fake::calls == N({"run tool.exe plain", "run tool.exe vfs"}));
  fake::calls.clear();
  answers.names = {"From menu"};
  picker.choose = {"&Add as executable"};
  r.menu();
  CHECK(fake::calls.value(0) == "add program From menu tool.exe");
  fake::calls.clear();
  r.select({"readme.txt"});
  picker.choose = {"&Open"};
  r.menu();
  picker.choose = {"Open with &VFS"};
  r.menu();
  CHECK(fake::calls == N({"run readme.txt plain", "run readme.txt vfs"}));
  fake::calls.clear();
  r.plugins.previews.suffixes = {"txt"};
  picker.choose = {"&Preview"};
  r.menu();
  CHECK(fake::calls.size() == 1 && fake::calls[0].startsWith("preview "));
  fake::calls.clear();

  // a double click in the view
  emit r.view->activated(r.find("readme.txt"));
  CHECK(fake::calls == N{"preview " + r.item("readme.txt")->dataRelativeFilePath()} ||
        fake::calls == N{"run readme.txt plain"});
  fake::calls.clear();
  emit r.view->activated(QModelIndex());
  CHECK(fake::calls.isEmpty());

  // opening and closing folders is remembered in the item
  r.view->expand(r.find("textures"));
  r.view->collapse(r.find("textures"));
  picker.choose = {"E&xpand all"};
  r.menu();
  CHECK(r.view->isExpanded(r.find("textures")));
  picker.choose = {"&Collapse all"};
  r.menu();
  CHECK(!r.view->isExpanded(r.find("textures")));
  picker.choose = {"&Refresh"};
  r.menu();
  r.tree->ensureFullyLoaded();
  CHECK(r.find("readme.txt").isValid());
  r.tree->clear();
  CHECK(r.model()->rowCount() == 0);
}

// a file another program holds can't be hidden: it stays, and no mod is said to change
void testHideHeld()
{
  fresh();
  kit::write(mod("A", "held.esp"), "held");
  Rig r;
  HANDLE held = ::CreateFileW(W(mod("A", "held.esp")).c_str(), GENERIC_READ,
                              FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
  CHECK(held != INVALID_HANDLE_VALUE);
  {
    kit::DialogCloser boxes;
    boxes.answers = {QMessageBox::Cancel};
    r.tree->hide(r.item("held.esp"));
    CHECK(boxes.texts.size() == 1);
  }
  ::CloseHandle(held);
  CHECK(kit::read(mod("A", "held.esp")) == "held");
  CHECK(!QFileInfo::exists(mod("A", "held.esp.mohidden")));
  CHECK(r.modified->isEmpty());
}

void testSaveTree()
{
  fresh();
  kit::write(game("game.esm"), "game");
  kit::write(mod("A", "textures/t.dds"), "t");
  Rig r;
  MenuPicker picker;
  const QString out = g_root + "/tree.txt";

  // cancelled: nothing is written
  g_saveAs.clear();
  picker.choose = {"&Save tree as text…"};
  r.menu();
  CHECK(picker.menus == 1 && !QFileInfo::exists(out));

  g_saveAs = out;
  kit::write(out, QByteArray(500, 'o'));
  picker.choose = {"&Save tree as text…"};
  r.menu();
  const QByteArray text = kit::read(out);
  CHECK(text.contains("Data\\game.esm\t(data)\r\n"));
  CHECK(text.contains("Data\\textures\\t.dds\t(A)\r\n"));
  CHECK(!text.contains("oooo"));

  // a file that can't be written is left as it is, and the user is told which one and
  // why (a list that was written says nothing)
  kit::write(out, "keep");
  CHECK(QFile::setPermissions(out, QFile::ReadOwner | QFile::ReadUser));
  kit::logLines().clear();
  {
    kit::DialogCloser boxes;
    picker.choose = {"&Save tree as text…"};
    r.menu();
    CHECK(boxes.texts.size() == 1);
    CHECK(!boxes.texts.empty() &&
          boxes.texts.back().contains(QDir::toNativeSeparators(out)) &&
          boxes.texts.back().contains(QString::fromStdWString(
              MOBase::formatSystemMessage(ERROR_ACCESS_DENIED))));

    // a folder that isn't there
    g_saveAs      = g_root + "/no-such-folder/tree.txt";
    picker.choose = {"&Save tree as text…"};
    r.menu();
    CHECK(boxes.texts.size() == 2);

    // written: no box
    g_saveAs      = g_root + "/tree2.txt";
    picker.choose = {"&Save tree as text…"};
    r.menu();
    CHECK(boxes.texts.size() == 2);
    CHECK(kit::read(g_saveAs) == text);
  }
  CHECK(kit::read(out) == "keep");
  CHECK(kit::logHas("failed to write list"));
  QFile::setPermissions(out, QFile::ReadOwner | QFile::WriteOwner);
}

// Shift + right click: the Windows menu of the selected files, one per mod that has them
void testShellMenu()
{
  fresh();
  kit::write(game("game.esm"), "game");
  kit::write(mod("A", "a.esp"), "a");
  kit::write(mod("A", "both.txt"), "from A");
  kit::write(mod("B", "both.txt"), "from B");
  kit::write(mod("A", "textures/t.dds"), "t");
  Rig r({"A", "B"});
  MenuPicker picker;
  r.view->resize(600, 400);
  r.view->show();
  QApplication::processEvents();

  const auto shiftMenu = [&](const QString& at) {
    g_shell = ShellShown();
    QTest::keyPress(r.view.get(), Qt::Key_Shift, Qt::ShiftModifier);
    emit r.view->customContextMenuRequested(
        r.view->visualRect(r.find(at)).center());
    QTest::keyRelease(r.view.get(), Qt::Key_Shift, Qt::NoModifier);
  };

  // a row that isn't selected becomes the selection
  r.select({"game.esm"});
  shiftMenu("a.esp");
  CHECK(g_shell.single == 1 && g_shell.files == N{mod("A", "a.esp")});
  CHECK(r.view->selectionModel()->selectedRows().size() == 1);
  CHECK(picker.menus == 0);

  // a file two mods have: a menu for each, and the one only one has is said
  r.select({"a.esp", "both.txt"});
  shiftMenu("a.esp");
  CHECK(g_shell.merged == 1 && g_shell.captions.size() == 2);
  CHECK(g_shell.captions.filter("(only has 1 file(s))").size() == 1);
  CHECK(g_shell.details == "2 file(s) selected");

  // a folder has none: the usual menu opens
  r.select({"textures"});
  shiftMenu("textures");
  CHECK(g_shell.single == 0 && g_shell.merged == 0 && picker.menus == 1);

  // a file removed since the list was read is said in the log
  r.select({"a.esp"});
  QFile::remove(mod("A", "a.esp"));
  kit::logLines().clear();
  shiftMenu("a.esp");
  CHECK(kit::logHas("does not exist"));
}

// a proxy that can point its rows at a place the model hasn't got, as an index kept past a
// change would
class StaleProxy : public QSortFilterProxyModel
{
public:
  bool stale = false;
  QModelIndex mapToSource(const QModelIndex& index) const override
  {
    const QModelIndex real = QSortFilterProxyModel::mapToSource(index);
    if (!stale || !real.isValid()) {
      return real;
    }
    struct Open : QAbstractItemModel
    {
      using QAbstractItemModel::createIndex;
    };
    return static_cast<const Open*>(sourceModel())
        ->createIndex(999, 0, real.internalPointer());
  }
};

bool shellMenu(Rig& r)
{
  g_shell = ShellShown();
  return r.tree->showShellMenu(QPoint(5, 5));
}

// the same rows as the menus and double clicks find them in unusual states
void testOddRows()
{
  fresh();
  kit::write(mod("A", "readme.txt"), "r");
  kit::write(mod("A", "tool.exe"), "MZ");
  kit::write(mod("A", "textures/sub/t.dds"), "t");
  Rig r;
  Answerer answers;

  const auto entry = [&](const wchar_t* name) {
    return r.root->searchFile(name, nullptr);
  };
  CHECK(canRunFile(*entry(L"tool.exe")) && !canRunFile(*entry(L"readme.txt")));
  CHECK(canOpenFile(*entry(L"readme.txt")));

  // previews on, a file without one: opened
  r.core.m_settings.m_interface.previews = true;
  r.plugins.previews.suffixes            = {"dds"};
  r.tree->activate(r.item("readme.txt"));
  CHECK(fake::calls == N{"run readme.txt plain"});
  fake::calls.clear();
  r.core.m_settings.m_interface.previews = false;

  // nothing selected: no Windows menu, said in the log
  kit::logLines().clear();
  CHECK(!shellMenu(r));
  CHECK(g_shell.single == 0 && g_shell.merged == 0);
  CHECK(kit::logHas("no menus to show"));

  // a row the model can't answer for: nothing is run, shown or crashed on
  {
    StaleProxy proxy;
    proxy.setSourceModel(r.tree->model());
    r.view->setModel(&proxy);
    const QModelIndex source = r.find("readme.txt");
    const QModelIndex shown  = proxy.mapFromSource(source);
    r.view->selectionModel()->select(shown, QItemSelectionModel::Select |
                                                QItemSelectionModel::Rows);
    proxy.stale = true;
    emit r.view->activated(shown);
    CHECK(fake::calls.isEmpty());
    kit::logLines().clear();
    CHECK(!shellMenu(r));
    CHECK(kit::logHas("no menus to show"));
    proxy.stale = false;
    emit r.view->activated(shown);
    CHECK(fake::calls == N{"run readme.txt plain"});
    fake::calls.clear();
    r.view->setModel(r.tree->model());
  }

  // inside a main window, the Windows menu belongs to it
  {
    QMainWindow window;
    window.setCentralWidget(r.view.get());
    r.select({"readme.txt"});
    CHECK(shellMenu(r));
    CHECK(g_shell.single == 1 && g_shell.window == &window);
    window.takeCentralWidget()->setParent(nullptr);
  }

  // "Expand all below" reads the folders under it that weren't read yet
  MenuPicker picker;
  r.tree->clear();
  r.tree->refresh();
  r.select({"textures"});
  picker.choose = {"Expand all below"};
  r.menu();
  const QModelIndex sub = r.find("textures/sub");
  CHECK(sub.isValid() && r.view->isExpanded(sub));

  // the folder goes away while its menu is open: nothing to expand
  r.view->collapseAll();
  r.select({"textures"});
  picker.choose = {"Expand all below"};
  picker.before = [&] {
    QDir(mod("A", "textures")).removeRecursively();
    r.reload();
  };
  r.menu();
  picker.before = nullptr;
  CHECK(!r.find("textures").isValid());
  CHECK(picker.menus == 2);
}

// files in archives and conflicts the structure no longer agrees with
void testShellMenuOddFiles()
{
  fresh();
  kit::write(mod("A", "a.esp"), "a");
  kit::write(mod("A", "both.txt"), "from A");
  kit::write(mod("B", "both.txt"), "from B");
  kit::write(mod("A", "packed.dds"), "x");
  Rig r({"A", "B"});
  {
    auto packed = r.root->searchFile(L"packed.dds", nullptr);
    const int a = r.root->getOriginByName(L"A").getID();
    packed->removeOrigin(a);
    packed->addOrigin(a, FILETIME{}, L"A.bsa", 1);
    r.core.m_settings.parsing = true;
    r.tree->model()->setFlags(FileTreeModel::Archives);
    r.tree->clear();
    r.tree->refresh();
    r.tree->ensureFullyLoaded();
  }
  MenuPicker picker;

  // an archive's file has no Windows menu, and no way to be opened
  r.select({"packed.dds"});
  kit::logLines().clear();
  CHECK(!shellMenu(r));
  CHECK(kit::logHas("files from archives do not have shell menus", false));
  CHECK(!kit::logHas("no menus to show"));
  r.menu();
  CHECK(picker.disabled.contains("&Open") && picker.disabled.contains("&Preview"));
  CHECK(picker.bold.isEmpty());

  // a file two mods have: a menu for each of them
  r.select({"both.txt"});
  CHECK(shellMenu(r));
  CHECK(g_shell.merged == 1 && g_shell.captions == N({"A", "B"}));
  CHECK(g_shell.details.isEmpty());

  // the other mod's copy is gone from the disk: said in the log
  QFile::remove(mod("A", "both.txt"));
  kit::logLines().clear();
  CHECK(shellMenu(r));
  CHECK(kit::logHas("does not exist"));
  kit::write(mod("A", "both.txt"), "from A");

  // an origin the structure doesn't know among the others: left out, said in the log
  {
    auto both  = r.root->searchFile(L"both.txt", nullptr);
    auto& alts = const_cast<AlternativesVector&>(both->getAlternatives());
    alts.push_back({999, {L"", -1}});
    kit::logLines().clear();
    CHECK(shellMenu(r));
    CHECK(g_shell.captions == N({"A", "B"}));
    CHECK(kit::logHas("not found in origin 999", false));
    CHECK(kit::logHas("origin 999 not found for merged menus"));
    alts.pop_back();
  }

  // the structure was read again meanwhile: without the file...
  DirectoryStats stats;
  DirectoryEntry empty(L"data", nullptr, 0);
  r.core.directory = &empty;
  r.select({"both.txt"});
  kit::logLines().clear();
  CHECK(shellMenu(r));
  CHECK(g_shell.single == 1 && g_shell.files == N{mod("B", "both.txt")});
  CHECK(kit::logHas("file 'both.txt' not found"));
  r.select({"both.txt", "a.esp"});
  kit::logLines().clear();
  CHECK(shellMenu(r));
  CHECK(g_shell.merged == 1 && g_shell.captions.isEmpty());
  CHECK(kit::logHas("not found for merged menus"));

  // ...or with it in one mod only
  DirectoryEntry one(L"data", nullptr, 0);
  one.addFromOrigin(L"B", W(mod("B")), 1, stats);
  r.core.directory = &one;
  r.select({"both.txt"});
  kit::logLines().clear();
  CHECK(shellMenu(r));
  CHECK(g_shell.single == 1);
  CHECK(kit::logHas("has no alternative origins"));
  r.core.directory = r.root.get();
}

// the tab around the tree: its saved layout and options, when it reads the files, the filter
struct TabRig
{
  OrganizerCore core;
  PluginContainer plugins;
  std::unique_ptr<DirectoryEntry> root;
  std::unique_ptr<QWidget> window;
  Ui::MainWindow ui;
  std::unique_ptr<DataTab> tab;

  TabRig()
  {
    fake::calls.clear();
    core.m_game.data      = game();
    core.m_settings.ini   = g_root + "/tab.ini";
    DirectoryStats stats;
    root = std::make_unique<DirectoryEntry>(L"data", nullptr, 0);
    root->addFromOrigin(L"data", W(game()), 0, stats);
    root->addFromOrigin(L"A", W(mod("A")), 1, stats);
    root->addFromOrigin(L"B", W(mod("B")), 2, stats);
    root->getFileRegister()->sortOrigins();
    core.directory = root.get();
    make();
  }

  void make()
  {
    tab.reset();
    window                      = std::make_unique<QWidget>();
    auto* layout                = new QVBoxLayout(window.get());
    ui.tabWidget                = new QTabWidget(window.get());
    auto* other                 = new QWidget;
    ui.dataTab                  = new QWidget;
    ui.tabWidget->addTab(other, "Other");
    ui.tabWidget->addTab(ui.dataTab, "Data");
    auto* page                  = new QVBoxLayout(ui.dataTab);
    ui.dataTabRefresh           = new QPushButton("Refresh");
    ui.dataTree                 = new QTreeView;
    ui.dataTabShowOnlyConflicts = new QCheckBox("Conflicts");
    ui.dataTabShowFromArchives  = new QCheckBox("Archives");
    ui.dataTabFilter            = new QLineEdit;
    ui.dataTabShowOnlyConflicts->setObjectName("conflicts");
    ui.dataTabShowFromArchives->setObjectName("archives");
    for (QWidget* w : std::initializer_list<QWidget*>{
             ui.dataTabRefresh, ui.dataTree, ui.dataTabShowOnlyConflicts,
             ui.dataTabShowFromArchives, ui.dataTabFilter}) {
      page->addWidget(w);
    }
    layout->addWidget(ui.tabWidget);
    window->resize(700, 500);
    window->show();
    tab = std::make_unique<DataTab>(core, plugins, window.get(), &ui);
  }

  // the names shown at the top of the tree
  QStringList names()
  {
    QStringList result;
    auto* m = ui.dataTree->model();
    for (int row = 0; row < m->rowCount(); ++row) {
      if (!ui.dataTree->isRowHidden(row, {})) {
        result << m->index(row, 0).data().toString();
      }
    }
    result.sort();
    return result;
  }
};

void testDataTab()
{
  fresh();
  kit::write(game("game.esm"), "game");
  kit::write(mod("A", "a.esp"), "a");
  kit::write(mod("A", "both.txt"), "from A");
  kit::write(mod("B", "both.txt"), "from B");
  kit::write(mod("A", "textures/deep.dds"), "t");

  TabRig r;
  r.tab->restoreState(r.core.m_settings);
  auto* header = r.ui.dataTree->header();
  // archives shown until told otherwise, conflicts not
  CHECK(r.ui.dataTabShowFromArchives->isChecked());
  CHECK(!r.ui.dataTabShowOnlyConflicts->isChecked());
  CHECK(header->isSectionHidden(FileTreeModel::FileType));
  CHECK(header->isSectionHidden(FileTreeModel::LastModified));
  CHECK(!header->isSectionHidden(FileTreeModel::ModName));

  // read only when the tab is shown
  r.tab->updateTree();
  CHECK(r.ui.dataTree->model()->rowCount() == 0);
  r.ui.tabWidget->setCurrentWidget(r.ui.dataTab);
  r.tab->activated();
  CHECK(r.names() == N({"a.esp", "both.txt", "game.esm", "textures"}));
  r.tab->activated();
  CHECK(r.names().size() == 4);

  // only conflicts
  r.ui.dataTabShowOnlyConflicts->setChecked(true);
  CHECK(r.names() == N{"both.txt"});
  r.ui.dataTabShowOnlyConflicts->setChecked(false);
  CHECK(r.names().size() == 4);
  r.ui.dataTabShowFromArchives->setChecked(false);
  CHECK(r.names().size() == 4);

  // Clearing before the delay expires keeps unopened folders lazy.
  auto* proxy = qobject_cast<QSortFilterProxyModel*>(r.ui.dataTree->model());
  auto* source = proxy ? qobject_cast<FileTreeModel*>(proxy->sourceModel()) : nullptr;
  CHECK(source && !source->fullyLoaded());
  r.ui.dataTabFilter->setText("d");
  r.ui.dataTabFilter->clear();
  QTest::qWait(900);
  CHECK(source && !source->fullyLoaded());
  CHECK(r.names().size() == 4);

  // the filter finds files in folders that weren't opened
  r.ui.dataTabFilter->setText("deep");
  QTest::qWait(900);
  CHECK(source && source->fullyLoaded());
  CHECK(r.names() == N{"textures"});
  r.tab->updateTree();
  CHECK(r.names() == N{"textures"});
  r.ui.dataTabFilter->clear();
  QTest::qWait(900);
  CHECK(r.names().size() == 4);

  // Refresh asks the core to read the files again; with Shift the list is emptied first
  r.ui.dataTabRefresh->click();
  CHECK(fake::calls == N{"refresh structure"});
  CHECK(r.names().size() == 4);
  fake::calls.clear();
  QTest::keyPress(r.window.get(), Qt::Key_Shift, Qt::ShiftModifier);
  r.ui.dataTabRefresh->click();
  QTest::keyRelease(r.window.get(), Qt::Key_Shift, Qt::NoModifier);
  CHECK(fake::calls == N{"refresh structure"});
  CHECK(r.ui.dataTree->model()->rowCount() == 0);
  r.tab->updateTree();
  CHECK(r.names().size() == 4);

  // hiding from the tab's menu renames the file and tells the window
  QSignalSpy modified(r.tab.get(), &DataTab::originModified);
  MenuPicker picker;
  auto* m = r.ui.dataTree->model();
  for (int row = 0; row < m->rowCount(); ++row) {
    if (m->index(row, 0).data().toString() == "a.esp") {
      r.ui.dataTree->selectionModel()->select(
          m->index(row, 0),
          QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    }
  }
  picker.choose = {"&Hide"};
  emit r.ui.dataTree->customContextMenuRequested(QPoint(5, 5));
  CHECK(kit::read(mod("A", "a.esp.mohidden")) == "a");
  CHECK(modified.size() == 1);

  // saved, and the user's own columns stay as left
  header->setSectionHidden(FileTreeModel::FileType, false);
  header->resizeSection(FileTreeModel::ModName, 300);
  r.ui.dataTabShowOnlyConflicts->setChecked(true);
  r.tab->saveState(r.core.m_settings);
  r.make();
  r.tab->restoreState(r.core.m_settings);
  header = r.ui.dataTree->header();
  CHECK(!header->isSectionHidden(FileTreeModel::FileType));
  CHECK(header->sectionSize(FileTreeModel::ModName) == 300);
  CHECK(r.ui.dataTabShowOnlyConflicts->isChecked());
  CHECK(!r.ui.dataTabShowFromArchives->isChecked());
}
}  // namespace

int main(int argc, char** argv)
{
  kit::redirect(argc, argv);
  QApplication app(argc, argv);
  kit::captureLog("filetree_test");

  testHide();
  testHideOverHidden();
  testMenus();
  testOpen();
  testAddProgram();
  testSelectionCommands();
  testHideHeld();
  testSaveTree();
  testShellMenu();
  testOddRows();
  testShellMenuOddFiles();
  testDataTab();

  return kit::finish("filetree_test");
}
