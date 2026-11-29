// MO2 Revamped: tests for filetree.cpp (not shipped), the Data tab's commands: hiding and
// un-hiding files (which renames the real files), opening, previewing and running them, adding
// one as a program, showing it in Explorer, opening its mod and the right-click menus. Real files
// in the temp folder read into a real directory structure under the real model and the real
// renamer; the core, the mods, the program runner, the programs list and the settings are
// stand-ins (filetree_fakes.h). Explorer is a stand-in: filetree.cpp is part of this source.
// Build and run: coverage.ps1 -Only organizer -OnlyTests filetree_test
#include "filetree.h"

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

#include <iplugingame.h>
#include <log.h>
#include <utility.h>
#include <widgetutility.h>

#include <QApplication>
#include <QFileDialog>
#include <QInputDialog>
#include <QMenu>
#include <QSignalSpy>
#include <QTimer>
#include <QTreeView>

#include <deque>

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

// filetree.cpp asks the settings for interface()
#undef interface
#define Explore testExplore
#include "filetree.cpp"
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
  r.core.m_settings.m_interface.previews = false;

  // a folder
  r.select({"textures"});
  r.menu();
  CHECK(picker.entries.contains("Expand all below"));
  CHECK(!picker.entries.contains("&Hide"));
  CHECK(picker.entries.contains("Ex&pand all"));

  // nothing selected: only the commands for the whole list
  r.view->selectionModel()->clearSelection();
  r.menu();
  CHECK(picker.entries ==
        N({"Ex&pand all", "&Collapse all", "&Refresh", "&Save tree as text…"}));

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

  return kit::finish("filetree_test");
}
