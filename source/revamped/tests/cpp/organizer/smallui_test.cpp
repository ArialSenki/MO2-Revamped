// MO2 Revamped: tests for four small organizer files (not shipped): Ctrl+C on a list
// (copyeventfilter.cpp), the folders the file pickers remember (filedialogmemory.cpp),
// the exit handshake and the usvfs version (shared/utilapp.cpp) and Tester mode's window
// trace (testeruitrace.cpp). The settings and the main window are stand-ins
// (smallui_fakes.h) and the usvfs version is answered here. Qt runs on its offscreen
// platform, whose clipboard is the process's own; the file dialogs are Qt's, driven by a
// timer, and while they run HKEY_CURRENT_USER is a private hive in the temp folder, so
// the user's registry (where Qt keeps a file dialog's history) is never written.
// Build and run: coverage.ps1 -Only organizer -OnlyTests smallui_test.
#include "testkit.h"
#include "testlog.h"

#include "copyeventfilter.h"
#include "filedialogmemory.h"
#include "fluentsettings.h"
#include "fsmodelrelease.h"
#include "shared/util.h"
#include "testerevents.h"
#include "testeruitrace.h"

#include <usvfs.h>
#include <usvfs_version.h>

#include <QApplication>
#include <QCheckBox>
#include <QFileSystemModel>
#include <QHeaderView>
#include <QLabel>
#include <QVBoxLayout>
#include <QClipboard>
#include <QComboBox>
#include <QGraphicsWidget>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMenu>
#include <QPushButton>
#include <QSortFilterProxyModel>
#include <QSplashScreen>
#include <QStandardItemModel>
#include <QStandardPaths>
#include <QTabWidget>
#include <QTest>
#include <QToolBar>
#include <QTreeView>

#include <Windows.h>

#include <stdexcept>

namespace
{
std::string g_usvfs;
}

const char* WINAPI usvfsVersionString()
{
  return g_usvfs.c_str();
}

namespace
{
// ---- shared/utilapp.cpp -------------------------------------------------------------

void usvfsVersion()
{
  g_usvfs = USVFS_VERSION_STRING;
  CHECK(MOShared::getUsvfsVersionString() == QString(USVFS_VERSION_STRING));
  g_usvfs = "0.0.1";
  CHECK(MOShared::getUsvfsVersionString() ==
        QString("dll is 0.0.1, compiled against ") + USVFS_VERSION_STRING);
  g_usvfs.clear();
  CHECK(MOShared::getUsvfsVersionString().startsWith("dll is ?, compiled against "));
}

// runs the event loop and asks to exit from inside it; what the loop returned
int exitWith(QApplication& app, ExitFlags flags, bool* answer)
{
  QTimer::singleShot(0, &app, [&, flags] {
    const bool ok = ExitModOrganizer(flags);
    if (answer != nullptr) {
      *answer = ok;
    }
    if (!ok) {
      app.exit(99);
    }
  });
  return app.exec();
}

void exiting(QApplication& app)
{
  ResetExitFlag();
  CHECK(!ModOrganizerExiting());
  CHECK(!ModOrganizerCanCloseNow());

  QWidget other;   // a window that isn't the main one

  // no main window: nothing to ask
  bool ok = false;
  CHECK(exitWith(app, Exit::Normal, &ok) == 0);
  CHECK(ok && ModOrganizerCanCloseNow() && !ModOrganizerExiting());
  ResetExitFlag();
  CHECK(!ModOrganizerCanCloseNow());

  MainWindow window;
  bool during = false, again = false;
  window.answer = [&] {
    during = ModOrganizerExiting();
    // a second request while the first is being answered
    again = ExitModOrganizer(Exit::Normal);
    return false;
  };
  CHECK(exitWith(app, Exit::Normal, &ok) == 99);
  CHECK(!ok && during && again);
  CHECK(window.asked == 1);
  CHECK(!ModOrganizerCanCloseNow() && !ModOrganizerExiting());

  // forced: not asked
  CHECK(exitWith(app, Exit::Force | Exit::Restart, &ok) == RestartExitCode);
  CHECK(ok && window.asked == 1 && ModOrganizerCanCloseNow());
  ResetExitFlag();

  window.answer = [] {
    return true;
  };
  CHECK(exitWith(app, Exit::Restart, &ok) == RestartExitCode);
  CHECK(window.asked == 2);
  ResetExitFlag();

  CHECK(RestartExecutable().isEmpty());
  SetRestartExecutable("D:/copy/ModOrganizer.exe");
  CHECK(RestartExecutable() == "D:/copy/ModOrganizer.exe");
}

// ---- copyeventfilter.cpp ------------------------------------------------------------

void copying()
{
  // never the user's clipboard: the offscreen platform keeps its own
  CHECK(QGuiApplication::platformName() == "offscreen");
  if (QGuiApplication::platformName() != "offscreen") {
    return;
  }
  QStandardItemModel model;
  for (const char* name : {"charlie", "alpha", "bravo"}) {
    auto* first = new QStandardItem(name);
    first->setData(QString(name).toUpper(), Qt::UserRole);
    model.appendRow({first, new QStandardItem(QString("second ") + name)});
  }
  QSortFilterProxyModel sorted;
  sorted.setSourceModel(&model);
  QTreeView view;
  view.setModel(&sorted);
  view.setSelectionBehavior(QAbstractItemView::SelectRows);
  view.setSelectionMode(QAbstractItemView::ExtendedSelection);
  view.resize(400, 300);
  view.show();
  QApplication::processEvents();

  auto* clipboard = QGuiApplication::clipboard();
  clipboard->setText("untouched");

  auto* filter = new CopyEventFilter(&view);
  CHECK(filter->parent() == &view);
  view.installEventFilter(filter);
  filter->copySelection();
  CHECK(clipboard->text() == "untouched");

  auto select = [&](int row) {
    view.selectionModel()->select(sorted.index(row, 0), QItemSelectionModel::Select |
                                                            QItemSelectionModel::Rows);
  };
  select(2);   // bravo
  select(0);   // charlie
  QTest::keyClick(&view, Qt::Key_C, Qt::ControlModifier);
  CHECK(clipboard->text() == "charlie\nbravo");
  // the order on screen, not the order picked
  sorted.sort(0);
  QApplication::processEvents();
  QTest::keyClick(&view, Qt::Key_C, Qt::ControlModifier);
  CHECK(clipboard->text() == "bravo\ncharlie");

  // anything else goes on to the view
  clipboard->setText("untouched");
  QKeyEvent plain(QEvent::KeyPress, Qt::Key_C, Qt::NoModifier);
  CHECK(!filter->eventFilter(&view, &plain));
  QKeyEvent shifted(QEvent::KeyPress, Qt::Key_C, Qt::ControlModifier | Qt::ShiftModifier);
  CHECK(!filter->eventFilter(&view, &shifted));
  QKeyEvent paste(QEvent::KeyPress, Qt::Key_V, Qt::ControlModifier);
  CHECK(!filter->eventFilter(&view, &paste));
  QKeyEvent release(QEvent::KeyRelease, Qt::Key_C, Qt::ControlModifier);
  CHECK(!filter->eventFilter(&view, &release));
  QKeyEvent copy(QEvent::KeyPress, Qt::Key_C, Qt::ControlModifier);
  CHECK(!filter->eventFilter(&model, &copy));
  CHECK(clipboard->text() == "untouched");
  CHECK(filter->eventFilter(&view, &copy));
  CHECK(clipboard->text() == "bravo\ncharlie");

  CopyEventFilter column(&view, 1);
  column.copySelection();
  CHECK(clipboard->text() == "second bravo\nsecond charlie");
  CopyEventFilter role(&view, 0, Qt::UserRole);
  role.copySelection();
  CHECK(clipboard->text() == "BRAVO\nCHARLIE");
  CopyEventFilter formatted(&view, [](const QModelIndex& i) {
    return "<" + i.data().toString() + ">";
  });
  formatted.copySelection();
  CHECK(clipboard->text() == "<bravo>\n<charlie>");
}

// ---- filedialogmemory.cpp -----------------------------------------------------------

// HKEY_CURRENT_USER of this process as an empty hive of its own while this lives
class PrivateRegistry
{
public:
  explicit PrivateRegistry(const QString& file)
  {
    const std::wstring path = QDir::toNativeSeparators(file).toStdWString();
    if (RegLoadAppKeyW(path.c_str(), &m_hive, KEY_ALL_ACCESS, 0, 0) == ERROR_SUCCESS) {
      m_active = RegOverridePredefKey(HKEY_CURRENT_USER, m_hive) == ERROR_SUCCESS;
    }
  }
  ~PrivateRegistry()
  {
    if (m_active) {
      RegOverridePredefKey(HKEY_CURRENT_USER, nullptr);
    }
    if (m_hive != nullptr) {
      RegCloseKey(m_hive);
    }
  }
  bool active() const { return m_active; }
  bool has(const wchar_t* subkey) const
  {
    HKEY k = nullptr;
    if (RegOpenKeyExW(m_hive, subkey, 0, KEY_READ, &k) != ERROR_SUCCESS) {
      return false;
    }
    RegCloseKey(k);
    return true;
  }

private:
  HKEY m_hive   = nullptr;
  bool m_active = false;
};

// what the next file dialog is answered with
struct Answer
{
  QString choose;   // empty: cancelled
};

// answers the file dialog that opens next; records how it was set up
struct Seen
{
  QString title, directory, filter;
  QStringList filters;
  QFileDialog::FileMode mode = QFileDialog::AnyFile;
  QSize size, minimum;
  int count = 0;
};

class Picker : public QObject
{
public:
  Seen seen;
  QStringList choose;   // empty: cancel

  Picker()
  {
    m_timer.setInterval(20);
    connect(&m_timer, &QTimer::timeout, this, [this] {
      auto* d = qobject_cast<QFileDialog*>(QApplication::activeModalWidget());
      if (d == nullptr) {
        return;
      }
      ++seen.count;
      seen.title     = d->windowTitle();
      seen.directory = QDir::cleanPath(d->directory().absolutePath());
      seen.filter    = d->selectedNameFilter();
      seen.filters   = d->nameFilters();
      seen.mode      = d->fileMode();
      seen.size      = d->size();
      seen.minimum   = d->minimumSize();
      if (choose.isEmpty()) {
        d->reject();
        return;
      }
      if (choose.size() == 1) {
        d->setDirectory(QFileInfo(choose.first()).absolutePath());
        d->selectFile(QFileInfo(choose.first()).fileName());
      } else {
        d->setDirectory(QFileInfo(choose.first()).absolutePath());
        QStringList quoted;
        for (const QString& f : choose) {
          quoted << "\"" + QFileInfo(f).fileName() + "\"";
        }
        d->findChild<QLineEdit*>("fileNameEdit")->setText(quoted.join(' '));
      }
      QMetaObject::invokeMethod(d, "accept", Qt::DirectConnection);
    });
    m_timer.start();
  }

private:
  QTimer m_timer;
};

void picking(const QString& dir)
{
  PrivateRegistry registry(dir + "/hive.dat");
  CHECK(registry.active());
  if (!registry.active()) {
    return;
  }
  const QString mods = dir + "/mods", other = dir + "/other", third = dir + "/third";
  kit::write(mods + "/one.txt");
  kit::write(mods + "/two.txt");
  kit::write(other + "/three.txt");
  QDir().mkpath(third);
  QDir::setCurrent(dir);

  // what the settings remember
  Settings settings;
  settings.paths().m_recent = {{"mods", mods}};
  FileDialogMemory::restore(settings);

  Picker picker;
  // cancelled: nothing new is remembered
  QString file = FileDialogMemory::getOpenFileName("mods", nullptr, "Pick a mod", "",
                                                   "Text (*.txt);;All (*)");
  CHECK(file.isEmpty());
  CHECK(picker.seen.count == 1);
  CHECK(picker.seen.title == "Pick a mod");
  CHECK(picker.seen.directory == QDir::cleanPath(mods));
  CHECK(picker.seen.filters == QStringList({"Text (*.txt)", "All (*)"}));

  // a folder given wins over the remembered one, unless that is preferred
  picker.choose = {other + "/three.txt"};
  file = FileDialogMemory::getOpenFileName("mods", nullptr, "c", third);
  CHECK(picker.seen.directory == QDir::cleanPath(third));
  CHECK(QFileInfo(file) == QFileInfo(other + "/three.txt"));
  FileDialogMemory::save(settings);
  CHECK(settings.paths().saved == 1);
  CHECK(QDir(settings.paths().m_recent["mods"]) == QDir(other));
  picker.choose = {};
  FileDialogMemory::getOpenFileName("mods", nullptr, "c", third, "", nullptr, {}, {}, true);
  CHECK(picker.seen.directory == QDir::cleanPath(other));
  // nothing remembered under this name: the given folder
  FileDialogMemory::getOpenFileName("new", nullptr, "c", third, "", nullptr, {}, {}, true);
  CHECK(picker.seen.directory == QDir::cleanPath(third));

  // with a size of its own, and the filter that was picked last
  QString filter = "All (*)";
  picker.choose  = {mods + "/one.txt"};
  file = FileDialogMemory::getOpenFileName("sized", nullptr, "Sized", mods,
                                           "Text (*.txt);;All (*)", &filter,
                                           QFileDialog::ReadOnly, QSize(640, 480));
  CHECK(QFileInfo(file) == QFileInfo(mods + "/one.txt"));
  CHECK(picker.seen.filter == "All (*)");
  CHECK(picker.seen.mode == QFileDialog::ExistingFile);
  CHECK(picker.seen.minimum == QSize(640, 480));
  CHECK(picker.seen.size == QSize(640, 480));
  CHECK(filter == "All (*)");
  FileDialogMemory::save(settings);
  CHECK(QDir(settings.paths().m_recent["sized"]) == QDir(mods));
  // cancelled, without a filter
  picker.choose = {};
  file = FileDialogMemory::getOpenFileName("sized", nullptr, "Sized", "", "", nullptr, {},
                                           QSize(640, 480));
  CHECK(file.isEmpty());
  CHECK(picker.seen.directory == QDir::cleanPath(mods));

  // several files
  picker.choose = {mods + "/one.txt", mods + "/two.txt"};
  QStringList files = FileDialogMemory::getOpenFileNames(
      "many", nullptr, "Many", other, "Text (*.txt)", QSize(600, 400), false);
  CHECK(files.size() == 2);
  CHECK(picker.seen.mode == QFileDialog::ExistingFiles);
  CHECK(picker.seen.size == QSize(600, 400));
  CHECK(picker.seen.directory == QDir::cleanPath(other));
  FileDialogMemory::save(settings);
  CHECK(QDir(settings.paths().m_recent["many"]) == QDir(mods));
  picker.choose = {};
  files = FileDialogMemory::getOpenFileNames("many", nullptr, "Many", third, "", QSize(),
                                             true);
  CHECK(files.isEmpty());
  CHECK(picker.seen.directory == QDir::cleanPath(mods));
  FileDialogMemory::getOpenFileNames("many", nullptr, "Many", "", "", QSize(), false);
  CHECK(picker.seen.directory == QDir::cleanPath(mods));
  FileDialogMemory::getOpenFileNames("none", nullptr, "Many", "", "", QSize(), false);
  CHECK(picker.seen.count > 0);

  // folders
  picker.choose = {};
  QString folder = FileDialogMemory::getExistingDirectory("folder", nullptr, "Folder",
                                                          other);
  CHECK(folder.isEmpty());
  CHECK(picker.seen.directory == QDir::cleanPath(other));
  picker.choose = {third};
  folder = FileDialogMemory::getExistingDirectory("folder", nullptr, "Folder", other);
  CHECK(QDir(folder) == QDir(third));
  picker.choose = {};
  FileDialogMemory::getExistingDirectory("folder");
  CHECK(picker.seen.directory == QDir::cleanPath(third));

  FileDialogMemory::restore(Settings());
  FileDialogMemory::save(settings);
  CHECK(settings.paths().m_recent.empty());

  // Qt kept the dialogs' history in the private hive
  CHECK(registry.has(L"Software\\QtProject"));
  QDir::setCurrent(QDir::tempPath());
}

// ---- testeruitrace.cpp --------------------------------------------------------------

QList<QJsonObject> trace()
{
  QList<QJsonObject> lines;
  for (const QByteArray& line :
       kit::read(TesterUiTrace::traceFile()).split('\n')) {
    if (!line.isEmpty()) {
      lines << QJsonDocument::fromJson(line).object();
    }
  }
  return lines;
}

// the lines of a kind since the last clear
QList<QJsonObject> of(const QString& kind)
{
  QList<QJsonObject> found;
  for (const auto& o : trace()) {
    if (o.value("kind") == kind) {
      found << o;
    }
  }
  return found;
}

void clearTrace()
{
  QFile::remove(TesterUiTrace::traceFile());
  TesterUiTrace::resetCountsForTest();
}

void tracePure()
{
  using namespace TesterUiTrace;
  CHECK(cleanText("&Open\tCtrl+O") == "Open");
  CHECK(cleanText("Save && &close") == "Save & close");
  CHECK(cleanText("two\r\nlines   here ") == "two lines here");
  const QString cut = cleanText(QString(200, 'a'));
  CHECK(cut.size() == MaxText && cut.endsWith(QChar(0x2026)));

  const QDateTime when = QDateTime::fromString("2026-01-02T03:04:05.678Z",
                                               Qt::ISODateWithMs);
  QJsonObject full = QJsonDocument::fromJson(
      formatLine(when, "click", "Window", "A &title", "QPushButton", "ok", "OK")).object();
  CHECK(full.value("time") == "2026-01-02T03:04:05.678Z");
  CHECK(full.value("kind") == "click" && full.value("window") == "Window");
  CHECK(full.value("title") == "A title" && full.value("class") == "QPushButton");
  CHECK(full.value("name") == "ok" && full.value("text") == "OK");
  const QByteArray bare = formatLine(when, "window", "W", "", "QWidget", "", "");
  CHECK(bare.endsWith('\n'));
  const QJsonObject o = QJsonDocument::fromJson(bare).object();
  CHECK(!o.contains("title") && !o.contains("name") && !o.contains("text"));

  resetCountsForTest();
  for (int i = 0; i < MaxPerKey; ++i) {
    CHECK(admit("same"));
  }
  CHECK(!admit("same"));
  CHECK(admit("other"));
  int more = 0;
  for (int i = 0; i < MaxTotal + 10; ++i) {
    more += admit(QByteArray::number(i)) ? 1 : 0;
  }
  CHECK(more == MaxTotal - MaxPerKey - 1);
  CHECK(!admit("new"));
  resetCountsForTest();
  CHECK(admit("new"));
}

void tracing(const QString& dir)
{
  using namespace TesterUiTrace;
  TesterEvents::setDirectory(QString());
  CHECK(traceFile().isEmpty() && previousTraceFile().isEmpty());

  install();
  install();   // once

  // a window built before Tester mode is on: its controls are found when it shows
  QMainWindow early;
  early.setObjectName("early");
  auto* earlyAction = new QAction("Early && action", &early);
  earlyAction->setObjectName("earlyAction");
  auto* earlyButton = new QPushButton("&Early button", &early);

  // on, with nowhere to write
  TesterEvents::setActive(true);
  early.show();
  earlyButton->click();

  const QString folder = dir + "/Tester";
  TesterEvents::setDirectory(folder);
  CHECK(traceFile() == folder + "/ui-trace.jsonl");
  CHECK(previousTraceFile() == folder + "/ui-trace.previous.jsonl");
  clearTrace();
  early.hide();
  early.setWindowTitle("Early window");
  early.show();
  auto lines = of("window");
  CHECK(lines.size() == 1);
  if (!lines.isEmpty()) {
    CHECK(lines[0].value("window") == "QMainWindow#early");
    CHECK(lines[0].value("title") == "Early window");
    CHECK(lines[0].value("class") == "QMainWindow");
  }
  earlyAction->trigger();
  earlyButton->click();
  lines = of("action");
  CHECK(lines.size() == 1 && lines[0].value("text") == "Early & action" &&
        lines[0].value("name") == "earlyAction" &&
        lines[0].value("window") == "QMainWindow#early");
  CHECK(of("click").size() == 1 && of("click")[0].value("text") == "Early button");

  // controls made while it is on are followed as they are polished
  clearTrace();
  QWidget window;
  window.setWindowTitle("Controls");
  auto* tool = new QPushButton(&window);
  tool->setObjectName("tool");
  tool->setToolTip("What it does");
  auto* check = new QPushButton("Pin", &window);
  check->setCheckable(true);
  auto* combo = new QComboBox(&window);
  combo->addItems({"first", "second"});
  combo->setObjectName("combo");
  auto* tabs = new QTabWidget(&window);
  tabs->setObjectName("pages");
  tabs->addTab(new QWidget, "&One");
  tabs->addTab(new QWidget, "Two");
  auto* bar = new QTabBar(&window);
  bar->setObjectName("bar");
  bar->addTab("A");
  bar->addTab("B");
  auto* loose = new QTabBar;
  loose->addTab("C");
  loose->addTab("D");
  window.show();
  CHECK(of("window").size() == 1 && of("window")[0].value("window") == "QWidget");
  tool->click();
  check->click();
  check->click();
  lines = of("click");
  CHECK(lines.size() == 3);
  if (lines.size() == 3) {
    CHECK(lines[0].value("text") == "What it does" && lines[0].value("name") == "tool");
    CHECK(lines[1].value("text") == "Pin [on]");
    CHECK(lines[2].value("text") == "Pin [off]");
  }
  emit combo->activated(1);
  CHECK(of("choice").size() == 1 && of("choice")[0].value("text") == "second");
  tabs->setCurrentIndex(1);
  bar->setCurrentIndex(1);
  lines = of("tab");
  CHECK(lines.size() == 2);
  if (lines.size() == 2) {
    // the tab bar of a tab widget goes by the widget's name
    CHECK(lines[0].value("name") == "pages" && lines[0].value("text") == "Two");
    CHECK(lines[1].value("name") == "bar" && lines[1].value("text") == "B");
  }
  // a hidden window restores its last page: not a choice
  window.hide();
  tabs->setCurrentIndex(0);
  bar->setCurrentIndex(-1);
  CHECK(of("tab").size() == 2);
  // a tab bar on its own, with no name anywhere
  loose->show();
  loose->setCurrentIndex(1);
  lines = of("tab");
  CHECK(lines.size() == 3 && !lines[2].contains("name"));
  delete loose;

  // menus: shown, their actions, and a submenu's window is the one it came from
  clearTrace();
  QMainWindow main;
  main.setObjectName("main");
  main.show();
  auto* file = new QMenu("&File", &main);
  file->setObjectName("fileMenu");
  QMenu* sub = file->addMenu("&Recent");
  QAction* open = file->addAction("&Open\tCtrl+O");
  QAction* recent = sub->addAction("one.esp");
  file->addSeparator();
  QToolBar* toolbar = main.addToolBar("bar");
  toolbar->addAction(open);
  file->popup(QPoint(10, 10));
  sub->popup(QPoint(20, 20));
  lines = of("menu");
  CHECK(lines.size() == 2);
  if (lines.size() == 2) {
    CHECK(lines[0].value("name") == "fileMenu" && lines[0].value("text") == "File");
    CHECK(lines[0].value("window") == "QMainWindow#main");
    CHECK(lines[1].value("window") == "QMainWindow#main");
  }
  open->trigger();
  recent->trigger();
  lines = of("action");
  CHECK(lines.size() == 2);
  if (lines.size() == 2) {
    CHECK(lines[0].value("text") == "File > Open");
    CHECK(lines[1].value("text") == "Recent > one.esp");
  }
  sub->hide();
  file->hide();

  // an action no widget shows goes by its parent, and one with neither by none
  clearTrace();
  auto* orphan = new QAction("Orphan", &main);
  QAction alone("Alone");
  QActionEvent added(QEvent::ActionAdded, orphan);
  QApplication::sendEvent(&main, &added);
  QActionEvent addedAlone(QEvent::ActionAdded, &alone);
  QApplication::sendEvent(&main, &addedAlone);
  // followed once
  QApplication::sendEvent(&main, &addedAlone);
  QAction separator;
  separator.setSeparator(true);
  QActionEvent addedSeparator(QEvent::ActionAdded, &separator);
  QApplication::sendEvent(&main, &addedSeparator);
  orphan->trigger();
  alone.trigger();
  separator.trigger();
  lines = of("action");
  CHECK(lines.size() == 2);
  if (lines.size() == 2) {
    CHECK(lines[0].value("window") == "QMainWindow#main");
    CHECK(lines[1].value("window") == "");
  }

  // an action a graphics item shows too: the item is no window, so its parent says
  clearTrace();
  QGraphicsWidget item;
  auto* onItem = new QAction("On item", &main);
  item.addAction(onItem);
  QActionEvent addedToItem(QEvent::ActionAdded, onItem);
  QApplication::sendEvent(&main, &addedToItem);
  onItem->trigger();
  lines = of("action");
  CHECK(lines.size() == 1 && lines[0].value("window") == "QMainWindow#main");

  // tool tips, splash screens and popups aren't windows of the walk-through
  clearTrace();
  QWidget tip(nullptr, Qt::ToolTip), popup(nullptr, Qt::Popup);
  QSplashScreen splash;
  tip.show();
  popup.show();
  splash.show();
  popup.hide();
  CHECK(trace().isEmpty());

  // only so many lines of one control
  clearTrace();
  for (int i = 0; i < MaxPerKey + 5; ++i) {
    earlyButton->click();
  }
  CHECK(of("click").size() == MaxPerKey);

  // a full file becomes the previous one
  clearTrace();
  kit::write(previousTraceFile(), "older");
  {
    QFile big(traceFile());
    CHECK(big.open(QIODevice::WriteOnly));
    CHECK(big.resize(MaxFileSize - 10));
  }
  earlyButton->click();
  CHECK(QFileInfo(previousTraceFile()).size() == MaxFileSize - 10);
  CHECK(of("click").size() == 1);

  // a file that can't be written loses the line, nothing else
  clearTrace();
  QDir().mkpath(traceFile());
  earlyButton->click();
  CHECK(QFileInfo(traceFile()).isDir());
  QDir().rmdir(traceFile());

  // off: nothing is written, whatever is followed
  clearTrace();
  TesterEvents::setActive(false);
  earlyButton->click();
  early.hide();
  early.show();
  CHECK(!QFile::exists(traceFile()));
  TesterEvents::setDirectory(QString());
}
// ---- fluentsettings.cpp: the description under a switch -----------------------------

// one check box stands for one plugin after another on the plugins page: the text
// under its switch follows its tooltip
void switchDescriptions()
{
  QWidget root;
  auto* layout = new QVBoxLayout(&root);
  auto* core   = new QCheckBox("Enabled", &root);
  core->setToolTip("This plugin is required and cannot be disabled.");
  auto* plain = new QCheckBox("Other", &root);
  layout->addWidget(core);
  layout->addWidget(plain);
  FluentSettings::switchRows(&root);

  const auto description = [](QCheckBox* box) {
    return box->parentWidget()->findChild<QLabel*>("fluentSettingDescription");
  };
  CHECK(description(core) != nullptr && description(plain) != nullptr);
  if (description(core) == nullptr || description(plain) == nullptr) {
    return;
  }
  CHECK(description(core)->text() == "This plugin is required and cannot be disabled.");
  CHECK(!description(core)->isHidden());
  CHECK(description(plain)->isHidden());

  // the next one has no tooltip: nothing stays under the switch
  core->setToolTip("");
  CHECK(description(core)->isHidden() && description(core)->text().isEmpty());
  CHECK(core->accessibleDescription().isEmpty());
  // and one that says why it can't be enabled
  core->setToolTip("<ul><li>It needs another plugin.</li></ul>");
  CHECK(!description(core)->isHidden());
  CHECK(description(core)->text() == "It needs another plugin.");
  CHECK(core->accessibleDescription() == "It needs another plugin.");
  // a row that had none gets one; a tooltip that repeats the title adds nothing
  plain->setToolTip("Later.");
  CHECK(!description(plain)->isHidden() && description(plain)->text() == "Later.");
  plain->setToolTip("Other");
  CHECK(description(plain)->isHidden());
}
// ---- fsmodelrelease.h: removing folders a file system model has shown ----------------

// Overwrite's tree: a folder with subfolders couldn't go to the Recycle Bin once the
// tree had listed them. A rename of the folder stands in for the Recycle Bin's move
// here, which Windows refuses the same way; nothing goes to the real one
void removingShownFolders(const QString& dir)
{
  const QString root = dir + "/shown/overwrite";
  const QString bin  = dir + "/shown/bin";
  for (const char* file : {"textures/effects/glow.dds", "textures/sky.dds",
                           "meshes/armor/a.nif", "log.txt"}) {
    kit::write(root + "/" + file);
  }
  QDir().mkpath(bin);

  QTreeView view;
  view.setSortingEnabled(true);
  const auto make = [&] {
    auto* m = new QFileSystemModel(&view);
    m->setReadOnly(false);
    m->setRootPath(root);
    return m;
  };
  QFileSystemModel* model = make();
  view.setModel(model);
  view.setRootIndex(model->index(root));
  view.sortByColumn(1, Qt::DescendingOrder);
  view.show();
  const auto listed = [&](const QString& folder) {
    return model->rowCount(model->index(root + "/" + folder));
  };
  CHECK(QTest::qWaitFor(
      [&] {
        view.expandAll();
        return listed("textures/effects") == 1 && listed("meshes/armor") == 1;
      },
      10000));
  view.header()->resizeSection(0, 321);

  CHECK(FsModelRelease::haveSubfolders({root + "/log.txt", root + "/textures"}));
  CHECK(!FsModelRelease::haveSubfolders(
      {root + "/textures/effects", root + "/textures/sky.dds", root + "/log.txt"}));

  // the cause: while the model watches what it listed, the folder stays
  CHECK(!QDir().rename(root + "/textures", bin + "/textures"));

  bool moved = false;
  FsModelRelease::withoutModel(
      &view, model,
      [&] {
        // the window's code may run meanwhile (the shell pumps events): it finds an
        // empty model that isn't shown, where it found null, and can't close the window
        CHECK(model != nullptr && view.model() != model);
        CHECK(model->testOption(QFileSystemModel::DontWatchForChanges));
        CHECK(!view.close() && view.isVisible());
        moved = QDir().rename(root + "/textures", bin + "/textures");
      },
      make);
  CHECK(moved);
  CHECK(QFile::exists(bin + "/textures/effects/glow.dds"));

  // a new model shows what is left, as the old one did
  CHECK(model != nullptr && view.model() == model);
  CHECK(view.rootIndex() == model->index(root));
  CHECK(QTest::qWaitFor([&] { return listed("meshes/armor") == 1; }, 10000));
  CHECK(view.isExpanded(model->index(root + "/meshes")));
  CHECK(view.isExpanded(model->index(root + "/meshes/armor")));
  CHECK(!model->index(root + "/textures").isValid());
  CHECK(view.header()->sectionSize(0) == 321);
  CHECK(view.header()->sortIndicatorSection() == 1);
  CHECK(view.header()->sortIndicatorOrder() == Qt::DescendingOrder);

  // a change that throws still gets the new model, and the window closes again
  bool thrown = false;
  try {
    FsModelRelease::withoutModel(
        &view, model,
        [] {
          throw std::runtime_error("the removal failed");
        },
        make);
  } catch (const std::runtime_error&) {
    thrown = true;
  }
  CHECK(thrown);
  CHECK(model != nullptr && view.model() == model);
  CHECK(view.rootIndex() == model->index(root));
  CHECK(QTest::qWaitFor([&] { return listed("meshes/armor") == 1; }, 10000));
  CHECK(view.isExpanded(model->index(root + "/meshes/armor")));
  CHECK(view.close() && !view.isVisible());
  delete model;
}
}  // namespace

int main(int argc, char** argv)
{
  kit::redirect(argc, argv);
  const QString dir = kit::scratch("smallui");
  qputenv("QT_QPA_PLATFORM", "offscreen");
  QStandardPaths::setTestModeEnabled(true);
  QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs);

  tracePure();
  TesterUiTrace::install();   // no application yet
  QApplication app(argc, argv);
  QApplication::setQuitOnLastWindowClosed(false);
  kit::captureLog("smallui_test");

  usvfsVersion();
  exiting(app);
  copying();
  picking(dir);
  tracing(dir);
  switchDescriptions();
  removingShownFolders(dir);

  return kit::finish("smallui_test");
}
