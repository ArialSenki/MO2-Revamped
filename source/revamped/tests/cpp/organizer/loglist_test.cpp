// MO2 Revamped: tests for the log panel (loglist.cpp) (not shipped): the model's lines, icons
// and limit, the list following new lines or keeping the reader's place, copying, the context
// menu and the log level, the logs folder, Qt's messages, the logger's setup (blacklist, Tester
// mode) and the log file. loglist.cpp is part of this source; Explorer, the console and the
// core are stand-ins. Offscreen platform: the clipboard is the process's own.
// Build and run: coverage.ps1 -Only organizer -OnlyTests loglist_test
#include "copyeventfilter.h"
#include "fluenticons.h"
#include "loglist.h"
#include "menuutils.h"
#include "shared/appconfig.h"
#include "testdialogs.h"
#include "testerevents.h"
#include "testkit.h"

#include <log.h>
#include <utility.h>

#include <QApplication>
#include <QClipboard>
#include <QHeaderView>
#include <QMenu>
#include <QPointer>
#include <QScrollBar>
#include <QTest>
#include <QTimer>

#include <chrono>
#include <cstdlib>

// ---- the stand-ins for the console, the core and Explorer

#define ENV_ENV_H
#define ORGANIZERCORE_H

namespace env
{
class Console
{
public:
  static inline int made  = 0;
  static inline int alive = 0;
  Console()
  {
    ++made;
    ++alive;
  }
  ~Console() { --alive; }
};
}  // namespace env

class OrganizerCore
{
public:
  std::vector<MOBase::log::Levels> levels;
  void setLogLevel(MOBase::log::Levels level) { levels.push_back(level); }
};

namespace
{
QStringList g_explored;
}  // namespace

namespace MOBase::testshell
{
void Explore(const QString& path)
{
  g_explored << path;
}
}  // namespace MOBase::testshell

#define shell testshell
#include "loglist.cpp"
#undef shell

namespace
{
namespace mlog = MOBase::log;

QString g_root;

QAbstractItemModel& model()
{
  return LogModel::instance();
}

void add(const QString& message, mlog::Levels level = mlog::Info,
         std::chrono::system_clock::time_point time = std::chrono::system_clock::now())
{
  LogModel::instance().add(
      {time, level, message.toStdString(), ("[x] " + message).toStdString()});
}

// delivers the queued lines and lets the list lay out and scroll
void settle()
{
  QCoreApplication::processEvents();
  QTest::qWait(60);
}

void empty()
{
  settle();
  LogModel::instance().clear();
}

QString message(int row)
{
  return model().index(row, 2).data().toString();
}

// the row of a message, or -1
int rowOf(const QString& text)
{
  for (int i = 0; i < model().rowCount(); ++i) {
    if (message(i) == text) {
      return i;
    }
  }
  return -1;
}

bool logged(const QString& text, mlog::Levels level)
{
  QCoreApplication::processEvents();
  for (const auto& e : LogModel::instance().entries()) {
    if (e.level == level && QString::fromStdString(e.message) == text) {
      return true;
    }
  }
  return false;
}

void testModel()
{
  empty();
  const auto time = std::chrono::system_clock::time_point(
      std::chrono::milliseconds(1700000000123LL));
  add("debug line", mlog::Debug, time);
  add("info line", mlog::Info);
  add("warning line", mlog::Warning);
  add("error line", mlog::Error);
  add("odd line", static_cast<mlog::Levels>(9));
  // queued: nothing is there until the events run
  CHECK(model().rowCount() == 0);
  QCoreApplication::processEvents();
  CHECK(model().rowCount() == 5);
  CHECK(model().columnCount() == 3);

  CHECK(model().index(0, 0).data().toString() ==
        QDateTime::fromMSecsSinceEpoch(1700000000123LL).time().toString("hh:mm:ss.zzz"));
  CHECK(model().index(0, 2).data().toString() == "debug line");
  CHECK(!model().index(0, 1).data().isValid());
  for (int row = 0; row < 4; ++row) {
    CHECK(model().index(row, 1).data(Qt::DecorationRole).canConvert<QIcon>());
    CHECK(!model().index(row, 0).data(Qt::DecorationRole).isValid());
  }
  CHECK(!model().index(4, 1).data(Qt::DecorationRole).isValid());
  CHECK(!model().index(0, 0).data(Qt::ToolTipRole).isValid());
  CHECK(!model().index(5, 0).data().isValid());
  CHECK(!model().data(QModelIndex()).isValid());

  CHECK(!model().parent(model().index(0, 0)).isValid());
  CHECK(model().rowCount(model().index(0, 0)) == 0);
  CHECK(!model().headerData(0, Qt::Horizontal).isValid());
  CHECK(LogModel::instance().formattedMessage(model().index(2, 0)) ==
        "[x] warning line");
  CHECK(LogModel::instance().formattedMessage(QModelIndex()).isEmpty());
  CHECK(LogModel::instance().entries().size() == 5);

  LogModel::instance().clear();
  CHECK(model().rowCount() == 0);

  // a full log drops its oldest lines
  for (int i = 0; i < 1005; ++i) {
    add(QString("line %1").arg(i));
  }
  QCoreApplication::processEvents();
  CHECK(model().rowCount() == 1000);
  CHECK(message(0) == "line 5");
  CHECK(message(999) == "line 1004");
}

void testScrolling(QAbstractItemView::ScrollMode mode)
{
  empty();
  LogList list;
  list.setVerticalScrollMode(mode);
  list.resize(500, 200);
  list.show();
  empty();
  QScrollBar* bar = list.verticalScrollBar();

  // new lines are followed
  for (int i = 0; i < 100; ++i) {
    add(QString("line %1").arg(i));
  }
  settle();
  CHECK(bar->maximum() > 0);
  CHECK(bar->value() == bar->maximum());

  // someone reading further up keeps the place
  bar->setValue(5);
  add("more");
  settle();
  CHECK(bar->value() == 5);

  // back at the end, the list follows again
  bar->setValue(bar->maximum());
  add("again");
  settle();
  CHECK(bar->value() == bar->maximum());

  // a panel that is folded smaller stays at its end
  list.resize(500, 120);
  settle();
  CHECK(bar->value() == bar->maximum());

  // changed lines are followed too
  emit LogModel::instance().dataChanged(model().index(0, 0), model().index(0, 2));
  settle();
  CHECK(bar->value() == bar->maximum());

  // enlarged until everything fits, the list is at its end again
  bar->setValue(2);
  list.resize(500, 6000);
  settle();
  CHECK(bar->maximum() == 0);
  list.resize(500, 200);
  add("after enlarging");
  settle();
  CHECK(bar->maximum() > 0);
  CHECK(bar->value() == bar->maximum());
}

void testTrimming(QAbstractItemView::ScrollMode mode)
{
  empty();
  LogList list;
  list.setVerticalScrollMode(mode);
  list.resize(500, 200);
  list.show();
  empty();
  QScrollBar* bar = list.verticalScrollBar();

  for (int i = 0; i < 1000; ++i) {
    add(QString("full %1").arg(i));
  }
  settle();
  CHECK(bar->value() == bar->maximum());

  // a full log: the line being read stays in view
  list.scrollTo(model().index(500, 0), QAbstractItemView::PositionAtTop);
  settle();
  const QString read = message(list.indexAt(QPoint(1, 1)).row());
  CHECK(read == "full 500");
  for (int i = 0; i < 3; ++i) {
    add(QString("new %1").arg(i));
  }
  settle();
  CHECK(model().rowCount() == 1000);
  CHECK(message(list.indexAt(QPoint(1, 1)).row()) == read);

  // reading the oldest line, which goes away: the list stays at the top
  bar->setValue(0);
  settle();
  add("one more");
  settle();
  CHECK(bar->value() == 0);

  // at the end, it keeps following
  bar->setValue(bar->maximum());
  add("last");
  settle();
  CHECK(bar->value() == bar->maximum());
  CHECK(message(model().rowCount() - 1) == "last");
  CHECK(list.viewport()->rect().intersects(
      list.visualRect(model().index(model().rowCount() - 1, 0))));
}

void testCopy()
{
  LogList list;
  list.resize(500, 200);
  list.show();
  empty();

  QApplication::clipboard()->setText("before");
  list.copyToClipboard();
  CHECK(QApplication::clipboard()->text().isEmpty());

  add("a");
  add("b");
  add("c");
  settle();
  list.copyToClipboard();
  CHECK(QApplication::clipboard()->text() == "[x] a\n[x] b\n[x] c");

  // Ctrl+C copies the selected lines, in the order shown
  list.setSelectionMode(QAbstractItemView::ExtendedSelection);
  for (int row : {2, 0}) {
    list.selectionModel()->select(model().index(row, 0),
                                  QItemSelectionModel::Select | QItemSelectionModel::Rows);
  }
  QTest::keyClick(&list, Qt::Key_C, Qt::ControlModifier);
  CHECK(QApplication::clipboard()->text() == "[x] a\n[x] c");

  list.clear();
  CHECK(model().rowCount() == 0);
}

QAction* action(QMenu* menu, const QString& text)
{
  for (QAction* a : menu->actions()) {
    if (a->text() == text) {
      return a;
    }
    if (a->menu() != nullptr) {
      if (QAction* found = action(a->menu(), text)) {
        return found;
      }
    }
  }
  return nullptr;
}

QStringList checkedLevels(QMenu* menu)
{
  QStringList out;
  for (const char* name : {"&Debug", "&Info", "&Warnings", "&Errors"}) {
    QAction* a = action(menu, name);
    if (a != nullptr && a->isChecked()) {
      out << name;
    }
  }
  return out;
}

void testMenu()
{
  empty();
  LogList list;
  QWidget parent;
  add("menu line");
  settle();

  std::unique_ptr<QMenu> menu(list.createMenu(&parent));
  CHECK(menu->parentWidget() == &parent);
  for (const char* name :
       {"&Copy", "Copy &all", "&Open logs folder", "&Level", "&Debug", "&Info",
        "&Warnings", "&Errors", "C&lear all"}) {
    CHECK(action(menu.get(), name) != nullptr);
  }
  CHECK(checkedLevels(menu.get()) == QStringList{"&Debug"});

  // without a core yet, a level changes nothing
  action(menu.get(), "&Errors")->trigger();

  OrganizerCore core;
  list.setCore(core);
  mlog::getDefault().setLevel(mlog::Info);
  menu.reset(list.createMenu(&parent));
  CHECK(checkedLevels(menu.get()) == QStringList{"&Info"});
  for (const char* name : {"&Debug", "&Info", "&Warnings", "&Errors"}) {
    action(menu.get(), name)->trigger();
  }
  CHECK(core.levels == std::vector<mlog::Levels>{mlog::Debug, mlog::Info, mlog::Warning,
                                                 mlog::Error});
  mlog::getDefault().setLevel(mlog::Debug);

  QApplication::clipboard()->setText("before");
  CHECK(rowOf("menu line") >= 0);
  list.selectionModel()->select(model().index(rowOf("menu line"), 0),
                                QItemSelectionModel::Select | QItemSelectionModel::Rows);
  action(menu.get(), "&Copy")->trigger();
  CHECK(QApplication::clipboard()->text() == "[x] menu line");
  QApplication::clipboard()->setText("before");
  action(menu.get(), "Copy &all")->trigger();
  CHECK(QApplication::clipboard()->text().contains("[x] menu line"));

  qApp->setProperty("dataPath", g_root + "/data");
  g_explored.clear();
  action(menu.get(), "&Open logs folder")->trigger();
  CHECK(g_explored == QStringList{g_root + "/data/logs"});

  action(menu.get(), "C&lear all")->trigger();
  CHECK(model().rowCount() == 0);

  // a right click opens the menu, which goes away with the click
  list.resize(500, 200);
  list.show();
  add("for the menu");
  settle();
  QPointer<QMenu> shown;
  QTimer poll;
  QObject::connect(&poll, &QTimer::timeout, [&] {
    if (auto* popup = qobject_cast<QMenu*>(QApplication::activePopupWidget())) {
      shown = popup;
      poll.stop();
      action(popup, "C&lear all")->trigger();
      popup->close();
    }
  });
  poll.start(10);
  emit list.customContextMenuRequested(QPoint(5, 5));
  CHECK(!poll.isActive());
  CHECK(shown.isNull());
  CHECK(rowOf("for the menu") == -1);
}

void testQtMessages()
{
  empty();
  const QMessageLogContext windows("C:\\a\\b\\widget.cpp", 42, "f", "default");
  const QMessageLogContext unix("src/view.cpp", 7, "f", "default");
  const QMessageLogContext bare("main.cpp", 3, "f", "default");
  const QMessageLogContext none;

  qtLogCallback(QtWarningMsg, windows, "from windows");
  CHECK(logged("[widget.cpp:42] from windows", mlog::Warning));
  qtLogCallback(QtCriticalMsg, unix, "critical");
  CHECK(logged("[view.cpp:7] critical", mlog::Error));
  qtLogCallback(QtFatalMsg, bare, "fatal");
  CHECK(logged("[main.cpp:3] fatal", mlog::Error));
  qtLogCallback(QtInfoMsg, none, "info");
  CHECK(logged("info", mlog::Info));
  qtLogCallback(static_cast<QtMsgType>(99), none, "unknown kind");
  CHECK(logged("unknown kind", mlog::Info));
  // debug messages leave the source out
  qtLogCallback(QtDebugMsg, windows, "debug");
  CHECK(logged("debug", mlog::Debug));
  // the harmless font warning of old bitmap fonts is only a debug line
  const QString font = "DirectWrite: CreateFontFaceFromHDC() failed (nothing) for Fixedsys";
  qtLogCallback(QtWarningMsg, windows, font);
  CHECK(logged(font, mlog::Debug));

  // Qt's own messages arrive through the handler initLogging() installed
  qWarning("through the handler");
  QCoreApplication::processEvents();
  bool found = false;
  for (const auto& e : LogModel::instance().entries()) {
    found = found || (e.level == mlog::Warning &&
                      e.message.find("through the handler") != std::string::npos);
  }
  CHECK(found);
}

void testLogger()
{
  empty();
  // the user's name stays out of the log
  const std::string user = std::getenv("USERNAME");
  mlog::info("path C:\\Users\\{}\\x and /home/{}/y", user, user);
  CHECK(logged("path C:\\Users\\USERNAME\\x and /home/USERNAME/y", mlog::Info));

  // Tester mode keeps the errors
  const QString tester = g_root + "/tester";
  QDir().mkpath(tester);
  TesterEvents::setDirectory(tester);
  mlog::error("not kept");
  CHECK(!QFile::exists(TesterEvents::eventsFile()));
  TesterEvents::setActive(true);
  mlog::warn("a warning is not an error");
  mlog::error("tester error line");
  TesterEvents::setActive(false);
  const QByteArray events = kit::read(TesterEvents::eventsFile());
  CHECK(events.contains("log.error"));
  CHECK(events.contains("tester error line"));
  CHECK(!events.contains("not kept"));
  CHECK(!events.contains("a warning is not an error"));
  TesterEvents::setDirectory({});

  logToStdout(false);
  CHECK(env::Console::made == 0);
  logToStdout(true);
  CHECK(env::Console::made == 1 && env::Console::alive == 1);
  logToStdout(false);
  CHECK(env::Console::alive == 0);
}

void testLogFile(kit::DialogCloser& boxes)
{
  const QString data = g_root + "/data";
  QDir().mkpath(data);
  qApp->setProperty("dataPath", data);
  const QString file = data + "/" + QString::fromStdWString(AppConfig::logPath()) + "/" +
                       QString::fromStdWString(AppConfig::logFileName());
  // made, then found there
  for (int i = 0; i < 2; ++i) {
    CHECK(setLogDirectory(data));
    mlog::info("into the file {}", i);
    mlog::getDefault().setFile(mlog::File());
    CHECK(kit::read(file).contains("into the file " + QByteArray::number(i)));
  }
  CHECK(boxes.texts.empty());

  // a file in the folder's place: the user is told
  const QString blocked = g_root + "/blocked";
  kit::write(blocked + "/" + QString::fromStdWString(AppConfig::logPath()), "x");
  qApp->setProperty("dataPath", blocked);
  CHECK(!setLogDirectory(blocked));
  CHECK(boxes.texts.size() == 1);
  CHECK(!boxes.texts.empty() && boxes.texts.front().contains("Failed to create") &&
        boxes.texts.front().contains(blocked));
}
}  // namespace

int main(int argc, char** argv)
{
  kit::redirect(argc, argv);
  QApplication app(argc, argv);
  g_root = kit::scratch("loglist");
  initLogging();

  testModel();
  testScrolling(QAbstractItemView::ScrollPerItem);
  testScrolling(QAbstractItemView::ScrollPerPixel);
  testTrimming(QAbstractItemView::ScrollPerItem);
  testTrimming(QAbstractItemView::ScrollPerPixel);
  testCopy();
  testMenu();
  testQtMessages();
  testLogger();
  {
    kit::DialogCloser boxes;
    testLogFile(boxes);
  }

  QDir(g_root).removeRecursively();
  return kit::finish("loglist_test");
}
