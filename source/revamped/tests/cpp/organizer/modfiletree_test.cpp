// MO2 Revamped: tests for modinfodialogfiletree.cpp (not shipped), the Filetree tab of the mod
// information window: deleting, hiding, renaming and making folders in a mod, what stays (its
// meta.ini), the menu and opening files. Real files in the temp folder under the real file system
// model and the real renamer; the mod, the core and the settings are stand-ins
// (modfiletree_fakes.h). The Recycle Bin is a folder in the temp folder the files are moved into,
// as Windows does, so a folder the tree still watches is refused the same way. Explorer is a
// stand-in: modinfodialogfiletree.cpp is part of this source.
// Build and run: coverage.ps1 -Only organizer -OnlyTests modfiletree_test
#include "modinfodialogtab.h"

#include "filerenamer.h"
#include "fluenticons.h"
#include "menuutils.h"
#include "mo2foldericonprovider.h"
#include "shared/filesorigin.h"
#include "shared/util.h"
#include "testdialogs.h"
#include "testkit.h"
#include "testlog.h"
#include "ui_modinfodialog.h"   // fixtures/filetreetab: only the widgets the tab uses

#include <report.h>
#include <utility.h>

#include <QApplication>
#include <QClipboard>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMenu>
#include <QSignalSpy>
#include <QTest>
#include <QTimer>
#include <QToolButton>
#include <QTreeView>
#include <QVBoxLayout>

#include <sddl.h>

#include <deque>

using namespace MOBase;

void setExceptionHandlers() {}

const QString& directoryFileType()
{
  static const QString type = "File folder";
  return type;
}

// ---- the tab's base, as modinfodialogtab.cpp has it

ModInfoDialogTab::ModInfoDialogTab(ModInfoDialogTabContext cx)
    : ui(cx.ui), m_core(cx.core), m_plugin(cx.plugin), m_parent(cx.parent),
      m_origin(cx.origin), m_tabID(cx.id), m_hasData(false), m_firstActivation(true)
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
void ModInfoDialogTab::emitOriginModified()
{
  emit originModified(m_origin ? m_origin->getID() : -1);
}
void ModInfoDialogTab::setHasData(bool b)
{
  if (m_hasData != b) {
    m_hasData = b;
    emit hasDataChanged();
  }
}

// ---- which files can do what, as modinfodialog.cpp says

bool canPreviewFile(const PluginContainer&, bool isArchive, const QString& filename)
{
  return !isArchive && QFileInfo(filename).suffix().toLower() == "png";
}
static bool isExecutableName(const QString& filename)
{
  const QString ext = QFileInfo(filename).suffix().toLower();
  return ext == "exe" || ext == "cmd" || ext == "bat";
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

// ---- the stand-ins for the shell

namespace
{
QString g_bin;
std::vector<QStringList> g_removals;
std::vector<bool> g_recycled;
bool g_aborted = false;
QStringList g_explored;
}  // namespace

namespace MOShared
{
// moves into the stand-in Recycle Bin; what Windows refuses to move stays
ShellRemoveResult testShellRemove(const QStringList& paths, bool recycle, QWidget*)
{
  static int n = 0;
  g_removals.push_back(paths);
  g_recycled.push_back(recycle);
  ShellRemoveResult result;
  QDir().mkpath(g_bin);
  for (const QString& path : paths) {
    const QString to = g_bin + "/" + QString::number(++n);
    if (!::MoveFileExW(QDir::toNativeSeparators(path).toStdWString().c_str(),
                       QDir::toNativeSeparators(to).toStdWString().c_str(), 0)) {
      result.remaining << path;
      result.error = static_cast<int>(::GetLastError());
    }
  }
  result.aborted = g_aborted;
  return result;
}
}  // namespace MOShared

// the source names MOBase::shell "shell" itself, so its call is renamed
namespace MOBase::shell
{
void testExplore(const QString& path)
{
  g_explored << path;
}
}  // namespace MOBase::shell

// the tab's commands are also asked for with a selection their menu entries never have
#define private public
#include "modinfodialogfiletree.h"
#undef private

#define shellRemove testShellRemove
#define Explore testExplore
#include "modinfodialogfiletree.cpp"
#undef Explore
#undef shellRemove

namespace
{
QString g_root;

QString at(const QString& relative = {})
{
  return relative.isEmpty() ? g_root + "/mod" : g_root + "/mod/" + relative;
}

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
      m_timer.start();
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

struct Rig
{
  OrganizerCore core;
  Profile profile;
  PluginContainer plugins;
  std::unique_ptr<QWidget> window;
  Ui::ModInfoDialog ui;
  std::unique_ptr<FileTreeTab> tab;
  std::unique_ptr<QSignalSpy> modified;

  explicit Rig(const QStringList& files = {})
  {
    QDir(g_root + "/mod").removeRecursively();
    QDir(g_bin).removeRecursively();
    QDir().mkpath(at());
    for (const QString& f : files) {
      if (f.endsWith('/')) {
        QDir().mkpath(at(f));
      } else {
        kit::write(at(f), f.toUtf8());
      }
    }
    fake::calls.clear();
    g_removals.clear();
    g_recycled.clear();
    g_explored.clear();
    g_aborted = false;
    kit::logLines().clear();
    Settings::instance() = Settings();
    ModInfo::s_index     = 0;
    core.profile         = &profile;

    window            = std::make_unique<QWidget>();
    auto* layout      = new QVBoxLayout(window.get());
    ui.openInExplorer = new QToolButton(window.get());
    ui.filetree       = new QTreeView(window.get());
    ui.filetree->setSelectionMode(QAbstractItemView::ExtendedSelection);
    ui.filetree->setSelectionBehavior(QAbstractItemView::SelectRows);
    ui.filetree->setContextMenuPolicy(Qt::CustomContextMenu);
    ui.filetree->setSortingEnabled(true);
    layout->addWidget(ui.openInExplorer);
    layout->addWidget(ui.filetree);
    window->resize(700, 500);

    tab = std::make_unique<FileTreeTab>(ModInfoDialogTabContext(
        core, plugins, window.get(), &ui, ModInfoTabIDs::Filetree, nullptr, nullptr));
    auto mod    = ModInfo::Ptr::create();
    mod->m_path = at();
    tab->setMod(mod, nullptr);
    tab->restoreState(Settings::instance());
    tab->update();
    modified = std::make_unique<QSignalSpy>(tab.get(), &ModInfoDialogTab::originModified);
    window->show();
    window->activateWindow();
    QApplication::processEvents();
  }

  QFileSystemModel* model()
  {
    return qobject_cast<QFileSystemModel*>(ui.filetree->model());
  }

  // the model reads folders in the background
  QModelIndex index(const QString& relative)
  {
    const bool there = QTest::qWaitFor(
        [&] {
          QModelIndex parent = ui.filetree->rootIndex();
          for (const QString& part : relative.split('/')) {
            if (model()->canFetchMore(parent)) {
              model()->fetchMore(parent);
            }
            QModelIndex found;
            for (int row = 0; row < model()->rowCount(parent); ++row) {
              const QModelIndex child = model()->index(row, 0, parent);
              if (model()->fileName(child) == part) {
                found = child;
              }
            }
            if (!found.isValid()) {
              return false;
            }
            parent = found;
          }
          return true;
        },
        5000);
    if (!there) {
      std::printf("  the model never showed %s\n", qPrintable(relative));
      return {};
    }
    return model()->index(at(relative));
  }

  void expand(const QString& relative)
  {
    index(relative);
    ui.filetree->expand(model()->index(at(relative)));
    QApplication::processEvents();
  }

  void select(const QStringList& relative)
  {
    for (const QString& r : relative) {
      index(r);
    }
    ui.filetree->selectionModel()->clearSelection();
    for (const QString& r : relative) {
      ui.filetree->selectionModel()->select(
          model()->index(at(r)),
          QItemSelectionModel::Select | QItemSelectionModel::Rows);
    }
  }

  void menu(const QStringList& selected)
  {
    select(selected);
    emit ui.filetree->customContextMenuRequested(QPoint(10, 10));
    QTest::qWait(20);
  }

  bool pressDelete()
  {
    ui.filetree->setFocus();
    QApplication::processEvents();
    return tab->deleteRequested();
  }

  QStringList removed()
  {
    QStringList result;
    if (!g_removals.empty()) {
      for (const QString& p : g_removals.back()) {
        result << QDir(at()).relativeFilePath(p);
      }
    }
    result.sort();
    return result;
  }
};

// ---- deleting

void deleting()
{
  Rig r({"meta.ini", "a.esp", "b.esp", "textures/x.dds", "textures/armor/y.dds",
         "textures/armor/steel/z.dds", "meshes/m.nif"});
  kit::DialogCloser closer;
  // the key only counts when the tree has the focus
  r.select({"a.esp"});
  r.ui.openInExplorer->setFocus();
  QApplication::processEvents();
  CHECK(!r.tab->deleteRequested());
  CHECK(closer.texts.empty());
  // nothing selected
  r.ui.filetree->selectionModel()->clearSelection();
  CHECK(r.pressDelete());
  CHECK(closer.texts.empty() && g_removals.empty());

  // No (the default)
  r.select({"a.esp"});
  r.pressDelete();
  CHECK(closer.texts.size() == 1 &&
        closer.texts.back() == "Move \"a.esp\" to the Recycle Bin?");
  CHECK(g_removals.empty() && QFileInfo::exists(at("a.esp")));
  CHECK(r.modified->isEmpty());

  // Yes
  closer.answers = {QMessageBox::Yes};
  r.pressDelete();
  CHECK(r.removed() == QStringList({"a.esp"}));
  CHECK(!g_recycled.empty() && g_recycled.back());
  CHECK(!QFileInfo::exists(at("a.esp")) && QFileInfo::exists(at("b.esp")));
  CHECK(r.modified->size() == 1 && r.modified->at(0).at(0).toInt() == -1);

  // the mod's meta.ini always stays
  r.select({"meta.ini"});
  const auto asked = closer.texts.size();
  r.pressDelete();
  CHECK(closer.texts.size() == asked + 1 && closer.texts.back().startsWith("meta.ini stays"));
  CHECK(QFileInfo::exists(at("meta.ini")) && g_removals.size() == 1);
  closer.answers = {QMessageBox::Yes};
  r.select({"meta.ini", "b.esp"});
  r.pressDelete();
  CHECK(closer.texts.back().startsWith("Move \"b.esp\" to the Recycle Bin?") &&
        closer.texts.back().contains("meta.ini stays"));
  CHECK(r.removed() == QStringList({"b.esp"}));
  CHECK(QFileInfo::exists(at("meta.ini")));

  // a folder takes what's inside along, also after the tree has shown its folders
  r.expand("textures");
  r.expand("textures/armor");
  r.expand("textures/armor/steel");
  r.index("textures/armor/steel/z.dds");
  r.expand("meshes");
  QTest::qWait(300);
  closer.answers = {QMessageBox::Yes};
  r.select({"textures", "textures/x.dds"});
  closer.texts.clear();
  r.pressDelete();
  QTest::qWait(100);
  CHECK(r.removed() == QStringList({"textures"}));
  CHECK(!QFileInfo::exists(at("textures")));
  CHECK(closer.texts.size() == 1);   // nothing couldn't be removed
  // the tree is as it was: same root, the other folders open
  CHECK(r.model()->rootPath() == at());
  CHECK(r.index("meta.ini").isValid() &&
        r.index("meta.ini").parent() == r.ui.filetree->rootIndex());
  CHECK(QTest::qWaitFor(
      [&] { return r.ui.filetree->isExpanded(r.model()->index(at("meshes"))); }, 3000));
  CHECK(!(r.model()->flags(r.index("meta.ini")) & Qt::ItemIsEditable));
  CHECK(!r.model()->isReadOnly());
  // and it still renames, saying so
  const auto before = r.modified->size();
  r.model()->setData(r.index("meshes/m.nif"), "n.nif");
  CHECK(QTest::qWaitFor([&] { return r.modified->size() > before; }, 3000));
  CHECK(QFileInfo::exists(at("meshes/n.nif")));

  // a file in use stays: said, unless the user stopped it
  Rig h({"held.esp", "free.esp"});
  HANDLE held = ::CreateFileW(
      QDir::toNativeSeparators(at("held.esp")).toStdWString().c_str(), GENERIC_READ, 0,
      nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  closer.texts.clear();
  closer.answers = {QMessageBox::Yes, QMessageBox::Ok};
  h.select({"held.esp", "free.esp"});
  h.pressDelete();
  CHECK(closer.texts.size() == 2 && closer.texts.back().contains("couldn't be removed"));
  CHECK(kit::logHas("failed to delete"));
  CHECK(QFileInfo::exists(at("held.esp")) && !QFileInfo::exists(at("free.esp")));
  g_aborted      = true;
  closer.answers = {QMessageBox::Yes};
  CHECK(QTest::qWaitFor([&] { return h.index("held.esp").isValid(); }, 10000));
  h.select({"held.esp"});
  h.pressDelete();
  CHECK(closer.texts.size() == 3);
  ::CloseHandle(held);

  // what a program removes while the question is open is left out, and nothing
  // is said to have failed
  {
    Rig g({"gone.esp", "stays.esp"});
    const auto removeMeanwhile = [&] {
      closer.enabled = false;
      closer.texts.clear();
      closer.answers = {QMessageBox::Yes};
      QTimer::singleShot(100, [&] {
        CHECK(QFile::remove(at("gone.esp")));
        closer.enabled = true;
      });
      g.pressDelete();
    };
    g.select({"gone.esp", "stays.esp"});
    removeMeanwhile();
    CHECK(g.removed() == QStringList({"stays.esp"}));
    CHECK(closer.texts.size() == 1 && g.modified->size() == 1);
    // all of it gone: nothing to remove, the mod is still read again
    kit::write(at("gone.esp"), "x");
    g.select({"gone.esp"});
    removeMeanwhile();
    CHECK(g_removals.size() == 1);
    CHECK(closer.texts.size() == 1 && g.modified->size() == 2);
  }
}

// ---- hiding

void hiding()
{
  Rig r({"meta.ini", "a.esp", "b.esp", "c.esp.mohidden", "dir/d.txt"});
  MenuPicker picker;
  kit::DialogCloser closer;
  picker.choose = {"&Hide"};
  r.menu({"a.esp"});
  CHECK(QFileInfo::exists(at("a.esp.mohidden")) && !QFileInfo::exists(at("a.esp")));
  CHECK(r.modified->size() == 1);
  picker.choose = {"&Un-hide"};
  r.menu({"c.esp.mohidden"});
  CHECK(QFileInfo::exists(at("c.esp")));

  // several: each that can; meta.ini is left alone
  picker.choose = {"&Hide"};
  r.menu({"meta.ini", "b.esp", "dir", "a.esp.mohidden"});
  CHECK(QFileInfo::exists(at("meta.ini")));
  CHECK(QFileInfo::exists(at("b.esp.mohidden")) &&
        QFileInfo::exists(at("dir.mohidden/d.txt")));
  picker.choose = {"&Un-hide"};
  r.menu({"b.esp.mohidden", "dir.mohidden", "c.esp"});
  CHECK(QFileInfo::exists(at("b.esp")) && QFileInfo::exists(at("dir/d.txt")));

  // a file in the way: cancelling stops there
  kit::write(at("b.esp.mohidden"), "older");
  kit::write(at("c.esp.mohidden"), "older");
  r.index("b.esp.mohidden");
  r.index("c.esp.mohidden");
  closer.answers = {QMessageBox::Cancel};
  picker.choose  = {"&Hide"};
  const auto before = r.modified->size();
  r.menu({"b.esp", "c.esp"});
  CHECK(closer.texts.size() == 1);
  CHECK(QFileInfo::exists(at("b.esp")) && QFileInfo::exists(at("c.esp")));
  CHECK(kit::read(at("b.esp.mohidden")) == "older");
  CHECK(r.modified->size() == before);
  // skipping keeps going
  closer.answers = {QMessageBox::No, QMessageBox::No};
  picker.choose  = {"&Hide"};
  r.menu({"b.esp", "c.esp"});
  CHECK(QFileInfo::exists(at("b.esp")) && kit::read(at("c.esp.mohidden")) == "older");

  // a folder the tree has shown the folders of
  Rig s({"tex/armor/steel/z.dds", "tex/x.dds"});
  s.expand("tex");
  s.expand("tex/armor");
  s.expand("tex/armor/steel");
  s.index("tex/armor/steel/z.dds");
  QTest::qWait(300);
  closer.texts.clear();
  picker.choose = {"&Hide"};
  s.menu({"tex"});
  QTest::qWait(100);
  CHECK(closer.texts.empty());
  CHECK(QFileInfo::exists(at("tex.mohidden/armor/steel/z.dds")));
  CHECK(s.modified->size() == 1);
  CHECK(s.index("tex.mohidden").isValid());
  s.expand("tex.mohidden");
  s.expand("tex.mohidden/armor");
  s.index("tex.mohidden/armor/steel");
  QTest::qWait(300);
  picker.choose = {"&Un-hide"};
  s.menu({"tex.mohidden"});
  QTest::qWait(100);
  CHECK(closer.texts.empty());
  CHECK(QFileInfo::exists(at("tex/armor/steel/z.dds")));
}

// Bulk and nested selections used to lose both visibility commands at
// fifty rows, or try to rename a child through a path that no longer exists.
void bulkVisibility()
{
  QStringList files;
  for (int i = 0; i < 50; ++i) {
    files << QString("sample%1.dds").arg(i);
  }
  QStringList mixed = files;
  mixed << "old.esp.mohidden" << "meta.ini";
  Rig r(mixed);
  MenuPicker picker;
  kit::DialogCloser closer;
  r.menu(files);
  CHECK(picker.entries.contains("&Hide") && !picker.entries.contains("&Un-hide"));
  picker.choose = {"&Hide"};
  r.menu(mixed);
  CHECK(picker.entries.contains("&Hide") && picker.entries.contains("&Un-hide"));
  CHECK(QFileInfo::exists(at("meta.ini")) && QFileInfo::exists(at("old.esp.mohidden")));
  for (const QString& name : files) {
    CHECK(QFileInfo::exists(at(name + ".mohidden")));
  }
  CHECK(closer.texts.empty());

  Rig s({"tex/sub/a.dds", "tex/sub/other.dds"});
  s.expand("tex");
  s.expand("tex/sub");
  picker.choose = {"&Hide"};
  s.menu({"tex", "tex/sub/a.dds"});
  CHECK(QFileInfo::exists(at("tex.mohidden/sub/a.dds.mohidden")));
  CHECK(QFileInfo::exists(at("tex.mohidden/sub/other.dds")));
  s.expand("tex.mohidden");
  s.expand("tex.mohidden/sub");
  picker.choose = {"&Un-hide"};
  s.menu({"tex.mohidden", "tex.mohidden/sub/a.dds.mohidden"});
  CHECK(QFileInfo::exists(at("tex/sub/a.dds")));
  CHECK(QFileInfo::exists(at("tex/sub/other.dds")));
  CHECK(closer.texts.empty() && s.modified->size() == 2);
}

// ---- renaming and new folders

void renaming()
{
  Rig r({"meta.ini", "a.esp", "b.esp", "dir/d.txt"});
  MenuPicker picker;
  kit::DialogCloser closer;
  const auto rename = [&](const QString& from, const QString& to) {
    return r.model()->setData(r.index(from), to);
  };
  for (const char* bad : {"", "  ", ".", "..", "x/y", "x?", "dot.", "space ", "con",
                          "b.esp", "meta.ini"}) {
    const auto said = closer.texts.size();
    CHECK(!rename("a.esp", bad));
    CHECK(closer.texts.size() == said + 1);
    CHECK(closer.texts.back().contains("couldn't be renamed"));
  }
  CHECK(QFileInfo::exists(at("a.esp")) && kit::read(at("b.esp")) == "b.esp");
  const auto said = closer.texts.size();
  CHECK(rename("a.esp", "a.esp"));
  CHECK(closer.texts.size() == said);
  // only the case
  CHECK(rename("a.esp", "A.esp"));
  CHECK(QDir(at()).entryList(QDir::Files).contains("A.esp"));
  CHECK(QTest::qWaitFor([&] { return r.modified->size() == 1; }, 3000));
  // held open by another program
  {
    HANDLE held = ::CreateFileW(
        QDir::toNativeSeparators(at("b.esp")).toStdWString().c_str(), GENERIC_READ, 0,
        nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    CHECK(!rename("b.esp", "c.esp"));
    CHECK(closer.texts.back().contains("Close programs using it"));
    ::CloseHandle(held);
  }
  // the headings and kinds
  CHECK(r.model()->headerData(3, Qt::Horizontal).toString() == "Date modified");
  CHECK(!r.model()->headerData(0, Qt::Horizontal).toString().isEmpty());
  const auto kind = [&](const QString& name) {
    const QModelIndex i = r.index(name);
    return r.model()->data(i.sibling(i.row(), 2)).toString();
  };
  CHECK(kind("b.esp") == "ESP file" && kind("dir") == "Folder");
  kit::write(at("plain"));
  CHECK(kind("plain") == "File");

  // F2 through the menu edits the name; meta.ini's can't be
  picker.choose = {"&Rename"};
  r.menu({"b.esp"});
  CHECK(QTest::qWaitFor(
      [&] { return r.ui.filetree->viewport()->findChild<QLineEdit*>() != nullptr; },
      3000));
  r.menu({"meta.ini"});
  CHECK(picker.disabled.contains("&Rename") && picker.disabled.contains("&Delete…") &&
        picker.disabled.contains("&Hide"));

  // new folders: in the mod, inside a folder, beside a file
  Rig n({"a.esp", "dir/d.txt"});
  picker.choose = {"&New folder"};
  n.menu({});
  CHECK(QFileInfo(at("New Folder")).isDir());
  n.index("New Folder");
  n.window->setFocus();
  picker.choose = {"&New folder"};
  n.menu({"a.esp"});
  CHECK(QFileInfo(at("New Folder1")).isDir());
  n.window->setFocus();
  picker.choose = {"&New folder"};
  n.menu({"dir"});
  CHECK(QFileInfo(at("dir/New Folder")).isDir());
}

// ---- the menu and opening

void opening()
{
  Rig r({"meta.ini", "tool.exe", "readme.txt", "picture.png", "dir/d.txt",
         "x.mohidden"});
  MenuPicker picker;
  r.menu({});
  CHECK(picker.entries == QStringList({"Show in &folder", "&New folder", "&Rename"}));
  picker.choose = {"Show in &folder"};
  r.menu({});
  CHECK(g_explored == QStringList({at()}));

  r.menu({"tool.exe"});
  CHECK(picker.entries.value(0) == "&Execute" &&
        picker.entries.contains("Execute with &VFS"));
  CHECK(picker.bold == QStringList({"&Execute"}));
  picker.choose = {"&Execute"};
  r.menu({"tool.exe"});
  picker.choose = {"Execute with &VFS"};
  r.menu({"tool.exe"});
  CHECK(fake::calls == QStringList({"run tool.exe plain", "run tool.exe vfs"}));

  fake::calls.clear();
  picker.choose = {"&Open"};
  r.menu({"readme.txt"});
  picker.choose = {"Open with &VFS"};
  r.menu({"readme.txt"});
  CHECK(fake::calls == QStringList({"run readme.txt plain", "run readme.txt vfs"}));
  g_explored.clear();
  picker.choose = {"Show in &folder"};
  r.menu({"readme.txt"});
  CHECK(g_explored == QStringList({at("readme.txt")}));
  picker.choose = {"Copy"};
  r.menu({"readme.txt"});

  // a picture previews or opens, in the order the settings say
  r.menu({"picture.png"});
  CHECK(picker.entries.indexOf("&Open") < picker.entries.indexOf("&Preview"));
  Settings::instance().m_interface.previews = true;
  r.menu({"picture.png"});
  CHECK(picker.entries.indexOf("&Preview") < picker.entries.indexOf("&Open"));
  fake::calls.clear();
  picker.choose = {"&Preview"};
  r.menu({"picture.png"});
  CHECK(fake::calls == QStringList({"preview TheMod picture.png"}));
  // double click: preview when set, else open; folders only open in the tree
  fake::calls.clear();
  r.select({"picture.png"});
  emit r.ui.filetree->activated(r.index("picture.png"));
  r.select({"readme.txt"});
  emit r.ui.filetree->activated(r.index("readme.txt"));
  Settings::instance().m_interface.previews = false;
  r.select({"picture.png"});
  emit r.ui.filetree->activated(r.index("picture.png"));
  r.select({"dir"});
  emit r.ui.filetree->activated(r.index("dir"));
  r.select({"dir", "readme.txt"});
  emit r.ui.filetree->activated(r.index("dir"));
  CHECK(fake::calls == QStringList({"preview TheMod picture.png",
                                    "run readme.txt plain", "run picture.png plain"}));

  // no VFS for a mod that is off, can't be enabled or isn't found
  r.profile.m_enabled = false;
  r.menu({"tool.exe"});
  CHECK(!picker.entries.contains("Execute with &VFS"));
  r.profile.m_enabled = true;
  ModInfo::s_index    = UINT_MAX;
  r.menu({"tool.exe"});
  CHECK(!picker.entries.contains("Execute with &VFS"));
  CHECK(kit::logHas("not found (filetree)"));

  // several: only hide, un-hide and delete as they apply
  r.menu({"readme.txt", "x.mohidden"});
  CHECK(picker.entries.contains("&Hide") && picker.entries.contains("&Un-hide") &&
        picker.entries.contains("&Delete…"));
  CHECK(!picker.entries.contains("&Open") && picker.disabled.contains("&New folder") &&
        picker.disabled.contains("&Rename"));
  r.menu({"x.mohidden"});
  CHECK(!picker.entries.contains("&Hide") && picker.entries.contains("&Un-hide"));

  // the button, and the tab's own commands without a selection
  g_explored.clear();
  r.ui.openInExplorer->click();
  CHECK(g_explored == QStringList({at()}));
  fake::calls.clear();
  r.ui.filetree->selectionModel()->clearSelection();
  emit r.ui.filetree->activated(QModelIndex());
  CHECK(fake::calls.isEmpty());

  // clearing and the columns
  CHECK(r.ui.filetree->columnWidth(2) >= 180);
  r.tab->saveState(Settings::instance());
  CHECK(Settings::instance().m_geometry.saved == QStringList({"state"}));
  Settings::instance().m_geometry.hasState = true;
  r.tab->restoreState(Settings::instance());
  r.tab->clear();
  CHECK(r.tab->canClose());
}

// commands with the wrong selection, a model that can't change and a folder that can't
// take a new one
void odd()
{
  Rig r({"a.esp", "b.esp", "shots.png/"});
  MenuPicker picker;
  kit::DialogCloser closer;

  // only the name column of a writable tree renames
  const QModelIndex a = r.index("a.esp");
  CHECK(!r.model()->setData(a, "z.esp", Qt::DisplayRole));
  CHECK(!r.model()->setData(a.sibling(a.row(), 1), "z", Qt::EditRole));
  CHECK(QFileInfo::exists(at("a.esp")));

  // two rows: nothing to open, preview, rename or make a folder in
  r.select({"a.esp", "b.esp"});
  r.tab->onOpen();
  r.tab->onRunHooked();
  r.tab->onPreview();
  r.tab->onRename();
  r.tab->onCreateDirectory();
  CHECK(fake::calls.isEmpty());
  CHECK(r.ui.filetree->viewport()->findChild<QLineEdit*>() == nullptr);
  CHECK(!QFileInfo::exists(at("New Folder")));
  // a read-only tree renames nothing
  r.select({"a.esp"});
  r.model()->setReadOnly(true);
  r.tab->onRename();
  QApplication::processEvents();
  CHECK(r.ui.filetree->viewport()->findChild<QLineEdit*>() == nullptr);
  r.model()->setReadOnly(false);

  // a folder named like a picture
  picker.choose = {};
  r.menu({"shots.png"});
  CHECK(!picker.entries.contains("&Preview") && !picker.entries.contains("&Open"));
  fake::calls.clear();
  r.tab->onPreview();
  CHECK(fake::calls.isEmpty());

  // Delete from the menu
  picker.choose  = {"&Delete…"};
  closer.answers = {QMessageBox::Yes};
  r.menu({"b.esp"});
  CHECK(r.removed() == QStringList({"b.esp"}));
  CHECK(!QFileInfo::exists(at("b.esp")) && QFileInfo::exists(at("a.esp")));

  // no right to make folders in the mod: told
  const std::wstring folder = QDir::toNativeSeparators(at()).toStdWString();
  const auto rights         = [&](const wchar_t* sddl) {
    PSECURITY_DESCRIPTOR sd = nullptr;
    CHECK(::ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl, SDDL_REVISION_1,
                                                                &sd, nullptr));
    CHECK(::SetFileSecurityW(folder.c_str(), DACL_SECURITY_INFORMATION, sd));
    ::LocalFree(sd);
  };
  rights(L"D:P(D;;0x4;;;WD)(A;OICI;FA;;;WD)");
  r.ui.filetree->selectionModel()->clearSelection();
  closer.texts.clear();
  r.tab->onCreateDirectory();
  rights(L"D:P(A;OICI;FA;;;WD)");
  CHECK(closer.texts.size() == 1 &&
        closer.texts.back() == "Failed to create \"New Folder\"");
  CHECK(!QFileInfo::exists(at("New Folder")));
}
}  // namespace

int main(int argc, char** argv)
{
  kit::redirect(argc, argv);
  QApplication app(argc, argv);
  app.setQuitOnLastWindowClosed(false);
  kit::captureLog("modfiletree_test");
  g_root = kit::scratch("modfiletree");
  g_bin  = g_root + "/bin";

  const std::pair<const char*, void (*)()> parts[] = {{"deleting", deleting},
                                                      {"hiding", hiding},
                                                      {"bulk", bulkVisibility},
                                                      {"renaming", renaming},
                                                      {"opening", opening},
                                                      {"odd", odd}};
  const QByteArray only = qgetenv("MO2R_FT_ONLY");
  for (const auto& [name, part] : parts) {
    if (!only.isEmpty() && !only.split(',').contains(name)) {
      continue;
    }
    std::printf("-- %s\n", name);
    part();
  }
  return kit::finish("modfiletree_test");
}
