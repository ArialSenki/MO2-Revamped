// MO2 Revamped: tests for uibase's tutorial classes (not shipped), on the private desktop:
// TutorialManager (registry of the controls, pending tutorials), TutorialControl (the QML
// overlay of a window and what the tutorial scripts call on it) and TutorableDialog.
// The overlay's QML files are written next to the test exe, where TutorialControl looks.
// Build and run: powershell -File run.ps1 -Only tutorial   (from this folder)
#include "test_dialogs.h"

#include <QAction>
#include <QElapsedTimer>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QPushButton>
#include <QQuickItem>
#include <QQuickWidget>
#include <QTabWidget>
#include <QToolBar>
#include <QVBoxLayout>

#include <exceptions.h>
#include <tutorabledialog.h>
#include <tutorialcontrol.h>
#include <tutorialmanager.h>

using namespace MOBase;
using namespace uitest;

static bool write(const QString& path, const QByteArray& data)
{
  QFile f(path);
  return f.open(QIODevice::WriteOnly) && f.write(data) == data.size();
}

static void spin(int ms)
{
  QElapsedTimer t;
  t.start();
  while (t.elapsed() < ms) {
    QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    ::Sleep(2);
  }
}

// a window with the controls the tutorial scripts look for
struct Target : QWidget
{
  QPushButton* button;
  QPushButton* disabledButton;
  QTabWidget* tabs;
  QWidget* tabOne;
  QWidget* tabTwo;
  QWidget* nested;
  QToolBar* toolBar;
  QMenuBar* menuBar;
  QAction* plain;
  QAction* withMenu;
  QAction* disabled;
  Target()
  {
    resize(500, 400);
    menuBar = new QMenuBar(this);
    menuBar->setObjectName("menuBar");
    toolBar = new QToolBar(this);
    toolBar->setObjectName("toolBar");
    toolBar->move(0, 30);
    plain = toolBar->addAction("plain");
    plain->setObjectName("plainAction");
    withMenu = toolBar->addAction("menu");
    withMenu->setObjectName("menuAction");
    withMenu->setMenu(new QMenu(this));
    disabled = toolBar->addAction("off");
    disabled->setObjectName("offAction");
    disabled->setEnabled(false);
    button = new QPushButton("go", this);
    button->setObjectName("goButton");
    button->setGeometry(20, 100, 80, 30);
    disabledButton = new QPushButton("no", this);
    disabledButton->setObjectName("noButton");
    disabledButton->setGeometry(120, 100, 80, 30);
    disabledButton->setEnabled(false);
    tabs = new QTabWidget(this);
    tabs->setObjectName("tabs");
    tabs->setGeometry(20, 150, 300, 200);
    tabOne = new QWidget;
    tabOne->setObjectName("tabOne");
    tabTwo = new QWidget;
    tabTwo->setObjectName("tabTwo");
    nested = new QWidget(tabOne);
    nested->setObjectName("nestedInTab");
    tabs->addTab(tabOne, "one");
    tabs->addTab(tabTwo, "two");
  }
};

static void manager()
{
  std::printf("== manager\n");
  // not set up yet
  bool thrown = false;
  try {
    TutorialManager::instance();
  } catch (const MOBase::Exception& e) {
    thrown = QString(e.what()).contains("not set up");
  }
  CHECK(thrown);

  const QString dir = uitest::scratchDir("tutorial");
  static QObject core;  // the manager keeps the pointer for the whole run
  TutorialManager::init(dir + "/", &core);
  TutorialManager& tm = TutorialManager::instance();
  CHECK(&tm == &TutorialManager::instance());
  CHECK(tm.organizerCore() == &core);
  // init again replaces it
  TutorialManager::init(dir + "/", &core);
  CHECK(&TutorialManager::instance() != nullptr);

  CHECK(write(dir + "/intro.js", "x"));
  CHECK(TutorialManager::instance().hasTutorial("intro.js"));
  CHECK(!TutorialManager::instance().hasTutorial("nope.js"));

  // no active window: no control
  CHECK(TutorialManager::instance().findControl("goButton") == nullptr);

  QStringList done;
  QObject::connect(&TutorialManager::instance(), &TutorialManager::windowTutorialFinished,
                   [&](const QString& w) { done << w; });
  TutorialManager::instance().finishWindowTutorial("mainwin");
  CHECK(done == QStringList({"mainwin"}));

  // an unknown control comes out with a warning, a pending tutorial is remembered
  TutorialManager::instance().unregisterControl("never registered");
  TutorialManager::instance().activateTutorial("nowhere", "intro.js");
}

static const char* kQml = R"(import QtQuick
Item {
  property string info: ""
  property int steps: 0
  property bool background: true
  function init() {
    var e = "none"
    try { e = exposed.objectName } catch (x) { }
    info = scriptName + "|" + e + "|" + (organizer ? "org" : "noorg")
  }
  function nextStep() { steps = steps + 1 }
  function enableBackground(b) { background = b }
}
)";

static const char* kQmlNoInit = R"(import QtQuick
Item { }
)";

static void control()
{
  std::printf("== control\n");
  const QString tdir = exeDir() + "/tutorials";
  QDir().mkpath(tdir);
  CHECK(write(tdir + "/tutorials_wintest.qml", kQml));
  CHECK(write(tdir + "/tutorials_noinit.qml", kQmlNoInit));

  // controls without a target answer with nothing
  {
    TutorialControl none(nullptr, "NoTarget");
    CHECK(none.getRect("x") == QRect());
    CHECK(none.getActionRect("x") == QRect());
    CHECK(none.getMenuRect("x") == QRect());
    CHECK(none.getChild("x") == nullptr);
    CHECK(!none.waitForAction("x"));
    CHECK(!none.waitForButton("x"));
    CHECK(!none.waitForTabOpen("x", "y"));
    CHECK(none.getTabName("x").isEmpty());
    none.resize(QSize(10, 10));  // no view yet
    // a step with no overlay: an error and the end
    QMetaObject::invokeMethod(&none, "nextTutorialStepProxy");
    QMetaObject::invokeMethod(&none, "tabChangedProxy", Q_ARG(int, 0));
    none.finish();
  }

  Target target;
  target.show();
  target.activateWindow();
  QObject exposed;
  exposed.setObjectName("exposedObject");

  TutorialControl tc(&target, "WinTest");
  tc.expose("exposed", &exposed);
  tc.expose("other", &exposed);

  // things the scripts ask of the window
  CHECK(tc.getChild("goButton") == target.button);
  CHECK(tc.getChild("missing") == nullptr);
  const QRect r = tc.getRect("goButton");
  CHECK(r.topLeft() == QPoint(20, 100) && r.size() == target.button->size());
  CHECK(tc.getRect("missing") == QRect());
  CHECK(tc.getRect("nestedInTab").isValid());
  CHECK(tc.getActionRect("plainAction") == target.toolBar->actionGeometry(target.plain));
  CHECK(tc.getActionRect("nothing") == QRect());
  CHECK(tc.getMenuRect("whatever") == target.menuBar->geometry());
  CHECK_STR(tc.getTabName("tabs"), "tabOne");
  CHECK_STR(tc.getTabName("nope"), "");
  target.tabs->clear();
  CHECK_STR(tc.getTabName("tabs"), "");
  target.tabs->addTab(target.tabOne, "one");
  target.tabs->addTab(target.tabTwo, "two");

  // start the overlay
  tc.startTutorial("lesson.js");
  auto* view = target.findChild<QQuickWidget*>("tutorialView");
  CHECK(view != nullptr);
  if (view == nullptr) {
    return;
  }
  CHECK(view->status() == QQuickWidget::Ready);
  QQuickItem* root = view->rootObject();
  CHECK(root != nullptr);
  if (root == nullptr) {
    return;
  }
  CHECK_STR(root->property("info").toString(), "lesson.js|exposedObject|org");
  CHECK(view->size() == target.size());
  tc.startTutorial("again.js");  // already running: nothing new
  CHECK(target.findChildren<QQuickWidget*>("tutorialView").size() == 1);
  tc.resize(QSize(321, 123));
  CHECK(view->size() == QSize(321, 123));

  // lockUI: the overlay takes the mouse (or not) and the QML hears about it
  tc.lockUI(false);
  CHECK(view->testAttribute(Qt::WA_TransparentForMouseEvents));
  CHECK(!root->property("background").toBool());
  tc.lockUI(true);
  CHECK(!view->testAttribute(Qt::WA_TransparentForMouseEvents));
  CHECK(root->property("background").toBool());

  // waiting for a button
  CHECK(!tc.waitForButton("missing"));
  CHECK(!tc.waitForButton("noButton"));
  CHECK(tc.waitForButton("goButton"));
  CHECK(view->testAttribute(Qt::WA_TransparentForMouseEvents));
  emit target.button->pressed();
  spin(60);
  CHECK(root->property("steps").toInt() == 1);
  CHECK(!view->testAttribute(Qt::WA_TransparentForMouseEvents));
  emit target.button->pressed();  // disconnected after the step
  spin(40);
  CHECK(root->property("steps").toInt() == 1);

  // waiting for an action
  CHECK(!tc.waitForAction("missing"));
  CHECK(!tc.waitForAction("offAction"));
  CHECK(tc.waitForAction("plainAction"));
  target.plain->trigger();
  spin(60);
  CHECK(root->property("steps").toInt() == 2);
  CHECK(tc.waitForAction("menuAction"));  // an action with a menu: when the menu opens
  emit target.withMenu->menu()->aboutToShow();
  spin(60);
  CHECK(root->property("steps").toInt() == 3);

  // waiting for a tab
  CHECK(!tc.waitForTabOpen("missing", "tabTwo"));
  CHECK(!tc.waitForTabOpen("tabs", "nothingHere"));
  CHECK(!tc.waitForTabOpen("tabs", "nestedInTab"));  // a widget inside a tab, not a tab
  target.tabs->setEnabled(false);
  CHECK(!tc.waitForTabOpen("tabs", "tabTwo"));
  target.tabs->setEnabled(true);
  CHECK(tc.waitForTabOpen("tabs", "tabOne"));  // already open: straight on
  spin(60);
  CHECK(root->property("steps").toInt() == 4);
  CHECK(tc.waitForTabOpen("tabs", "tabTwo"));
  target.tabs->setCurrentIndex(0);  // not the expected one
  CHECK(root->property("steps").toInt() == 4);
  spin(40);
  CHECK(root->property("steps").toInt() == 4);
  target.tabs->setCurrentIndex(1);
  spin(60);
  CHECK(root->property("steps").toInt() == 5);
  target.tabs->setCurrentIndex(0);
  spin(40);
  CHECK(root->property("steps").toInt() == 5);

  // simulated click: reaches the control under the point
  int clicked = 0;
  QObject::connect(target.button, &QPushButton::clicked, [&] { ++clicked; });
  tc.lockUI(true);
  tc.simulateClick(40, 110);
  spin(60);
  CHECK(clicked == 1);
  CHECK(!view->testAttribute(Qt::WA_TransparentForMouseEvents));
  tc.lockUI(false);  // already transparent: left as it was
  tc.simulateClick(40, 110);
  spin(60);
  CHECK(clicked == 2);
  CHECK(view->testAttribute(Qt::WA_TransparentForMouseEvents));

  // a copy keeps the target and the name
  TutorialControl copy(tc);
  CHECK(copy.getChild("goButton") == target.button);

  // finish: the overlay goes away
  tc.finish();
  spin(60);
  CHECK(target.findChild<QQuickWidget*>("tutorialView") == nullptr);
  tc.resize(QSize(5, 5));

  // the step proxies when the control they waited on is gone: the connection can't be undone
  {
    Target t2;
    t2.show();
    TutorialControl c2(&t2, "WinTest");
    c2.startTutorial("x.js");
    CHECK(c2.waitForButton("goButton"));
    delete t2.button;
    QMetaObject::invokeMethod(&c2, "nextTutorialStepProxy");
    spin(30);
    CHECK(c2.waitForTabOpen("tabs", "tabTwo"));
    delete t2.tabs;
    QMetaObject::invokeMethod(&c2, "tabChangedProxy", Q_ARG(int, 1));
    spin(30);
  }

  // no tutorials folder: nothing to resolve a short path for, and the QML can't load
  {
    CHECK(QDir().rename(tdir, tdir + "_away"));
    TutorialControl lost(&target, "WinTest");
    auto p = whenShown(
        [](QWidget* w) {
          return qobject_cast<QMessageBox*>(w) != nullptr;
        },
        [&](QWidget* w) {
          static_cast<QMessageBox*>(w)->button(QMessageBox::Ok)->click();
        });
    lost.startTutorial("x.js");
    CHECK(p->fired);
    CHECK(QDir().rename(tdir + "_away", tdir));
  }

  // a QML without init(): the error, and the overlay is closed
  {
    TutorialControl bad(&target, "NoInit");
    QString text;
    auto p = whenShown(
        [](QWidget* w) {
          return qobject_cast<QMessageBox*>(w) != nullptr;
        },
        [&](QWidget* w) {
          text = static_cast<QMessageBox*>(w)->text();
          static_cast<QMessageBox*>(w)->button(QMessageBox::Ok)->click();
        });
    bad.startTutorial("x.js");
    CHECK(p->fired);
    CHECK(text.contains("Tutorial failed to start"));
  }
  spin(60);
}

static void withManager()
{
  std::printf("== withManager\n");
  const QString tdir = exeDir() + "/tutorials";
  CHECK(write(tdir + "/tutorials_pending.qml", kQml));
  TutorialManager& tm = TutorialManager::instance();

  Target target;
  target.show();
  target.activateWindow();
  spin(50);
  // findControl looks in the active window
  QWidget* active = QApplication::activeWindow();
  if (active == &target) {
    CHECK(tm.findControl("goButton") == target.button);
    CHECK(tm.findControl("zzz") == nullptr);
  } else {
    std::printf("SKIP: the window didn't become active here\n");
  }

  // a tutorial asked for before its window exists starts when the window registers
  tm.activateTutorial("Pending", "later.js");
  TutorialControl tc(&target, "Pending");
  tc.registerControl();
  spin(100);
  auto* view = target.findChild<QQuickWidget*>("tutorialView");
  CHECK(view != nullptr);
  if (view != nullptr) {
    CHECK(view->rootObject()->property("info").toString().startsWith(
        QDir::fromNativeSeparators(uitest::scratchDir("tutorial")) + "/later.js"));
  }
  // asked for again with the window registered: started right away (already running here)
  tm.activateTutorial("Pending", "now.js");
  // another window registers with nothing pending
  Target other;
  TutorialControl tc2(&other, "OtherWin");
  tc2.registerControl();
  // its QML doesn't exist: the overlay can't start, and says so
  auto p = whenShown(
      [](QWidget* w) {
        return qobject_cast<QMessageBox*>(w) != nullptr;
      },
      [&](QWidget* w) {
        static_cast<QMessageBox*>(w)->button(QMessageBox::Ok)->click();
      });
  tm.activateTutorial("OtherWin", "x.js");
  CHECK(p->fired);
  tc.finish();
  spin(50);
}

static void tutorable()
{
  std::printf("== tutorable\n");
  const QString tdir = exeDir() + "/tutorials";
  CHECK(write(tdir + "/tutorials_tdlg.qml", kQml));
  TutorialManager& tm = TutorialManager::instance();
  {
    TutorableDialog d("TDlg");
    d.resize(300, 200);
    d.show();  // registers
    spin(30);
    d.resize(350, 220);  // no overlay yet
    tm.activateTutorial("TDlg", "t.js");  // started now: the dialog is registered
    spin(80);
    auto* view = d.findChild<QQuickWidget*>("tutorialView");
    CHECK(view != nullptr);
    d.resize(400, 260);
    spin(30);
    if (view != nullptr) {
      CHECK(view->size() == d.size());
    }
    d.hide();
  }
  spin(30);
}

int main(int argc, char** argv)
{
  uitest::redirect(argc, argv);
  QApplication app(argc, argv);
  manager();
  control();
  withManager();
  tutorable();
  std::printf("== finished\n");
  return uitest::finish("test_tutorial");
}
