// MO2 Revamped: tests for modlistviewactions.cpp (not shipped), what the mod list's menus
// and buttons do: installing, creating, sorting, renaming, removing, backups, hidden files,
// categories, the CSV export, the mod information windows and Overwrite. The core, the lists,
// Nexus and the windows are stand-ins (modlistactions_fakes.h, force-included); the files are
// real ones in the temp folder. modlistviewactions.cpp is part of this source: the shell's
// move and "open" are stand-ins, so nothing is opened and nothing reaches the Recycle Bin.
// Build and run: coverage.ps1 -Only organizer -OnlyTests modlistactions_test
#include "modlistviewactions.h"

#include "csvbuilder.h"
#include "filerenamer.h"
#include "modelutils.h"
#include "colorseam.h"
#include "testkit.h"
#include "testlog.h"

#include <revampedtheme.h>

#include <QApplication>
#include <QBuffer>
#include <QButtonGroup>
#include <QCheckBox>
#include <QColorDialog>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFrame>
#include <QGridLayout>
#include <QGroupBox>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPointer>
#include <QProcess>
#include <QProgressDialog>
#include <QRadioButton>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QSettings>
#include <QStandardPaths>
#include <QTimer>

#include <sddl.h>

#include <deque>
#include <functional>

using fake::calls;

namespace
{
QStringList g_opened;
// what the stand-in move of Overwrite does
enum class Move
{
  Works,
  Cancelled,
  FailsAtOnce,
  FailsHalfway
};
Move g_move = Move::Works;

// what restoring the hidden files of a folder answers
FileRenamer::RenameResults g_restore = FileRenamer::RESULT_OK;
}  // namespace

FileRenamer::RenameResults restoreHiddenFilesRecursive(FileRenamer&, const QString& dir)
{
  fake::call("restore " + QFileInfo(dir).fileName());
  return g_restore;
}

// moves "<folder>\*" into the other folder
bool testShellMove(const QString& source, const QString& destination, bool, QWidget*)
{
  fake::call("move");
  const QDir from(QDir::fromNativeSeparators(source).chopped(2));
  if (g_move == Move::Cancelled) {
    ::SetLastError(ERROR_CANCELLED);
    return false;
  }
  if (g_move == Move::FailsAtOnce) {
    ::SetLastError(ERROR_ACCESS_DENIED);
    return false;
  }
  for (const QString& name :
       from.entryList(QDir::AllEntries | QDir::NoDotAndDotDot, QDir::Name)) {
    QDir().rename(from.filePath(name),
                  QDir::fromNativeSeparators(destination) + "/" + name);
    if (g_move == Move::FailsHalfway) {
      ::SetLastError(ERROR_SHARING_VIOLATION);
      return false;
    }
  }
  return true;
}

namespace testshell
{
void Open(const QUrl& url)
{
  g_opened << url.toString();
}
void Explore(const QString& path)
{
  g_opened << path;
}
}  // namespace testshell

#define shellMove ::testShellMove
#define shell testshell
// the copy of each file, which a test steps into: what it runs before says whether the
// copy is then cancelled, as Windows does once the progress routine asks for it
namespace
{
std::function<bool(const QString&)> g_beforeCopy;
std::function<void(const QString&)> g_afterCopy;

BOOL testCopyFile(LPCWSTR from, LPCWSTR to, LPPROGRESS_ROUTINE routine, LPVOID data,
                  LPBOOL cancel, DWORD flags)
{
  const QString name = QFileInfo(QString::fromWCharArray(from)).fileName();
  if (g_beforeCopy && g_beforeCopy(name)) {
    const LARGE_INTEGER none{};
    if (routine(none, none, none, none, 1, CALLBACK_CHUNK_FINISHED, nullptr, nullptr,
                data) == PROGRESS_CANCEL) {
      ::SetLastError(ERROR_REQUEST_ABORTED);
      return FALSE;
    }
  }
  const BOOL copied = ::CopyFileExW(from, to, routine, data, cancel, flags);
  if (copied && g_afterCopy) {
    g_afterCopy(name);
  }
  return copied;
}
}  // namespace

#define CopyFileExW testCopyFile
#include "modlistviewactions.cpp"
#undef CopyFileExW
#undef shell
#undef shellMove

void setExceptionHandlers() {}

namespace
{
using N = QStringList;

// answers the windows that open, one queued handler each; a window nobody expected is a
// failure and is closed
class Script
{
public:
  std::deque<std::function<void(QWidget*)>> steps;
  QStringList texts;
  QStringList titles;
  int unexpected = 0;

  Script()
  {
    m_timer.setInterval(10);
    QObject::connect(&m_timer, &QTimer::timeout, [this] {
      QWidget* w = QApplication::activeModalWidget();
      if (!w || w == m_last || qobject_cast<QProgressDialog*>(w)) {
        return;
      }
      m_last = w;
      titles << w->windowTitle();
      if (auto* box = qobject_cast<QMessageBox*>(w)) {
        texts << box->text();
      }
      if (steps.empty()) {
        ++unexpected;
        std::printf("unexpected window: %s %s\n", qUtf8Printable(w->windowTitle()),
                    texts.isEmpty() ? "" : qUtf8Printable(texts.last()));
        static_cast<QDialog*>(w)->reject();
        return;
      }
      auto step = std::move(steps.front());
      steps.pop_front();
      step(w);
    });
    m_timer.start();
  }

  // a message box's button
  void press(QMessageBox::StandardButton which)
  {
    steps.push_back([which](QWidget* w) {
      auto* box = qobject_cast<QMessageBox*>(w);
      CHECK(box != nullptr && box->button(which) != nullptr);
      if (box && box->button(which)) {
        box->button(which)->click();
      } else {
        static_cast<QDialog*>(w)->reject();
      }
    });
  }

  // a name prompt of the mod list
  void name(const QString& text, bool ok = true)
  {
    steps.push_back([text, ok](QWidget* w) {
      auto* edit = w->findChild<QLineEdit*>("modListNameEdit");
      CHECK(edit != nullptr);
      if (edit) {
        edit->setText(text);
      }
      auto* dialog = static_cast<QDialog*>(w);
      ok ? dialog->accept() : dialog->reject();
    });
  }

  void input(const QString& text, bool ok = true)
  {
    steps.push_back([text, ok](QWidget* w) {
      auto* dialog = qobject_cast<QInputDialog*>(w);
      CHECK(dialog != nullptr);
      if (dialog) {
        dialog->setTextValue(text);
        ok ? dialog->accept() : dialog->reject();
      }
    });
  }

  void color(const QColor& c, bool ok = true)
  {
    steps.push_back([c, ok](QWidget* w) {
      auto* dialog = qobject_cast<QColorDialog*>(w);
      CHECK(dialog != nullptr);
      if (dialog) {
        dialog->setCurrentColor(c);
        ok ? dialog->accept() : dialog->reject();
      }
    });
  }

  bool done() const { return steps.empty() && unexpected == 0; }

  void beforeLastAnswer(const std::function<void()>& change)
  {
    auto answer  = std::move(steps.back());
    steps.back() = [change, answer](QWidget* w) {
      change();
      answer(w);
    };
  }

private:
  QTimer m_timer;
  QPointer<QWidget> m_last;
};

QString g_root;

struct Rig
{
  QWidget window;
  OrganizerCore core;
  FilterList filters;
  PluginListView plugins;
  QObject receiver;
  ModListView* view;
  std::unique_ptr<ModListViewActions> actions;
  QStringList errors;

  Rig()
  {
    g_root = kit::scratch("modlistactions");
    ModInfo::all.clear();
    ModInfo::checkStarts = false;
    ModInfoDialog::script = nullptr;
    OverwriteInfoDialog::throws = false;
    ListDialog::accept = false;
    ListDialog::answer.clear();
    ListDialog::offered.clear();
    SaveTextAsDialog::text.clear();
    SaveTextAsDialog::throws = false;
    FileDialogMemory::next.clear();
    FileDialogMemory::whilePicking = {};
    GlobalSettings::credentials  = false;
    GlobalSettings::hideQuestion = false;
    NexusInterface::instance().manager.signedIn = false;
    CategoryFactory::instance().nexus.clear();
    MOShared::g_removeFails   = false;
    MOShared::g_removeAborted = false;
    g_move    = Move::Works;
    g_restore = FileRenamer::RESULT_OK;
    g_opened.clear();
    calls.clear();
    kit::logLines().clear();

    core.newModsIn                = g_root + "/mods";
    core.m_settings.m_paths.m_mods = g_root + "/mods";
    core.m_downloadsPath          = g_root + "/downloads";
    core.downloads.directory      = g_root + "/downloads";
    QDir().mkpath(g_root + "/mods");
    QDir().mkpath(g_root + "/downloads");

    view            = new ModListView(&window);
    view->list      = &core.list;
    view->selection = new QItemSelectionModel(&core.list, view);
    actions         = std::make_unique<ModListViewActions>(
        core, filters, CategoryFactory::instance(), view, &plugins, &receiver);
  }

  // a mod with its folder, at the next priority
  ModInfo::Ptr add(const QString& name, std::set<ModInfo::EFlag> flags = {})
  {
    auto mod     = ModInfo::Ptr::create();
    mod->m_name  = name;
    mod->m_path  = g_root + "/mods/" + name;
    mod->m_flags = std::move(flags);
    QDir().mkpath(mod->m_path);
    const auto i = static_cast<unsigned int>(ModInfo::all.size());
    ModInfo::all.push_back(mod);
    auto* item = new QStandardItem(name);
    item->setData(static_cast<int>(i), ModList::IndexRole);
    item->setData(static_cast<int>(i), ModList::PriorityRole);
    auto* second = new QStandardItem;
    second->setData(static_cast<int>(i), ModList::IndexRole);
    core.list.appendRow({item, second});
    core.profile.byPriority[static_cast<int>(i)] = i;
    return mod;
  }

  ModInfo::Ptr separator(const QString& name)
  {
    return add(name + "_separator", {ModInfo::FLAG_SEPARATOR});
  }

  QModelIndex at(int row, int column = 0) { return core.list.index(row, column); }

  QModelIndexList rows(std::initializer_list<int> list)
  {
    QModelIndexList result;
    for (int row : list) {
      result << at(row);
    }
    return result;
  }

  // the calls that start with this
  QStringList called(const QString& start) const
  {
    return calls.filter(QRegularExpression("^" + QRegularExpression::escape(start)));
  }
};

// ---------------------------------------------------------------------------------

void testInstall()
{
  Rig r;
  r.add("A");
  r.separator("one");
  r.add("B");
  r.separator("two");
  r.add("C");
  Script script;

  // from a file: at the mod's priority, at the end of the separator's section
  r.actions->installMod("x.zip");
  r.actions->installMod("x.zip", r.at(2));
  CHECK(r.core.lastSection.isEmpty());
  r.actions->installMod("x.zip", r.at(1));  // separator "one": before "two"
  r.actions->installMod("x.zip", r.at(3));  // the last separator: the end
  CHECK(r.core.lastSection == QStringList{"two_separator", "asc"});
  CHECK(calls == N{"install x.zip -1 0 - ", "install x.zip 2 0 - ",
                   "install x.zip 3 0 - ", "install x.zip -1 0 - "});
  calls.clear();

  // descending: below the separator before it, or at priority 0
  r.view->order = Qt::DescendingOrder;
  r.actions->installMod("x.zip", r.at(3));
  r.actions->installMod("x.zip", r.at(1));
  CHECK(calls == N{"install x.zip 2 0 - ", "install x.zip 0 0 - "});
  calls.clear();

  // sorted by something else: the end
  r.view->column = ModList::COL_NAME;
  r.actions->installMod("x.zip", r.at(2));
  CHECK(calls == N{"install x.zip -1 0 - "});
  calls.clear();
  r.view->column = ModList::COL_PRIORITY;

  // asked for: several archives, by name; none chosen does nothing
  r.actions->installMod();
  CHECK(calls.isEmpty());
  CHECK(FileDialogMemory::filter == "Mod Archive (*.zip *.7z)");
  FileDialogMemory::next = {"b.zip", "C.zip", "a.7z"};
  r.view->order          = Qt::AscendingOrder;
  r.actions->installMod("", r.at(2));
  CHECK(calls == N{"installArchives a.7z,b.zip,C.zip 2"});
  calls.clear();
  FileDialogMemory::next = {"two.zip", "one.zip"};
  r.actions->installMod("", r.at(1));
  CHECK(calls == N{"installArchives one.zip,two.zip 3"});
  calls.clear();
  r.view->order = Qt::DescendingOrder;
  FileDialogMemory::next = {"two.zip", "one.zip"};
  r.actions->installMod("", r.at(3));
  CHECK(r.core.lastSection == QStringList{"two_separator", "desc"});
  CHECK(calls == N{"installArchives one.zip,two.zip 2"});

  // a failure is shown
  r.core.installThrows = true;
  script.press(QMessageBox::Ok);
  r.actions->installMod("x.zip");
  CHECK(script.done());
  CHECK(!script.texts.isEmpty() && script.texts.last() == "install broke");
}

void testInsertDuringRefresh()
{
  const auto stopped = [](const Script& script) {
    CHECK(script.done());
    CHECK(script.texts == N{"The mod list changed. Select the destination again."});
    CHECK(calls.isEmpty());
  };
  // An IPC refresh resets the model while the archive picker is open.
  // Both the old and new rows have a valid priority.
  {
    Rig r;
    r.add("A");
    r.add("B");
    Script script;
    FileDialogMemory::next = {"pick.zip"};
    FileDialogMemory::whilePicking = [&] {
      std::swap(ModInfo::all[0], ModInfo::all[1]);
      r.core.list.resetRows();
    };
    script.press(QMessageBox::Ok);
    r.actions->installMod("", r.at(1));
    stopped(script);
  }
  // A cancelled choice stays silent. The global command has no target to lose.
  {
    Rig r;
    r.add("A");
    Script script;
    FileDialogMemory::whilePicking = [&] { r.core.list.resetRows(); };
    r.actions->installMod("", r.at(0));
    CHECK(calls.isEmpty());
    FileDialogMemory::next = {"global.zip"};
    r.actions->installMod();
    CHECK(calls == N{"installArchives global.zip -1"});
    CHECK(script.done());
  }
  // A reset alone invalidates the row, even if the same mod object survived it.
  {
    Rig r;
    r.add("A");
    Script script;
    script.name("Mine");
    script.beforeLastAnswer([&] { r.core.list.resetRows(); });
    script.press(QMessageBox::Ok);
    r.actions->createEmptyMod(r.at(0));
    stopped(script);
    CHECK(!QDir(g_root + "/mods/Mine").exists());
  }
  // The same index can also point at another mod without a model reset.
  {
    Rig r;
    r.add("A");
    r.add("B");
    Script script;
    script.name("Mine");
    script.beforeLastAnswer([] { std::swap(ModInfo::all[0], ModInfo::all[1]); });
    script.press(QMessageBox::Ok);
    r.actions->createEmptyMod(r.at(1));
    stopped(script);
  }
  // Renaming in place during the second dialog must not save a new color.
  {
    Rig r;
    auto mod = r.add("A");
    auto& colors = r.core.m_settings.m_colors;
    colors.mode = ColorSettings::NewSeparatorColor::Choose;
    colors.previous = QColor(1, 2, 3);
    Script script;
    script.name("Section");
    script.color(QColor(4, 5, 6));
    script.beforeLastAnswer([&] { mod->m_name = "Renamed"; });
    script.press(QMessageBox::Ok);
    r.actions->createSeparator(r.at(0));
    stopped(script);
    CHECK(colors.previous == QColor(1, 2, 3));
    CHECK(!QDir(g_root + "/mods/Section_separator").exists());
  }
  {
    Rig r;
    r.add("A");
    Script script;
    script.name("Section");
    script.beforeLastAnswer([&] { r.view->order = Qt::DescendingOrder; });
    script.press(QMessageBox::Ok);
    r.actions->createSeparator(r.at(0));
    stopped(script);
  }
}

void testCreateMod()
{
  // cancelled
  {
    Rig r;
    r.add("A");
    Script script;
    script.name("Mine", false);
    r.actions->createEmptyMod();
    CHECK(calls.isEmpty());
    CHECK(script.done());
  }
  // a name Windows can't use at all asks again; spaces and bad characters go
  {
    Rig r;
    r.add("A");
    r.add("B");
    Script script;
    script.name("..");
    script.name("  My: mod?  ");
    r.actions->createEmptyMod(r.at(1));
    CHECK(script.done());
    CHECK(calls == N{"createMod My mod 1", "refresh", "priority 2 -> 1", "select 2"});
  }
  // without a row to go by it stays at the end
  {
    Rig r;
    Script script;
    script.name("New");
    r.actions->createEmptyMod();
    CHECK(calls == N{"createMod New 1", "refresh", "select 0"});
    CHECK(QDir(g_root + "/mods/New").exists());
  }
  // the names refused, with the reason
  const std::pair<QString, QString> refused[] = {
      {"nul.txt", "Windows doesn't allow"},
      {"x_backup", "are for backups"},
      {"x_separator", "are for separators"},
      {"Data", "reserved name Data"},
      {"a", "already exists"}};
  for (const auto& [name, reason] : refused) {
    Rig r;
    r.add("A");
    Script script;
    script.name(name);
    script.press(QMessageBox::Ok);
    r.actions->createEmptyMod();
    CHECK(script.done());
    CHECK(!script.texts.isEmpty() && script.texts.last().contains(reason));
    CHECK(calls.isEmpty());
  }
  // the core made none (the user cancelled there)
  {
    Rig r;
    r.core.newModsIn.clear();
    Script script;
    script.name("New");
    r.actions->createEmptyMod();
    CHECK(calls == N{"createMod New 1"});
  }
}

void testCreateSeparator()
{
  const auto create = [](Rig& r, const QString& name, const QModelIndex& index = {}) {
    Script script;
    script.name(name);
    r.actions->createSeparator(index);
    CHECK(script.done());
  };

  {
    Rig r;
    Script script;
    script.name("x", false);
    r.actions->createSeparator();
    CHECK(calls.isEmpty());
    script.name("??");
    script.name("x", false);
    r.actions->createSeparator();
    CHECK(calls.isEmpty());
    CHECK(script.done());
  }
  // a mod with the bare name doesn't stop it; above the row, below it when descending
  {
    Rig r;
    r.add("Armor");
    r.add("B");
    create(r, "Armor", r.at(1));
    CHECK(calls ==
          N{"createMod Armor_separator 1", "refresh", "priority 2 -> 1", "select 2"});
    CHECK(!ModInfo::all.back()->color().isValid());
    calls.clear();
    r.view->order = Qt::DescendingOrder;
    create(r, "Other", r.at(1));
    CHECK(r.called("priority") == N{"priority 3 -> 2"});
    calls.clear();
    r.view->column = ModList::COL_NAME;
    create(r, "Third", r.at(1));
    CHECK(r.called("priority").isEmpty());
  }
  // refused
  {
    Rig r;
    r.separator("Taken");
    r.add("Odd_separator");
    for (const auto& [name, reason] : {std::pair<QString, QString>{"nul.txt", "Windows"},
                                       {"taken", "already a separator"},
                                       {"Odd", "A mod with this name"}}) {
      Script script;
      script.name(name);
      script.press(QMessageBox::Ok);
      r.actions->createSeparator();
      CHECK(script.done());
      CHECK(!script.texts.isEmpty() && script.texts.last().contains(reason));
    }
    CHECK(calls.isEmpty());
  }
  // its color, by the setting
  {
    Rig r;
    auto& colors = r.core.m_settings.m_colors;
    colors.mode  = ColorSettings::NewSeparatorColor::Previous;
    create(r, "none yet");
    CHECK(!ModInfo::all.back()->color().isValid());
    colors.previous = QColor(1, 2, 3);
    create(r, "previous");
    CHECK(ModInfo::all.back()->color() == QColor(1, 2, 3));

    colors.mode = ColorSettings::NewSeparatorColor::Choose;
    calls.clear();
    {
      Script script;
      script.name("cancelled");
      script.color(QColor(9, 9, 9), false);
      r.actions->createSeparator();
      CHECK(script.done());
      CHECK(calls.isEmpty());
      CHECK(*colors.previous == QColor(1, 2, 3));
    }
    {
      Script script;
      script.name("chosen");
      script.color(QColor(10, 20, 30));
      r.actions->createSeparator();
      CHECK(script.done());
      CHECK(ModInfo::all.back()->color() == QColor(10, 20, 30));
      CHECK(*colors.previous == QColor(10, 20, 30));
    }

    // random: one no separator has yet, then any of them
    colors.mode = ColorSettings::NewSeparatorColor::Random;
    QSet<QRgb> seen;
    for (auto& mod : ModInfo::all) {
      mod->setColor(QColor());
    }
    for (int i = 0; i < 12; ++i) {
      create(r, "random" + QString::number(i));
      CHECK(ModInfo::all.back()->color().isValid());
      seen.insert(ModInfo::all.back()->color().rgb());
    }
    CHECK(seen.size() == 12);
    create(r, "one more");
    CHECK(seen.contains(ModInfo::all.back()->color().rgb()));
  }
  {
    Rig r;
    r.core.newModsIn.clear();
    create(r, "none");
    CHECK(calls == N{"createMod none_separator 1"});
  }
}

void testEnableAll()
{
  Rig r;
  r.add("A");
  r.add("B");
  Script script;
  // nothing to change: no question
  r.view->counts.visible = {2, 2};
  r.actions->setAllMatchingModsEnabled(true);
  r.view->counts.visible = {2, 0};
  r.actions->setAllMatchingModsEnabled(false);
  CHECK(calls.isEmpty());

  QStringList asked;
  const auto answer = [&](bool yes) {
    script.steps.push_back([&asked, yes](QWidget* w) {
      CHECK(w->objectName() == "bulkModToggleDialog");
      asked << w->windowTitle();
      auto* dialog = static_cast<QDialog*>(w);
      const auto buttons = w->findChildren<QPushButton*>();
      CHECK(buttons.size() == 2);
      // Enter keeps things as they are
      CHECK(buttons.size() == 2 && buttons[1]->isDefault());
      yes ? dialog->accept() : dialog->reject();
    });
  };
  for (bool filtered : {false, true}) {
    r.view->filtered       = filtered;
    r.view->counts.visible = {2, 1};
    answer(false);
    r.actions->setAllMatchingModsEnabled(true);
    CHECK(calls.isEmpty());
    answer(true);
    r.actions->setAllMatchingModsEnabled(true);
    answer(true);
    r.actions->setAllMatchingModsEnabled(false);
    CHECK(calls == N{"active 0,1 1", "active 0,1 0"});
    calls.clear();
  }
  CHECK(script.done());
  CHECK(asked.value(0) == "Enable mods");
  CHECK(asked.value(2) == "Disable mods");
}

void testUpdates()
{
  Rig r;
  r.add("A")->m_nexusId = 11;
  r.add("B")->m_nexusId = 22;
  auto& manager = NexusInterface::instance().manager;

  // not signed in and nothing stored
  r.actions->checkModsForUpdates();
  CHECK(calls.size() == 1 && calls[0].startsWith("message You are not currently"));
  calls.clear();
  r.actions->checkModsForUpdates(r.rows({0}));
  CHECK(calls.size() == 1 && calls[0].startsWith("message You are not currently"));
  calls.clear();

  // a stored sign-in is checked first and the same check goes on after it
  GlobalSettings::credentials = true;
  r.actions->checkModsForUpdates();
  CHECK(calls == N{"doAfterLogin", "startStoredCheck"});
  manager.signedIn = true;
  calls.clear();
  ModInfo::checkStarts = true;
  r.core.afterLogin();
  CHECK(calls == N{"checkAllForUpdate", "requestEndorsementInfo", "requestTrackingInfo",
                   "filter 77"});
  calls.clear();
  // nothing to check and no update known: the filter stays
  ModInfo::checkStarts = false;
  r.actions->checkModsForUpdates();
  CHECK(r.called("filter").isEmpty());
  // an update already known shows them
  ModInfo::all[1]->m_update = true;
  r.actions->checkModsForUpdates();
  CHECK(r.called("filter") == N{"filter 77"});
  calls.clear();

  manager.signedIn = false;
  r.actions->checkModsForUpdates(r.rows({1, 0}));
  CHECK(calls == N{"doAfterLogin", "startStoredCheck"});
  manager.signedIn = true;
  calls.clear();
  r.core.afterLogin();
  CHECK(calls == N{"manualUpdateCheck skyrimse:22,skyrimse:11"});
  calls.clear();

  // offline: nothing
  r.core.m_settings.m_network.offline = true;
  r.actions->checkModsForUpdates(r.rows({0}));
  CHECK(calls.isEmpty());
}

void testCategories()
{
  Rig r;
  auto a         = r.add("A");
  auto b         = r.add("B");
  auto c         = r.add("C");
  auto separator = r.separator("S");
  auto d         = r.add("D");
  CategoryFactory::instance().nexus = {{5, 1}, {6, 2}};

  a->m_nexusCategory = 5;
  a->setCategory(99, true);
  a->setCategory(98, true);
  // the download's file says it for a mod without one of its own
  b->m_installationFile = "b.zip";
  QSettings(g_root + "/downloads/b.zip.meta", QSettings::IniFormat)
      .setValue("category", 6);
  // not mapped: left as it was
  c->m_nexusCategory = 500;
  c->setCategory(99, true);
  separator->m_nexusCategory = 5;

  {
    // Cancelling must not suppress the next warning about replacing categories.
    Script script;
    script.steps.push_back([](QWidget* w) {
      CHECK(w->objectName() == "assignCategoriesDialog");
      auto* box = w->findChild<QCheckBox*>("hideAssignCategoriesWarning");
      CHECK(box != nullptr);
      if (box) {
        box->setChecked(true);
      }
      static_cast<QDialog*>(w)->reject();
    });
    r.actions->assignCategories();
    CHECK(script.done());
    CHECK(a->m_categories == std::set<int>({98, 99}));
    CHECK(!GlobalSettings::hideQuestion);
  }
  {
    Script script;
    script.steps.push_back([](QWidget* w) {
      auto* box = w->findChild<QCheckBox*>("hideAssignCategoriesWarning");
      CHECK(box != nullptr);
      if (box) {
        box->setChecked(true);
      }
      static_cast<QDialog*>(w)->accept();
    });
    r.actions->assignCategories();
    CHECK(script.done());
    CHECK(GlobalSettings::hideQuestion);
  }
  CHECK(a->m_categories == std::set<int>({10}));
  CHECK(a->m_primary == 10);
  CHECK(b->m_categories == std::set<int>({20}));
  CHECK(c->m_categories == std::set<int>({99}));
  CHECK(separator->m_categories.empty());
  CHECK(d->m_categories.empty());
  // the mods left as they were are named: C's category is not linked to any,
  // D has none saved
  CHECK(calls.size() == 2);
  if (calls.size() == 2) {
    CHECK(calls[0] == "notify 0-4");
    CHECK(calls[1].startsWith("message Categories assigned to 2 mod(s)."));
    CHECK(calls[1].contains("(Nexus category 500): C."));
    CHECK(calls[1].contains("no Nexus category saved: D."));
  }

  // asked no more
  {
    Script script;
    r.actions->assignCategories();
    CHECK(script.done());
  }

  // "Remap category": the mapped one becomes the mod's first, kept beside the others
  calls.clear();
  a->m_categories = {99};
  a->m_primary    = 99;
  b->m_categories.clear();
  b->m_primary = -1;
  r.actions->remapCategory(r.rows({0, 1, 2, 3, 4}));
  CHECK(a->m_primary == 10);
  CHECK(a->m_categories == std::set<int>({10, 99}));
  CHECK(b->m_primary == 20);
  CHECK(b->m_categories == std::set<int>({20}));
  CHECK(c->m_primary == 99);
  CHECK(separator->m_primary == -1);
  CHECK(d->m_primary == -1);
  CHECK(calls == N{"notify 0", "notify 1"});

  // an empty list
  r.core.list.clear();
  calls.clear();
  r.actions->assignCategories();
  CHECK(r.called("notify").isEmpty());
}

void testDownloadCategories()
{
  Rig r;
  GlobalSettings::hideQuestion = true;
  CategoryFactory::instance().nexus = {{17, 1}};
  const auto download = [&](const QString& name, const QString& archive, int id) {
    const auto mod = r.add(name);
    mod->m_nexusId = id;
    mod->m_nexusCategory = -1;
    mod->m_installationFile = QDir::toNativeSeparators(archive);
    const auto path = QDir(r.core.downloadsPath()).filePath(archive);
    kit::write(path);
    QSettings meta(path + ".meta", QSettings::IniFormat);
    meta.setValue("modID", id);
    meta.setValue("gameName", "SkyrimSE");
    meta.setValue("repository", "Nexus");
    meta.setValue("category", 17);
    meta.setValue("fileCategory", 2);
    return mod;
  };
  const auto external = g_root + "/external/Oxygen Meter 2.7z";
  const auto a = download("Oxygen", external, 64532);
  const auto b = download("Casting", "subfolder/Casting Bar.zip", 80455);
  const auto c = download("Unmapped", "unmapped.zip", 34);
  QSettings(r.core.downloadsPath() + "/unmapped.zip.meta", QSettings::IniFormat)
      .setValue("category", 501);

  r.actions->remapCategory(r.rows({0}));
  CHECK(a->m_nexusCategory == 17 && a->m_primary == 10);
  CHECK(QFile::remove(external + ".meta"));
  // Only the second of two identically named categories is assigned.
  a->setCategory(10, false);
  a->setCategory(99, true);
  CHECK(a->categories() == QStringList{"c98"});
  r.actions->assignCategories();
  CHECK(a->m_primary == 10);
  CHECK(a->getCategories() == std::set<int>{10});
  CHECK(b->m_nexusCategory == 17 && b->m_primary == 10);
  CHECK(c->m_nexusCategory == 501 && c->m_categories.empty());

  // A stale archive must not replace a mod's manually chosen categories.
  b->setCategory(99, true);
  b->setPrimaryCategory(99);
  b->m_nexusCategory = 0;
  const auto sidecar = r.core.downloadsPath() + "/subfolder/Casting Bar.zip.meta";
  auto change = [&](const QString& key, const QVariant& value) {
    QSettings(sidecar, QSettings::IniFormat).setValue(key, value);
  };
  auto unchanged = [&] {
    r.actions->remapCategory(r.rows({1}));
    CHECK(b->m_nexusCategory == 0 && b->m_primary == 99);
  };
  change("modID", 64532);
  unchanged();
  change("modID", 80455);
  change("gameName", "Fallout4");
  unchanged();
  change("gameName", "SkyrimSE");
  change("repository", "Other");
  unchanged();
  change("repository", "Nexus");
  b->m_repository = "Other";
  unchanged();
  b->m_repository = "Nexus";
  change("category", 0);
  unchanged();
  change("category", 17);
  b->m_installationFile = "../downloads/subfolder/Casting Bar.zip";
  unchanged();
  b->m_installationFile.clear();
  QSettings(r.core.downloadsPath() + "/.meta", QSettings::IniFormat)
      .setValue("category", 17);
  unchanged();

  // The short name, display name and Nexus domain identify the same game.
  // A different game with the same numeric mod ID must still be rejected.
  b->m_installationFile = "subfolder/Casting Bar.zip";
  change("gameName", "skyrimspecialedition");
  b->m_game = "Skyrim";
  unchanged();
  b->m_game = "Skyrim Special Edition";
  r.actions->remapCategory(r.rows({1}));
  CHECK(b->m_nexusCategory == 17 && b->m_primary == 10);
  CHECK(b->getCategories() == std::set<int>({10, 99}));
  b->m_nexusCategory = 0;
  b->m_game = "SkyrimSE";
  b->setPrimaryCategory(99);
  r.actions->remapCategory(r.rows({1}));
  CHECK(b->m_nexusCategory == 17 && b->m_primary == 10);

  // A cached category from a previous repository must not erase a local edit.
  b->m_repository = "Other";
  b->setPrimaryCategory(99);
  r.actions->assignCategories();
  CHECK(b->m_primary == 99 && b->getCategories() == std::set<int>({10, 99}));
}

void testRenamedDownloadCategory()
{
  Rig r;
  GlobalSettings::hideQuestion = true;
  // Synthetic file and category IDs. The title must not be used for matching.
  CategoryFactory::instance().nexus = {{901, 1}, {902, 2}};
  const auto mod = r.add("NGIO NG 2.4.0 Beta 8");
  mod->m_nexusId          = 42161;
  mod->m_installationFile = "old.7z";
  mod->ids                = {{42161, 80001}};
  auto& dl = r.core.downloads;
  const auto path = g_root + "/downloads/renamed.7z";
  kit::write(path);
  using D = DownloadManager;
  const D::Entry valid{path, "skyrimspecialedition", 42161, 80001,
                       D::STATE_INSTALLED, 901, " Nexus "};
  dl.files = {valid};
  r.actions->assignCategories();
  CHECK(mod->m_nexusCategory == 901 && mod->m_primary == 10);
  mod->m_installationFile.clear();
  mod->setCategory(99, true);
  mod->setPrimaryCategory(99);
  mod->m_nexusCategory = 0;
  r.actions->remapCategory(r.rows({0}));
  CHECK(mod->m_nexusCategory == 901 && mod->m_primary == 10);
  CHECK(mod->getCategories() == std::set<int>({10, 99}));

  const auto unchanged = [&] {
    mod->m_nexusCategory = 0;
    mod->setPrimaryCategory(99);
    r.actions->remapCategory(r.rows({0}));
    CHECK(mod->m_nexusCategory == 0 && mod->m_primary == 99);
  };
  dl.files[0].gameName = "Skyrim";
  unchanged();
  dl.files[0].gameName.clear();
  unchanged();
  dl.files[0] = valid;
  dl.files[0].repository = "Other";
  unchanged();
  dl.files[0] = valid;
  dl.files[0].state = D::STATE_PAUSED;
  unchanged();
  dl.files[0] = valid;
  dl.files[0].categoryID = 0;
  dl.files[0].fileCategory = 901;
  unchanged();
  dl.files[0] = valid;
  dl.files[0].fileID = 80002;
  unchanged();
  dl.files[0] = valid;
  mod->ids.clear();
  unchanged();
  mod->ids = {{42161, 80001}};
  mod->m_nexusId = 42162;
  unchanged();
  mod->m_nexusId = 42161;
  dl.files.push_back(valid);
  dl.files.back().categoryID = 902;
  unchanged();
  dl.files.back().fileID = 80002;
  mod->ids.insert({42161, 80002});
  unchanged();
  // An unrelated game with the same IDs must not cause ambiguity.
  dl.files.back().gameName = "Fallout4";
  dl.files.push_back(valid);
  dl.files.back().state = D::STATE_UNINSTALLED;
  dl.files.back().gameName = "SkyrimSE";
  auto other = r.add("Different title");
  other->m_nexusId = 42161;
  other->ids = {{42161, 80001}};
  dl.lookups = 0;
  r.actions->assignCategories();
  CHECK(mod->m_nexusCategory == 901 && mod->m_primary == 10);
  CHECK(other->m_nexusCategory == 901 && other->m_primary == 10);
  CHECK(dl.lookups == static_cast<int>(dl.files.size()));
  dl.lookups = 0;
  r.actions->assignCategories();
  CHECK(dl.lookups == 0);
  mod->setCategory(99, true);
  mod->setPrimaryCategory(99);
  mod->m_game = "Skyrim";
  r.actions->assignCategories();
  CHECK(mod->m_primary == 99);
  mod->m_game = "SkyrimSE";
  r.core.m_settings.mappings = false;
  r.actions->assignCategories();
  r.actions->remapCategory(r.rows({0}));
  CHECK(mod->m_primary == 99);
}

void testCategoriesOfAll()
{
  Rig r;
  GlobalSettings::hideQuestion      = true;
  CategoryFactory::instance().nexus = {{5, 1}};
  r.add("A")->m_nexusCategory = 5;
  // every mod has one: nothing more to say
  calls.clear();
  r.actions->assignCategories();
  CHECK(calls == N{"notify 0-0"});

  // many without one: the first five by name, and how many more
  for (const char* name : {"J", "I", "H", "G", "F", "E"}) {
    r.add(name);
  }
  calls.clear();
  r.actions->assignCategories();
  CHECK(calls.size() == 2 &&
        calls.last().contains(
            "6 mod(s) have no Nexus category saved: E, F, G, H, I and 1 more."));
}

void testSetCategories()
{
  Rig r;
  auto a = r.add("A");
  auto b = r.add("B");
  auto c = r.add("C");
  a->setCategory(1, true);
  b->setCategory(2, true);
  c->setCategory(1, true);

  // one mod: what the menu says
  r.actions->setCategories(r.rows({0}), r.at(0), {{1, false}, {3, true}});
  CHECK(a->m_categories == std::set<int>({3}));
  CHECK(calls == N{"notify 0"});
  CHECK(r.view->selection->isRowSelected(0));
  calls.clear();

  // several: only what changed on the one the menu was opened on goes to the others
  // (3: already set there, so left alone; 4: newly set; 1 stays off there)
  r.actions->setCategories(r.rows({0, 1, 2}), r.at(0),
                           {{1, false}, {3, true}, {4, true}});
  CHECK(a->m_categories == std::set<int>({3, 4}));
  CHECK(b->m_categories == std::set<int>({2, 4}));
  CHECK(c->m_categories == std::set<int>({1, 4}));
  CHECK(calls == N{"notify 0", "notify 1", "notify 2"});

  calls.clear();
  r.actions->setCategories({}, r.at(0), {{9, true}});
  CHECK(!a->categorySet(9));

  // primary: on every mod, or only on those that have it; the list is told about
  // the mods it changed, for its filters and sorting
  calls.clear();
  r.actions->setPrimaryCategory(r.rows({0, 1}), 2, false);
  CHECK(a->m_primary == 3);
  CHECK(b->m_primary == 2);
  CHECK(calls == N{"notify 1"});
  calls.clear();
  r.actions->setPrimaryCategory(r.rows({0, 1}), 7, true);
  CHECK(a->m_primary == 7);
  CHECK(a->categorySet(7));
  CHECK(b->m_primary == 7);
  CHECK(calls == N{"notify 0", "notify 1"});
  CHECK(r.view->selection->isRowSelected(0));
}

void testSorting()
{
  Rig r;
  r.add("A");           // 0
  r.separator("one");   // 1
  r.add("B");           // 2
  r.separator("two");   // 3
  r.add("C");           // 4
  r.core.profile.byPriority[50] = 1000;  // not a mod (the profile's end marker)

  r.actions->sendModsToTop(r.rows({2, 4}));
  r.actions->sendModsToBottom(r.rows({2}));
  CHECK(calls == N{"priorities 2,4 -> 0",
                   QString("priorities 2 -> %1").arg(Profile::MaximumPriority)});
  calls.clear();
  r.core.profile.byPriority.erase(50);

  // a priority typed in
  {
    Script script;
    script.steps.push_back([](QWidget* w) {
      auto* dialog = qobject_cast<QInputDialog*>(w);
      CHECK(dialog && dialog->intValue() == 4);
      static_cast<QDialog*>(w)->reject();
    });
    r.actions->sendModsToPriority(r.rows({4}));
    CHECK(calls.isEmpty());
    script.steps.push_back([](QWidget* w) {
      auto* dialog = qobject_cast<QInputDialog*>(w);
      CHECK(dialog && dialog->intValue() == 0);
      if (dialog) {
        dialog->setIntValue(3);
        dialog->accept();
      }
    });
    r.actions->sendModsToPriority({});
    CHECK(calls == N{"priorities  -> 3"});
    CHECK(script.done());
    calls.clear();
  }

  // into a separator
  const auto send = [&](const QString& separator, std::initializer_list<int> rows) {
    calls.clear();
    ListDialog::accept = true;
    ListDialog::answer = separator;
    r.actions->sendModsToSeparator(r.rows(rows));
    return calls.join(";");
  };
  r.actions->sendModsToSeparator(r.rows({0}));  // cancelled
  CHECK(calls.isEmpty());
  CHECK(ListDialog::offered == N{"one", "two"});
  CHECK(send("", {0}) == "");
  // ascending: the end of its section; a single mod from above shifts by one
  CHECK(send("one", {0}) == "priorities 0 -> 2");
  CHECK(send("one", {4}) == "priorities 4 -> 3");
  CHECK(send("one", {0, 4}) == "priorities 0,4 -> 3");
  CHECK(send("two", {4}) ==
        QString("priorities 4 -> %1").arg(Profile::MaximumPriority));
  // sorted by another column: as ascending
  r.view->column = ModList::COL_NAME;
  r.view->order  = Qt::DescendingOrder;
  CHECK(send("one", {4}) == "priorities 4 -> 3");
  CHECK(ListDialog::offered == N{"one", "two"});
  // descending: the section is the other way round
  r.view->column = ModList::COL_PRIORITY;
  CHECK(send("two", {4}) == "priorities 4 -> 2");
  CHECK(ListDialog::offered == N{"two", "one"});
  CHECK(send("two", {0, 4}) == "priorities 0,4 -> 2");
  CHECK(send("one", {4}) == "priorities 4 -> 0");

  // to the first and the last mod it conflicts with
  calls.clear();
  ModInfo::all[2]->m_overwrite   = {4, 0};
  ModInfo::all[2]->m_overwritten = {1, 3};
  QModelIndexList selection      = r.rows({2});
  selection << QModelIndex();
  r.actions->sendModsToFirstConflict(selection);
  r.actions->sendModsToLastConflict(selection);
  CHECK(calls.size() == 2);
  CHECK(calls.value(0).endsWith("-> 0"));
  CHECK(calls.value(1).endsWith("-> 3"));
  calls.clear();
  r.actions->sendModsToFirstConflict(r.rows({4}));
  r.actions->sendModsToLastConflict(r.rows({4}));
  CHECK(calls.isEmpty());
}

void testRename()
{
  Rig r;
  r.add("A");
  r.view->m_doubleClick.start();
  r.actions->renameMod(r.at(0, ModList::COL_PRIORITY));
  CHECK(calls == N{"edit 0 column 0"});
  CHECK(!r.view->m_doubleClick.isValid());

  r.view->editThrows = true;
  Script script;
  script.press(QMessageBox::Ok);
  r.actions->renameMod(r.at(0));
  CHECK(script.done());
  CHECK(!script.texts.isEmpty() &&
        script.texts.last() == "failed to rename mod: edit broke");
}

void testRemove()
{
  Rig r;
  r.add("A");
  r.add("DLC", {ModInfo::FLAG_FOREIGN});
  r.add("Overwrite", {ModInfo::FLAG_OVERWRITE});
  r.add("B");
  Script script;

  r.actions->removeMods({});
  CHECK(calls == N{"updateModCount", "updatePluginCount"});
  calls.clear();
  // one: the list asks and removes
  r.actions->removeMods(r.rows({3}));
  CHECK(calls == N{"removeRows 3 1", "updateModCount", "updatePluginCount"});
  calls.clear();
  // nothing that can be removed: no question
  r.actions->removeMods(r.rows({1, 2}));
  CHECK(calls.isEmpty());

  script.press(QMessageBox::No);
  r.actions->removeMods(r.rows({0, 1, 3}));
  CHECK(calls == N{"updateModCount", "updatePluginCount"});
  CHECK(!script.texts.isEmpty() && script.texts.last().contains("<li>A</li><li>B</li>"));
  CHECK(!script.texts.isEmpty() && !script.texts.last().contains("DLC"));
  calls.clear();

  script.press(QMessageBox::Yes);
  r.actions->removeMods(r.rows({0, 1, 3}));
  CHECK(calls == N{"watcher off", "removeMods A,B", "watcher on", "updateModCount",
                   "updatePluginCount"});
  calls.clear();

  // the folder watcher comes back when a removal fails
  r.core.list.removeThrows = true;
  script.press(QMessageBox::Yes);
  script.press(QMessageBox::Ok);
  r.actions->removeMods(r.rows({0, 3}));
  CHECK(calls == N{"watcher off", "removeMods A,B", "watcher on"});
  CHECK(!script.texts.isEmpty() &&
        script.texts.last() == "failed to remove mod: removal broke");
  CHECK(script.done());

  // a long list is cut in the question, not in what is removed
  Rig many;
  QModelIndexList all;
  QStringList names;
  for (int i = 0; i < 23; ++i) {
    many.add(QString("m%1").arg(i, 2, 10, QChar('0')));
    names << ModInfo::all.back()->name();
    all << many.at(i);
  }
  script.press(QMessageBox::Yes);
  many.actions->removeMods(all);
  CHECK(script.done());
  CHECK(!script.texts.isEmpty() &&
        script.texts.last().contains("<li>m19</li><li>...</li></ul>"));
  CHECK(many.called("removeMods") == N{"removeMods " + names.join(",")});
}

void testMarks()
{
  Rig r;
  r.add("A");
  r.add("B");
  r.actions->ignoreMissingData(r.rows({0, 1}));
  CHECK(calls == N{"A validated 1", "notify 0", "B validated 1", "notify 1"});
  calls.clear();
  r.actions->setIgnoreUpdate(r.rows({1}), true);
  r.actions->setIgnoreUpdate(r.rows({1}), false);
  CHECK(calls == N{"B ignore 1", "notify 1", "B ignore 0", "notify 1"});
  calls.clear();
  r.actions->markConverted(r.rows({0}));
  CHECK(calls == N{"A converted 1", "notify 0"});
  calls.clear();
  r.actions->setTracked(r.rows({0, 1}), true);
  CHECK(calls == N{"loggedInAction", "A track 1", "B track 1"});
  calls.clear();
  r.actions->setEndorsed(r.rows({0}), true);
  CHECK(calls == N{"loggedInAction", "A endorse 1"});
  calls.clear();
  r.actions->setEndorsed(r.rows({0, 1}), false);
  CHECK(calls.size() == 4 && calls[1].startsWith("message Endorsing multiple"));
  calls.clear();
  r.actions->willNotEndorsed(r.rows({0, 1}));
  CHECK(calls == N{"A never endorse", "B never endorse"});
}

void testVersioning()
{
  Rig r;
  auto a = r.add("A");
  Script script;

  a->m_version = MOBase::VersionInfo("1.5", MOBase::VersionInfo::SCHEME_REGULAR);
  a->m_newest  = MOBase::VersionInfo("1.41", MOBase::VersionInfo::SCHEME_REGULAR);
  script.press(QMessageBox::Cancel);
  r.actions->changeVersioningScheme(r.at(0));
  CHECK(a->m_version.scheme() == MOBase::VersionInfo::SCHEME_REGULAR);
  CHECK(a->m_newest.scheme() == MOBase::VersionInfo::SCHEME_REGULAR);

  // 1.41 is newer than 1.5 only if the numbers after the dot count as a whole
  script.press(QMessageBox::Yes);
  r.actions->changeVersioningScheme(r.at(0));
  CHECK(a->m_version < a->m_newest);
  CHECK(script.done());

  // no way makes an older number newer
  a->m_version = MOBase::VersionInfo("2.0", MOBase::VersionInfo::SCHEME_REGULAR);
  a->m_newest  = MOBase::VersionInfo("1.0", MOBase::VersionInfo::SCHEME_REGULAR);
  script.press(QMessageBox::Yes);
  script.press(QMessageBox::Ok);
  r.actions->changeVersioningScheme(r.at(0));
  CHECK(script.done());
  CHECK(!script.texts.isEmpty() && script.texts.last().contains("nothing was changed"));
  CHECK(a->m_version.canonicalString() == "2.0.0.0" ||
        a->m_version.canonicalString().startsWith("2.0"));
}

void testLinks()
{
  Rig r;
  auto a       = r.add("A");
  a->m_nexusId = 5;
  auto b       = r.add("B");
  b->m_url     = QUrl("https://web.invalid/b");
  auto c       = r.add("C");
  r.add("DLC", {ModInfo::FLAG_FOREIGN});
  Script script;

  r.actions->visitOnNexus(r.rows({0, 1}));
  CHECK(g_opened == N{"https://nexus.invalid/skyrimse/5"});
  CHECK(kit::logHas("mod 'B' has no nexus id"));
  g_opened.clear();
  r.actions->visitWebPage(r.rows({0, 1}));
  CHECK(g_opened == N{"https://web.invalid/b"});
  g_opened.clear();
  r.actions->visitNexusOrWebPage(r.rows({0, 1, 2}));
  CHECK(g_opened == N{"https://nexus.invalid/skyrimse/5", "https://web.invalid/b"});
  CHECK(kit::logHas("mod 'C' has no valid link"));
  g_opened.clear();
  // a row whose mod is gone is passed over
  r.add("gone");
  ModInfo::all.back().reset();
  r.actions->visitNexusOrWebPage(r.rows({4}));
  CHECK(g_opened.isEmpty());
  CHECK(kit::logHas("mod 4 not found"));
  ModInfo::all.pop_back();

  // more than ten ask first
  QModelIndexList eleven;
  for (int i = 0; i < 11; ++i) {
    eleven << r.at(i % 2);
  }
  for (int what = 0; what < 3; ++what) {
    const auto visit = [&] {
      what == 0   ? r.actions->visitOnNexus(eleven)
      : what == 1 ? r.actions->visitWebPage(eleven)
                  : r.actions->visitNexusOrWebPage(eleven);
    };
    g_opened.clear();
    script.press(QMessageBox::No);
    visit();
    CHECK(g_opened.isEmpty());
    script.press(QMessageBox::Yes);
    visit();
    CHECK(g_opened.size() == (what == 2 ? 11 : what == 0 ? 6 : 5));
  }
  CHECK(script.done());

  // the game's own content has no folder of its own to open
  g_opened.clear();
  r.actions->openExplorer(r.rows({0, 3}));
  CHECK(g_opened == N{a->absolutePath()});
}

void testReinstall()
{
  Rig r;
  auto a = r.add("A");
  Script script;

  script.press(QMessageBox::Cancel);
  r.actions->reinstallMod(r.at(0));
  CHECK(!script.texts.isEmpty() && script.texts.last().contains("doesn't know"));

  a->m_installationFile = "a.zip";
  script.press(QMessageBox::Cancel);
  r.actions->reinstallMod(r.at(0));
  CHECK(!script.texts.isEmpty() && script.texts.last().contains("no longer"));
  CHECK(calls.isEmpty());

  kit::write(g_root + "/downloads/a.zip");
  r.actions->reinstallMod(r.at(0));
  CHECK(calls == N{"install " + g_root + "/downloads/a.zip -1 1 A A"});
  calls.clear();

  // a full path that is there is used; gone, the same name in the downloads folder
  kit::write(g_root + "/elsewhere/a.zip");
  a->m_installationFile = g_root + "/elsewhere/a.zip";
  r.actions->reinstallMod(r.at(0));
  CHECK(calls == N{"install " + g_root + "/elsewhere/a.zip -1 1 A A"});
  calls.clear();
  QFile::remove(g_root + "/elsewhere/a.zip");
  r.actions->reinstallMod(r.at(0));
  CHECK(calls == N{"install " + g_root + "/downloads/a.zip -1 1 A A"});
  calls.clear();
  auto& dl = r.core.downloads;
  const auto path = g_root + "/shared/renamed.7z";
  const auto other = g_root + "/shared/other.7z";
  kit::write(path);
  kit::write(other);
  a->m_nexusId = 42;
  a->m_installationFile.clear();
  a->ids = {{42, 7}};
  dl.files = {{other, "skyrimse", 42, 8}, {path, "SkyrimSE", 42, 7, DownloadManager::STATE_INSTALLED}};
  r.actions->reinstallMod(r.at(0));
  CHECK(calls == N{"install " + path + " -1 1 A A"});
  calls.clear();
  a->m_installationFile = "old-folder/old.7z";
  r.actions->reinstallMod(r.at(0));
  CHECK(calls == N{"install " + path + " -1 1 A A"});
  calls.clear();
  // A different file on the same page now occupies the old path.
  const auto old = g_root + "/downloads/a.zip";
  a->m_installationFile = "a.zip";
  dl.files[0].path = old;
  r.actions->reinstallMod(r.at(0));
  CHECK(calls == N{"install " + path + " -1 1 A A"});
  calls.clear();
  dl.files[1].state = DownloadManager::STATE_PAUSED;
  script.press(QMessageBox::Cancel);
  r.actions->reinstallMod(r.at(0));
  CHECK(calls.isEmpty());
  a->m_installationFile = old;
  dl.files[0].fileID = 7;
  dl.files[0].gameName = "fallout4";
  script.press(QMessageBox::Cancel);
  r.actions->reinstallMod(r.at(0));
  CHECK(calls.isEmpty());
  dl.files[0].gameName = "skyrimse";
  dl.files[0].state = DownloadManager::STATE_PAUSED;
  script.press(QMessageBox::Cancel);
  r.actions->reinstallMod(r.at(0));
  CHECK(calls.isEmpty());
  dl.files[0].state = DownloadManager::STATE_READY;
  dl.files[1].state = DownloadManager::STATE_READY;
  r.actions->reinstallMod(r.at(0));
  CHECK(calls == N{"install " + old + " -1 1 A A"});
  calls.clear();
  a->m_installationFile = "old-folder/old.7z";
  dl.files[0].path = other;
  dl.files[0].fileID = 7;
  script.press(QMessageBox::Cancel);
  r.actions->reinstallMod(r.at(0));
  CHECK(calls.isEmpty());
  dl.files[0].gameName = "fallout4";
  dl.files[1].state = DownloadManager::STATE_PAUSED;
  script.press(QMessageBox::Cancel);
  r.actions->reinstallMod(r.at(0));
  CHECK(calls.isEmpty());
  dl.files[1].state = DownloadManager::STATE_READY;
  a->ids.clear();
  a->m_installationFile = "old-folder/RENAMED.7z";
  r.actions->reinstallMod(r.at(0));
  CHECK(calls == N{"install " + path + " -1 1 A A"});
  calls.clear();
  a->m_installationFile.clear();
  script.press(QMessageBox::Open);
  FileDialogMemory::next.clear();
  r.actions->reinstallMod(r.at(0));
  CHECK(calls.isEmpty());
  script.press(QMessageBox::Open);
  FileDialogMemory::next = {other};
  r.actions->reinstallMod(r.at(0));
  CHECK(calls == N{"install " + other + " -1 1 A A"});
  CHECK(script.done());
}

bool hidden(const QString& path)
{
  const DWORD a =
      ::GetFileAttributesW(QDir::toNativeSeparators(path).toStdWString().c_str());
  return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_HIDDEN);
}

QStringList everything(const QString& folder)
{
  return QDir(folder).entryList(
      QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System,
      QDir::Name);
}

void testCopyFolder()
{
  using Result = ModListViewActions::CopyResult;
  const QString root   = kit::scratch("modlistactions-copy");
  const QString source = root + "/source";
  kit::write(source + "/a.txt", "a");
  kit::write(source + "/textures/deep/b.dds", "b");
  kit::write(source + "/.secret", "s");
  QDir().mkpath(source + "/empty");
  ::SetFileAttributesW(
      QDir::toNativeSeparators(source + "/.secret").toStdWString().c_str(),
      FILE_ATTRIBUTE_HIDDEN);
  // a link to a folder could make the copy endless: left out
  QProcess mklink;
  mklink.start("cmd.exe", {"/c", "mklink", "/J",
                           QDir::toNativeSeparators(source + "/loop"),
                           QDir::toNativeSeparators(source)});
  CHECK(mklink.waitForFinished(30000) && mklink.exitCode() == 0);

  QString error;
  QDir().mkpath(root + "/mods");
  const QString target = root + "/mods/copy";
  CHECK(ModListViewActions::copyFolder(nullptr, source, target, "Copying", &error) ==
        Result::Copied);
  CHECK(error.isEmpty());
  CHECK(everything(target) == N{".secret", "a.txt", "empty", "textures"});
  CHECK(kit::read(target + "/textures/deep/b.dds") == "b");
  CHECK(hidden(target + "/.secret"));
  CHECK(!hidden(target));
  CHECK(everything(root + "/mods") == N{"copy"});
  CHECK(kit::logHas("not copying the link"));

  // into a folder that is there: its files stay, folders are merged
  const QString existing = root + "/mods/existing";
  kit::write(existing + "/a.txt", "mine");
  kit::write(existing + "/textures/own.dds", "own");
  CHECK(ModListViewActions::copyFolder(nullptr, source, existing, "Copying") ==
        Result::Copied);
  CHECK(kit::read(existing + "/a.txt") == "mine");
  CHECK(kit::read(existing + "/textures/own.dds") == "own");
  CHECK(kit::read(existing + "/textures/deep/b.dds") == "b");
  CHECK(QDir(existing + "/empty").exists());
  CHECK(everything(root + "/mods") == N{"copy", "existing"});

  // a file where a folder has to go: what had moved in goes back out
  const QString blocked = root + "/mods/blocked";
  kit::write(blocked + "/textures", "a file");
  CHECK(ModListViewActions::copyFolder(nullptr, source, blocked, "Copying", &error) ==
        Result::Failed);
  CHECK(error.contains("could not be created"));
  CHECK(kit::read(blocked + "/textures") == "a file");
  CHECK(everything(blocked) == N{"textures"});
  CHECK(everything(root + "/mods") == N{"blocked", "copy", "existing"});

  // a file in use: nothing is left behind
  {
    const std::wstring held =
        QDir::toNativeSeparators(source + "/a.txt").toStdWString();
    const HANDLE h = ::CreateFileW(held.c_str(), GENERIC_READ, 0, nullptr,
                                   OPEN_EXISTING, 0, nullptr);
    CHECK(h != INVALID_HANDLE_VALUE);
    error.clear();
    CHECK(ModListViewActions::copyFolder(nullptr, source, root + "/mods/locked",
                                         "Copying", &error) == Result::Failed);
    CHECK(error.contains("could not be copied"));
    CHECK(everything(root + "/mods") == N{"blocked", "copy", "existing"});
    ::CloseHandle(h);
  }

  // no folder to copy into
  kit::write(root + "/file", "f");
  error.clear();
  CHECK(ModListViewActions::copyFolder(nullptr, source, root + "/file/copy", "Copying",
                                       &error) == Result::Failed);
  CHECK(error.contains("could not be created"));

  // paths longer than Windows' old limit
  QString deep = source;
  while (deep.size() < 300) {
    deep += "/" + QString(40, 'd');
  }
  kit::write(deep + "/long.txt", "long");
  CHECK(kit::read(deep + "/long.txt") == "long");
  CHECK(ModListViewActions::copyFolder(nullptr, source, root + "/mods/long",
                                       "Copying") == Result::Copied);
  CHECK(kit::read(root + "/mods/long" + deep.mid(source.size()) + "/long.txt") ==
        "long");

  // Cancel (pressed as soon as the progress window has its title)
  struct Canceller : QObject
  {
    bool eventFilter(QObject* o, QEvent* e) override
    {
      if (e->type() == QEvent::WindowTitleChange) {
        if (auto* progress = qobject_cast<QProgressDialog*>(o)) {
          progress->cancel();
        }
      }
      return false;
    }
  } canceller;
  qApp->installEventFilter(&canceller);
  CHECK(ModListViewActions::copyFolder(nullptr, source, root + "/mods/cancelled",
                                       "Copying") == Result::Cancelled);
  qApp->removeEventFilter(&canceller);
  CHECK(!QFileInfo::exists(root + "/mods/cancelled"));
  CHECK(everything(root + "/mods") ==
        N{"blocked", "copy", "existing", "long"});

  QDir(source + "/loop").rmdir(".");
  QDir().rmdir(source + "/loop");
}

// the rights of a folder, as an SDDL list
void setRights(const QString& path, const wchar_t* sddl)
{
  PSECURITY_DESCRIPTOR sd = nullptr;
  CHECK(::ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl, SDDL_REVISION_1,
                                                              &sd, nullptr));
  CHECK(::SetFileSecurityW(QDir::toNativeSeparators(path).toStdWString().c_str(),
                           DACL_SECURITY_INFORMATION, sd));
  ::LocalFree(sd);
}

// shows the copy's progress window as soon as it has its title, and runs a step before or
// after each file is copied
class DuringCopy : public QObject
{
public:
  using Step = std::function<void(const QString& name, QProgressDialog*)>;

  DuringCopy(Step before, Step after)
  {
    qApp->installEventFilter(this);
    g_beforeCopy = [this, before](const QString& name) {
      if (before && m_dialog) {
        before(name, m_dialog);
      }
      return m_dialog && m_dialog->wasCanceled();
    };
    g_afterCopy = [this, after](const QString& name) {
      if (after && m_dialog) {
        after(name, m_dialog);
      }
    };
  }
  ~DuringCopy()
  {
    g_beforeCopy = nullptr;
    g_afterCopy  = nullptr;
  }

  bool eventFilter(QObject* o, QEvent* e) override
  {
    if (e->type() == QEvent::WindowTitleChange) {
      if (auto* progress = qobject_cast<QProgressDialog*>(o)) {
        m_dialog = progress;
        progress->show();
      }
    }
    return false;
  }

private:
  QPointer<QProgressDialog> m_dialog;
};

HANDLE holdFile(const QString& path)
{
  return ::CreateFileW(QDir::toNativeSeparators(path).toStdWString().c_str(),
                       GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
}

void testCopyFolderTrouble()
{
  using Result = ModListViewActions::CopyResult;
  const QString root = kit::scratch("modlistactions-copytrouble");
  const QString mods = root + "/mods";
  QDir().mkpath(mods);
  QString error;

  // paths past the old limit get the prefix Windows wants for them
  const std::wstring tail(300, L'x');
  CHECK(longPath(QString::fromStdWString(L"\\\\server\\share\\" + tail)) ==
        L"\\\\?\\UNC\\server\\share\\" + tail);
  CHECK(longPath(QString::fromStdWString(L"relative\\" + tail)) == L"relative\\" + tail);
  setHiddenFolder(root + "/not there", true);
  CHECK(!QFileInfo::exists(root + "/not there"));

  // a folder that can't be read would leave its files out of the copy: it fails
  {
    const QString source = root + "/unreadable";
    kit::write(source + "/a.txt", "a");
    kit::write(source + "/locked/b.txt", "b");
    setRights(source + "/locked", L"D:P(D;;0x1;;;WD)(A;OICI;FA;;;WD)");
    kit::logLines().clear();
    CHECK(ModListViewActions::copyFolder(nullptr, source, mods + "/partial", "Copying",
                                         &error) == Result::Failed);
    CHECK(error.contains("locked") && error.contains("could not be copied"));
    CHECK(everything(mods).isEmpty());
    // nor a source that isn't there at all
    CHECK(ModListViewActions::copyFolder(nullptr, root + "/gone", mods + "/nothing",
                                         "Copying") == Result::Failed);
    CHECK(everything(mods).isEmpty());
    setRights(source + "/locked", L"D:P(A;OICI;FA;;;WD)");
    CHECK(ModListViewActions::copyFolder(nullptr, source, mods + "/whole", "Copying") ==
          Result::Copied);
    CHECK(kit::read(mods + "/whole/locked/b.txt") == "b");
    QDir(mods + "/whole").removeRecursively();
  }

  const QString source = root + "/source";
  kit::write(source + "/a.txt", "a");
  kit::write(source + "/b.txt", "b");
  kit::write(source + "/c.txt", "c");

  // Cancel pressed between two files
  {
    DuringCopy during(nullptr, [&](const QString& name, QProgressDialog* d) {
      if (name == "a.txt") {
        d->cancel();
      }
    });
    error.clear();
    CHECK(ModListViewActions::copyFolder(nullptr, source, mods + "/cancelled", "Copying",
                                         &error) == Result::Cancelled);
    CHECK(error.isEmpty());
    CHECK(everything(mods).isEmpty());
  }

  // Cancel pressed while a large file is on its way
  {
    const QString large = root + "/large";
    kit::write(large + "/large.bin", QByteArray(1024, 'x'));
    bool pressed = false;
    DuringCopy during(
        [&](const QString&, QProgressDialog* d) {
          pressed = true;
          d->cancel();
        },
        nullptr);
    error.clear();
    CHECK(ModListViewActions::copyFolder(nullptr, large, mods + "/large", "Copying",
                                         &error) == Result::Cancelled);
    CHECK(pressed && error.isEmpty());
    CHECK(everything(mods).isEmpty());
  }

  // folders can't be made in the copy
  {
    const QString deep = root + "/withfolder";
    kit::write(deep + "/sub/d.txt", "d");
    const QString closed = root + "/closed";
    QDir().mkpath(closed);
    setRights(closed, L"D:P(D;CIIO;0x4;;;WD)(A;OICI;FA;;;WD)");
    error.clear();
    CHECK(ModListViewActions::copyFolder(nullptr, deep, closed + "/mod", "Copying",
                                         &error) == Result::Failed);
    CHECK(error.contains("could not be created") && error.contains("sub"));
    CHECK(everything(closed).isEmpty());
    setRights(closed, L"D:P(A;OICI;FA;;;WD)");
  }

  // a program holds a copied file: the copy can't take its name, nor be removed
  {
    HANDLE held         = INVALID_HANDLE_VALUE;
    const QString temp = mods + "/.named.copying1";
    {
      DuringCopy during(nullptr, [&](const QString& name, QProgressDialog*) {
        if (name == "c.txt") {
          held = holdFile(temp + "/a.txt");
        }
      });
      error.clear();
      kit::logLines().clear();
      CHECK(ModListViewActions::copyFolder(nullptr, source, mods + "/named", "Copying",
                                           &error) == Result::Failed);
    }
    CHECK(held != INVALID_HANDLE_VALUE);
    CHECK(error.contains("could not be named"));
    CHECK(kit::logHas("could not remove the unfinished copy"));
    CHECK(!QFileInfo::exists(mods + "/named"));
    ::CloseHandle(held);
    CHECK(QDir(temp).removeRecursively());
  }

  // a file can't be moved into a folder that is there: what had moved in goes out
  // again, and the folder is as it was
  {
    const QString target = mods + "/merged";
    const QString temp   = mods + "/.merged.copying1";
    kit::write(target + "/own.txt", "own");
    HANDLE held = INVALID_HANDLE_VALUE;
    {
      DuringCopy during(nullptr, [&](const QString& name, QProgressDialog*) {
        if (name == "c.txt") {
          held = holdFile(temp + "/b.txt");
          // and nothing can be put back into the copy: what moved is deleted
          setRights(temp, L"D:P(D;;0x2;;;WD)(A;OICI;FA;;;WD)");
        }
      });
      error.clear();
      CHECK(ModListViewActions::copyFolder(nullptr, source, target, "Copying", &error) ==
            Result::Failed);
    }
    CHECK(held != INVALID_HANDLE_VALUE);
    CHECK(error.contains("could not be moved into"));
    CHECK(everything(target) == N{"own.txt"});
    CHECK(kit::read(target + "/own.txt") == "own");
    CHECK(kit::read(source + "/a.txt") == "a");
    ::CloseHandle(held);
    setRights(temp, L"D:P(A;OICI;FA;;;WD)");
    QDir(temp).removeRecursively();
  }
}

void testBackup()
{
  Rig r;
  auto a = r.add("A");
  kit::write(a->m_path + "/f.txt", "f");
  r.actions->createBackup(r.at(0));
  CHECK(kit::read(g_root + "/mods/A_backup/f.txt") == "f");
  CHECK(calls == N{"refresh", "updateModCount"});
  calls.clear();
  r.actions->createBackup(r.at(0));
  CHECK(kit::read(g_root + "/mods/A_backup1/f.txt") == "f");
  calls.clear();

  const std::wstring held =
      QDir::toNativeSeparators(a->m_path + "/f.txt").toStdWString();
  const HANDLE h = ::CreateFileW(held.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING,
                                 0, nullptr);
  Script script;
  script.press(QMessageBox::Ok);
  r.actions->createBackup(r.at(0));
  ::CloseHandle(h);
  CHECK(script.done());
  CHECK(!script.texts.isEmpty() &&
        script.texts.last().startsWith("Failed to create backup."));
  CHECK(calls.isEmpty());
  CHECK(!QFileInfo::exists(g_root + "/mods/A_backup2"));
}

void testRestoreBackup()
{
  const auto mods = [] { return everything(g_root + "/mods"); };

  // no mod of that name: the backup takes it
  {
    Rig r;
    auto backup = r.add("A_backup2");
    kit::write(backup->m_path + "/f.txt", "backup");
    Script script;
    r.actions->restoreBackup(r.at(0));
    CHECK(script.done());
    CHECK(mods() == N{"A"});
    CHECK(kit::read(g_root + "/mods/A/f.txt") == "backup");
    CHECK(calls == N{"refresh", "updateModCount"});
  }
  // a mod that isn't a backup: nothing
  {
    Rig r;
    r.add("A");
    r.actions->restoreBackup(r.at(0));
    CHECK(calls.isEmpty());
  }
  // over the mod: asked first, the old one removed once the backup is in place; a
  // name taken by an earlier set-aside folder is skipped
  {
    Rig r;
    auto mod    = r.add("A");
    auto backup = r.add("A_backup");
    kit::write(mod->m_path + "/f.txt", "current");
    kit::write(backup->m_path + "/f.txt", "backup");
    kit::write(g_root + "/mods/A_replaced/x", "x");
    Script script;
    script.press(QMessageBox::No);
    r.actions->restoreBackup(r.at(1));
    CHECK(kit::read(g_root + "/mods/A/f.txt") == "current");
    CHECK(calls.isEmpty());
    script.press(QMessageBox::Yes);
    r.actions->restoreBackup(r.at(1));
    CHECK(script.done());
    CHECK(kit::read(g_root + "/mods/A/f.txt") == "backup");
    CHECK(mods() == N{"A", "A_replaced"});
    CHECK(calls == N{"remove A_replaced1", "refresh", "updateModCount"});
  }
  // the old one can't be removed: it stays, and the user is told where
  {
    Rig r;
    r.add("A");
    r.add("A_backup");
    MOShared::g_removeFails = true;
    Script script;
    script.press(QMessageBox::Yes);
    script.press(QMessageBox::Ok);
    r.actions->restoreBackup(r.at(1));
    CHECK(script.done());
    CHECK(!script.texts.isEmpty() && script.texts.last().contains("A_replaced"));
    CHECK(mods() == N{"A", "A_replaced"});
  }
  // a file of the mod in use: nothing changes
  {
    Rig r;
    auto mod    = r.add("A");
    auto backup = r.add("A_backup");
    kit::write(mod->m_path + "/f.txt", "current");
    kit::write(backup->m_path + "/f.txt", "backup");
    const std::wstring held =
        QDir::toNativeSeparators(mod->m_path + "/f.txt").toStdWString();
    const HANDLE h = ::CreateFileW(held.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                                   OPEN_EXISTING, 0, nullptr);
    Script script;
    script.press(QMessageBox::Yes);
    script.press(QMessageBox::Ok);
    r.actions->restoreBackup(r.at(1));
    ::CloseHandle(h);
    CHECK(script.done());
    CHECK(!script.texts.isEmpty() &&
          script.texts.last().contains("Nothing was changed"));
    CHECK(mods() == N{"A", "A_backup"});
    CHECK(calls.isEmpty());
  }
  // a file of the backup in use: the mod goes back
  {
    Rig r;
    auto mod    = r.add("A");
    auto backup = r.add("A_backup");
    kit::write(mod->m_path + "/f.txt", "current");
    kit::write(backup->m_path + "/f.txt", "backup");
    const std::wstring held =
        QDir::toNativeSeparators(backup->m_path + "/f.txt").toStdWString();
    const HANDLE h = ::CreateFileW(held.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                                   OPEN_EXISTING, 0, nullptr);
    Script script;
    script.press(QMessageBox::Yes);
    script.press(QMessageBox::Ok);
    r.actions->restoreBackup(r.at(1));
    ::CloseHandle(h);
    CHECK(script.done());
    CHECK(!script.texts.isEmpty() && script.texts.last().contains("left as it was"));
    CHECK(mods() == N{"A", "A_backup"});
    CHECK(kit::read(g_root + "/mods/A/f.txt") == "current");
    CHECK(calls == N{"refresh", "updateModCount"});
  }
}

void testHiddenFiles()
{
  Rig r;
  auto a = r.add("A", {ModInfo::FLAG_HIDDEN_FILES});
  r.add("B");
  r.add("C", {ModInfo::FLAG_HIDDEN_FILES});
  r.core.structure.add("A", 4);
  QList<int> modified;
  QObject::connect(r.actions.get(), &ModListViewActions::originModified,
                   [&](int id) { modified << id; });
  Script script;

  r.actions->restoreHiddenFiles({});
  CHECK(calls.isEmpty());

  script.press(QMessageBox::Cancel);
  r.actions->restoreHiddenFiles(r.rows({0}));
  CHECK(calls.isEmpty());
  script.press(QMessageBox::Ok);
  r.actions->restoreHiddenFiles(r.rows({0}));
  CHECK(calls == N{"restore A", "modFilesRenamed 0"});
  CHECK(modified == QList<int>{4});
  calls.clear();
  modified.clear();
  // a disabled mod has no origin
  script.press(QMessageBox::Ok);
  r.actions->restoreHiddenFiles(r.rows({2}));
  CHECK(calls == N{"restore C", "modFilesRenamed 2"});
  CHECK(modified.isEmpty());
  calls.clear();

  // several: only those with hidden files, named in the question
  script.press(QMessageBox::No);
  r.actions->restoreHiddenFiles(r.rows({0, 1, 2}));
  CHECK(calls.isEmpty());
  CHECK(!script.texts.isEmpty() && script.texts.last().contains("<li>A</li><li>C</li>"));
  script.press(QMessageBox::Yes);
  r.actions->restoreHiddenFiles(r.rows({0, 1, 2}));
  CHECK(calls == N{"restore A", "restore C", "modFilesRenamed 0,2"});
  CHECK(modified == QList<int>{4});
  calls.clear();
  // cancelled in the middle: no further mod, and what was done is read again
  g_restore = FileRenamer::RESULT_CANCEL;
  script.press(QMessageBox::Yes);
  r.actions->restoreHiddenFiles(r.rows({0, 2}));
  CHECK(calls == N{"restore A", "modFilesRenamed 0"});
  CHECK(kit::logHas("operation cancelled"));
  CHECK(script.done());

  QModelIndexList many;
  Rig long_;
  for (int i = 0; i < 22; ++i) {
    long_.add("m" + QString::number(i), {ModInfo::FLAG_HIDDEN_FILES});
    many << long_.at(i);
  }
  script.press(QMessageBox::No);
  long_.actions->restoreHiddenFiles(many);
  CHECK(script.done());
  CHECK(!script.texts.isEmpty() &&
        script.texts.last().contains("<li>m19</li><li>...</li>"));
}

// Qt keeps the color window's custom colors in the user's registry: while this lives,
// HKEY_CURRENT_USER of this process is an empty hive of its own
class PrivateRegistry
{
public:
  explicit PrivateRegistry(const QString& file)
  {
    const std::wstring path = QDir::toNativeSeparators(file).toStdWString();
    if (::RegLoadAppKeyW(path.c_str(), &m_hive, KEY_ALL_ACCESS, 0, 0) ==
        ERROR_SUCCESS) {
      m_active = ::RegOverridePredefKey(HKEY_CURRENT_USER, m_hive) == ERROR_SUCCESS;
    }
  }
  ~PrivateRegistry()
  {
    if (m_active) {
      ::RegOverridePredefKey(HKEY_CURRENT_USER, nullptr);
    }
    if (m_hive != nullptr) {
      ::RegCloseKey(m_hive);
    }
  }
  bool active() const { return m_active; }

private:
  HKEY m_hive   = nullptr;
  bool m_active = false;
};

void testColors()
{
  Rig r;
  auto a       = r.add("A");
  auto b       = r.add("B");
  auto& colors = r.core.m_settings.m_colors;
  Script script;

  script.color(QColor(5, 6, 7), false);
  r.actions->setColor(r.rows({0, 1}), r.at(0));
  CHECK(!a->color().isValid());
  CHECK(calls.isEmpty());

  script.color(QColor(5, 6, 7));
  r.actions->setColor(r.rows({0, 1}), r.at(0));
  CHECK(a->color() == QColor(5, 6, 7));
  CHECK(b->color() == QColor(5, 6, 7));
  CHECK(*colors.previous == QColor(5, 6, 7));
  CHECK(calls == N{"invalidateMarks"});

  // it opens on the mod's color, or the last one used
  const auto startsAt = [&](const QColor& expected) {
    script.steps.push_back([expected](QWidget* w) {
      auto* dialog = qobject_cast<QColorDialog*>(w);
      CHECK(dialog && dialog->currentColor() == expected);
      static_cast<QDialog*>(w)->reject();
    });
  };
  startsAt(QColor(5, 6, 7));
  r.actions->setColor(r.rows({0}), r.at(0));
  a->setColor(QColor());
  colors.previous = QColor(8, 9, 10);
  startsAt(QColor(8, 9, 10));
  r.actions->setColor(r.rows({0}), r.at(0));
  CHECK(script.done());

  // accepted with no color: nothing changes
  calls.clear();
  {
    colorseam::NoColor none;
    script.color(QColor(1, 2, 3));
    r.actions->setColor(r.rows({0, 1}), r.at(0));
  }
  CHECK(!a->color().isValid() && b->color() == QColor(5, 6, 7));
  CHECK(*colors.previous == QColor(8, 9, 10));
  CHECK(calls.isEmpty());

  calls.clear();
  r.actions->resetColor(r.rows({0, 1}));
  CHECK(!b->color().isValid());
  CHECK(!colors.previous.has_value());
  CHECK(calls == N{"invalidateMarks"});

  // on Dark, the empty custom slots are dark while the window is open; one the user
  // fills there stays
  for (int i = 0; i < QColorDialog::customCount(); ++i) {
    QColorDialog::setCustomColor(i, Qt::white);
  }
  QColorDialog::setCustomColor(1, Qt::red);
  qApp->setProperty("revampedDark", true);
  script.steps.push_back([](QWidget* w) {
    CHECK(QColorDialog::customColor(0) == QColor(0x2B, 0x2B, 0x2B));
    CHECK(QColorDialog::customColor(1) == QColor(Qt::red));
    QColorDialog::setCustomColor(2, Qt::blue);
    static_cast<QDialog*>(w)->reject();
  });
  r.actions->setColor(r.rows({0}), r.at(0));
  qApp->setProperty("revampedDark", false);
  CHECK(script.done());
  CHECK(QColorDialog::customColor(0) == QColor(Qt::white));
  CHECK(QColorDialog::customColor(1) == QColor(Qt::red));
  CHECK(QColorDialog::customColor(2) == QColor(Qt::blue));
}

void testOverwriteActions()
{
  const auto setUp = [](Rig& r) {
    auto over = r.add("Overwrite", {ModInfo::FLAG_OVERWRITE});
    kit::write(over->m_path + "/a.txt", "a");
    kit::write(over->m_path + "/meshes/b.nif", "b");
    return over;
  };

  // a new mod from it
  {
    Rig r;
    auto over = setUp(r);
    Script script;
    script.input("x", false);
    r.actions->createModFromOverwrite();
    CHECK(calls.isEmpty());
    script.input("??");
    script.input("Made");
    r.actions->createModFromOverwrite();
    CHECK(script.done());
    CHECK(calls.value(0) == "createMod Made 0");
    CHECK(calls.value(1) == "move");
    CHECK(calls.value(2).startsWith("message Files from Overwrite were moved"));
    CHECK(calls.mid(3) == N{"finishCreatedMod 1", "refresh"});
    CHECK(kit::read(g_root + "/mods/Made/meshes/b.nif") == "b");
    CHECK(QDir(over->m_path).isEmpty());
  }
  for (const auto& [name, reason] : {std::pair<QString, QString>{"nul.txt", "Windows"},
                                     {"data", "reserved name"},
                                     {"Overwrite", "already exists"}}) {
    Rig r;
    setUp(r);
    Script script;
    script.input(name);
    script.press(QMessageBox::Ok);
    r.actions->createModFromOverwrite();
    CHECK(script.done());
    CHECK(!script.texts.isEmpty() && script.texts.last().contains(reason));
    CHECK(calls.isEmpty());
  }
  {
    Rig r;
    setUp(r);
    r.core.newModsIn.clear();
    Script script;
    script.input("Made");
    r.actions->createModFromOverwrite();
    CHECK(calls == N{"createMod Made 0"});
  }
  // the move doesn't happen: no empty mod stays, and Cancel isn't an error
  {
    Rig r;
    auto over = setUp(r);
    g_move    = Move::Cancelled;
    Script script;
    script.input("Made");
    r.actions->createModFromOverwrite();
    CHECK(script.done());
    CHECK(!QFileInfo::exists(g_root + "/mods/Made"));
    CHECK(kit::read(over->m_path + "/a.txt") == "a");
    CHECK(calls == N{"createMod Made 0", "move", "refresh"});
  }
  // a mod that was set aside for it comes back
  {
    Rig r;
    setUp(r);
    g_move          = Move::FailsAtOnce;
    r.core.replaced = true;
    Script script;
    script.input("Made");
    script.press(QMessageBox::Ok);
    r.actions->createModFromOverwrite();
    CHECK(script.done());
    CHECK(!script.texts.isEmpty() &&
          script.texts.last().contains("could not be moved from Overwrite"));
    CHECK(calls == N{"createMod Made 0", "move", "finishCreatedMod 0", "refresh"});
  }
  // a folder that was there before stays
  {
    Rig r;
    setUp(r);
    g_move       = Move::Cancelled;
    r.core.isNew = false;
    Script script;
    script.input("Made");
    r.actions->createModFromOverwrite();
    CHECK(QFileInfo::exists(g_root + "/mods/Made/meta.ini"));
  }
  // stopped half way: what moved stays in the new mod
  {
    Rig r;
    auto over = setUp(r);
    g_move    = Move::FailsHalfway;
    Script script;
    script.input("Made");
    script.press(QMessageBox::Ok);
    r.actions->createModFromOverwrite();
    CHECK(script.done());
    CHECK(kit::read(g_root + "/mods/Made/a.txt") == "a");
    CHECK(kit::read(over->m_path + "/meshes/b.nif") == "b");
    CHECK(calls == N{"createMod Made 0", "move", "refresh"});
  }
  {
    Rig r;
    setUp(r);
    g_move          = Move::FailsHalfway;
    r.core.replaced = true;
    Script script;
    script.input("Made");
    script.press(QMessageBox::Ok);
    script.press(QMessageBox::Ok);
    r.actions->createModFromOverwrite();
    CHECK(script.done());
    CHECK(!script.texts.isEmpty() &&
          script.texts.last().contains("Only some files were moved"));
    CHECK(calls == N{"createMod Made 0", "move", "finishCreatedMod 1", "refresh"});
  }

  // into a mod that is there: backups, separators and the game's content aren't offered
  {
    Rig r;
    auto target = r.add("Target");
    r.add("Target_backup", {ModInfo::FLAG_BACKUP});
    r.separator("S");
    r.add("DLC", {ModInfo::FLAG_FOREIGN});
    setUp(r);
    r.core.profile.byPriority[100] = UINT_MAX;
    r.actions->moveOverwriteContentToExistingMod();  // cancelled
    CHECK(ListDialog::offered == N{"Target"});
    ListDialog::accept = true;
    r.actions->moveOverwriteContentToExistingMod();  // nothing chosen
    ListDialog::answer = "gone";
    r.actions->moveOverwriteContentToExistingMod();
    CHECK(calls.isEmpty());
    CHECK(kit::logHas("Mod gone has not been found"));
    ListDialog::answer = "Target";
    r.actions->moveOverwriteContentToExistingMod();
    CHECK(kit::read(target->m_path + "/a.txt") == "a");
    CHECK(calls.value(0) == "move");
    CHECK(calls.value(2) == "refresh");
  }

  // clearing it
  {
    Rig r;
    auto over = setUp(r);
    int cleared = 0;
    QObject::connect(r.actions.get(), &ModListViewActions::overwriteCleared,
                     [&] { ++cleared; });
    Script script;
    script.press(QMessageBox::Cancel);
    r.actions->clearOverwrite();
    CHECK(calls.isEmpty());

    MOShared::g_removeFails = true;
    script.press(QMessageBox::Yes);
    script.press(QMessageBox::Ok);
    r.actions->clearOverwrite();
    CHECK(script.done());
    CHECK(cleared == 0);
    CHECK(r.called("refresh").size() == 1);
    CHECK(!script.texts.isEmpty() && script.texts.last().contains("couldn't be removed"));

    // the user stopped it: no error
    MOShared::g_removeAborted = true;
    script.press(QMessageBox::Yes);
    r.actions->clearOverwrite();
    CHECK(script.done());
    CHECK(cleared == 0);

    MOShared::g_removeFails = false;
    calls.clear();
    script.press(QMessageBox::Yes);
    r.actions->clearOverwrite();
    CHECK(script.done());
    CHECK(cleared == 1);
    CHECK(calls == N{"remove a.txt", "remove meshes", "refresh"});
    CHECK(QDir(over->m_path).exists());
    CHECK(QDir(over->m_path).isEmpty());
  }
  {
    Rig r;
    r.actions->clearOverwrite();
    CHECK(calls.isEmpty());
  }
}

void testExport()
{
  Rig r;
  auto a                = r.add("Alpha");
  a->m_comments         = "one, two";
  a->m_nexusId          = 7;
  a->m_version          = MOBase::VersionInfo("1.2");
  a->m_installationFile = "alpha.zip";
  a->setCategory(10, true);
  r.add("Beta");
  r.add("Beta_backup", {ModInfo::FLAG_BACKUP});
  r.add("Gamma");
  r.add("Overwrite", {ModInfo::FLAG_OVERWRITE});
  r.core.profile.enabled = {0, 3};
  r.view->hidden         = {0};

  const auto run = [&](const QString& rows, bool all) {
    SaveTextAsDialog::text.clear();
    Script script;
    script.steps.push_back([rows, all](QWidget* w) {
      CHECK(w->objectName() == "ExportModListDialog");
      auto* radio = w->findChild<QRadioButton*>(rows);
      CHECK(radio != nullptr);
      if (radio) {
        radio->setChecked(true);
      }
      for (auto* box : w->findChildren<QCheckBox*>()) {
        box->setChecked(all);
      }
      static_cast<QDialog*>(w)->accept();
    });
    r.actions->exportModListCSV();
    CHECK(script.done());
    return SaveTextAsDialog::text.split(QRegularExpression("\r?\n"),
                                        Qt::SkipEmptyParts);
  };

  {
    Script script;
    script.steps.push_back([](QWidget* w) { static_cast<QDialog*>(w)->reject(); });
    r.actions->exportModListCSV();
    CHECK(SaveTextAsDialog::text.isEmpty());
  }
  QStringList lines = run("exportAllRows", true);
  CHECK(lines.size() == 4);
  CHECK(lines.value(0) ==
        "#Mod_Priority,#Mod_Status,#Mod_Name,#Note,#Primary_Category,#Nexus_ID,"
        "#Mod_Nexus_URL,#Mod_Version,#Install_Date,#Download_File_Name");
  const QString first = lines.value(1);
  for (const char* part :
       {"\"0000\"", "\"+\"", "\"Alpha\"", "\"one two\"", "\"name10\"", ",7,",
        "\"https://nexus.invalid/skyrimse/7\"", "\"2026/01/02 03:04:05\"",
        "\"alpha.zip\""}) {
    CHECK(first.contains(part));
  }
  CHECK(lines.value(2).contains("\"Beta\"") && lines.value(2).contains("\"-\""));
  CHECK(!lines.value(2).contains("nexus.invalid"));
  CHECK(lines.value(3).contains("\"Gamma\""));

  lines = run("exportActiveRows", true);
  CHECK(lines.size() == 3 && !lines.join("").contains("Beta"));
  lines = run("exportVisibleRows", true);
  CHECK(lines.size() == 3 && !lines.join("").contains("Alpha"));

  // a failure on the way is shown
  SaveTextAsDialog::throws = true;
  Script script;
  script.steps.push_back([](QWidget* w) { static_cast<QDialog*>(w)->accept(); });
  script.press(QMessageBox::Ok);
  r.actions->exportModListCSV();
  CHECK(script.done());
  CHECK(!script.texts.isEmpty() && script.texts.last() == "export failed: save broke");
}

void testModInformation()
{
  Rig r;
  auto a = r.add("A");
  r.add("data");
  auto dlc  = r.add("DLC", {ModInfo::FLAG_FOREIGN});
  auto over = r.add("Overwrite", {ModInfo::FLAG_OVERWRITE});
  r.core.structure.add("A", 1);
  r.core.structure.add("data", 0);
  r.core.profile.enabled = {0, 1, 2};
  QList<int> modified;
  QObject::connect(r.actions.get(), &ModListViewActions::originModified,
                   [&](int id) { modified << id; });

  r.actions->displayModInformation("nobody");
  CHECK(calls.isEmpty());
  CHECK(kit::logHas("failed to resolve mod name"));

  // another mod's window is open
  r.core.list.aboutToChange = false;
  r.actions->displayModInformation("A");
  CHECK(calls == N{"aboutToChange A"});
  calls.clear();
  r.core.list.aboutToChange = true;

  ModInfoDialog::script = [](ModInfoDialog& dialog) {
    emit dialog.originModified(3);
    emit dialog.modChanged(1);
  };
  r.actions->displayModInformation("A", ModInfoTabIDs::Notes);
  CHECK(calls == N{"aboutToChange A", "A saveMeta",
                   "tab " + QString::number(static_cast<int>(ModInfoTabIDs::Notes)),
                   "dialog A", "scrollTo 1", "A saveMeta", "changed A", "origin A off",
                   "addModToStructure A 0", "cleanStructure", "sortOrigins",
                   "refreshLists"});
  CHECK(modified == QList<int>{3});
  CHECK(r.view->selection->isRowSelected(1));
  ModInfoDialog::script = nullptr;

  // a mod called "data" must not touch the game's own files; the game's content and
  // disabled mods aren't read again
  for (unsigned int i : {1u, 2u}) {
    calls.clear();
    r.actions->displayModInformation(i);
    CHECK(r.called("origin").isEmpty());
    CHECK(r.called("addModToStructure").isEmpty());
  }
  calls.clear();
  r.core.profile.enabled.clear();
  r.actions->displayModInformation(0u);
  CHECK(r.called("origin").isEmpty());
  CHECK(r.called("tab").isEmpty());
  r.core.profile.enabled = {0};
  r.core.structure.origins.clear();
  calls.clear();
  r.actions->displayModInformation(0u);
  CHECK(r.called("refreshLists").isEmpty());

  // Overwrite's window stays open beside the main one, once
  calls.clear();
  r.actions->displayModInformation("Overwrite");
  CHECK(calls == N{"overwrite window"});
  r.actions->displayModInformation("Overwrite");
  CHECK(calls == N{"overwrite window"});
  auto* window = r.window.findChild<QDialog*>("__overwriteDialog");
  CHECK(window != nullptr && window->isVisible());
  if (window) {
    // its two commands
    auto* o = static_cast<OverwriteInfoDialog*>(window);
    {
      Script script;
      script.input("x", false);
      emit o->createModRequested();
      CHECK(script.done());
    }
    emit o->moveToModRequested();
    CHECK(ListDialog::offered == N{"A", "data"});
    calls.clear();
    window->accept();
    CHECK(calls == N{"aboutToChange Overwrite", "changed Overwrite",
                     "refreshDirectoryStructure"});
    CHECK(r.window.findChild<QDialog*>("__overwriteDialog") == nullptr);
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    // while another mod's window is open it only closes
    calls.clear();
    r.actions->displayModInformation("Overwrite");
    r.core.list.aboutToChange = false;
    r.window.findChild<QDialog*>("__overwriteDialog")->reject();
    CHECK(r.called("changed").isEmpty());
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  }

  OverwriteInfoDialog::throws = true;
  Script script;
  script.press(QMessageBox::Ok);
  r.actions->displayModInformation("Overwrite");
  CHECK(script.done());
  CHECK(!script.texts.isEmpty() &&
        script.texts.last().contains("overwrite window broke"));
}
}  // namespace

int main(int argc, char** argv)
{
  kit::redirect(argc, argv);
  const QString hive = kit::scratch("modlistactions-registry") + "/user.hiv";
  PrivateRegistry registry(hive);
  CHECK(registry.active());
  if (!registry.active()) {
    return kit::finish("modlistactions_test");
  }
  QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
  QApplication app(argc, argv);
  app.setQuitOnLastWindowClosed(false);
  kit::captureLog("modlistactions_test");

  testInstall();
  testInsertDuringRefresh();
  testCreateMod();
  testCreateSeparator();
  testEnableAll();
  testUpdates();
  testCategories();
  testDownloadCategories();
  testRenamedDownloadCategory();
  testCategoriesOfAll();
  testSetCategories();
  testSorting();
  testRename();
  testRemove();
  testMarks();
  testVersioning();
  testLinks();
  testReinstall();
  testCopyFolder();
  testCopyFolderTrouble();
  testBackup();
  testRestoreBackup();
  testHiddenFiles();
  testColors();
  testOverwriteActions();
  testExport();
  testModInformation();

  return kit::finish("modlistactions_test");
}
