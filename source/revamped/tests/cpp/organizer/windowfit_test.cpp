// MO2 Revamped: tests for where windows open (not shipped): dialogplacement.cpp (the owner,
// place and size of every dialog) and screenfitter.cpp (a large window's size by its
// screen, and the one remembered). Qt runs on its offscreen platform with two screens
// described by a file the test writes, so nothing is shown anywhere and the mouse is never
// moved; the settings and the two sizes FluentDialogs gives are stand-ins
// (windowfit_fakes.h and below). Build and run: coverage.ps1 -Only organizer -OnlyTests
// windowfit_test.
#include "testkit.h"
#include "testlog.h"

#include "dialogplacement.h"
#include "fluentdialogs.h"
#include "screenfitter.h"

#include <QApplication>
#include <QCursor>
#include <QDialog>
#include <QMainWindow>
#include <QMessageBox>
#include <QPointer>
#include <QScreen>
#include <QSettings>
#include <QSplashScreen>
#include <QStandardPaths>
#include <QTest>
#include <QVBoxLayout>
#include <QWindow>

// ---- stand-ins ----------------------------------------------------------------------

namespace
{
QSize g_maxSize(1240, 860);
int g_grow = 0;   // how much a dialog grows for its short scroll
int g_grown = 0;
}  // namespace

namespace FluentDialogs
{
QSize maxSize(const QRect&)
{
  return g_maxSize;
}
void growForShortScroll(QDialog* dialog)
{
  ++g_grown;
  if (g_grow != 0) {
    dialog->resize(dialog->width(), dialog->height() + g_grow);
  }
}
}  // namespace FluentDialogs

namespace
{
QScreen* g_a = nullptr;   // 0,0 1920x1080
QScreen* g_b = nullptr;   // 1920,0 1280x720

void pump()
{
  for (int i = 0; i < 3; ++i) {
    QApplication::processEvents();
  }
}

bool closeTo(const QPoint& a, const QPoint& b, int by = 40)
{
  return std::abs(a.x() - b.x()) <= by && std::abs(a.y() - b.y()) <= by;
}

QWindow* owner(const QWidget& w)
{
  return w.windowHandle() ? w.windowHandle()->transientParent() : nullptr;
}

// a window shown at a place, without taking the focus
void showAt(QWidget& w, const QRect& g)
{
  w.setAttribute(Qt::WA_ShowWithoutActivating);
  w.setGeometry(g);
  w.show();
  pump();
}

// ---- dialogplacement.cpp ------------------------------------------------------------

// before anything of MO2's is on screen: where the splash is, else where the mouse is
void startup()
{
  DialogPlacement::place(nullptr, true);

  QCursor::setPos(2200, 300);
  {
    QDialog d;
    d.resize(300, 200);
    DialogPlacement::place(&d, false);
    CHECK(DialogPlacement::anchorFor(&d) == nullptr);
    CHECK(d.property("mo2rPlaced").toBool());
    CHECK(closeTo(d.geometry().center(), g_b->availableGeometry().center()));
    CHECK(owner(d) == nullptr);
    // the program isn't in front: the taskbar button flashes once it shows
    CHECK(QGuiApplication::applicationState() != Qt::ApplicationActive);
    d.show();
    pump();
  }
  {
    // the mouse nowhere near a screen
    QCursor::setPos(9000, 9000);
    QDialog d;
    d.resize(300, 200);
    DialogPlacement::place(&d, false);
    CHECK(closeTo(d.geometry().center(), g_a->availableGeometry().center()));
    pump();   // closed before it shows: no flash
  }
  {
    QSplashScreen splash(g_b);
    splash.setGeometry(2000, 100, 200, 100);
    splash.show();
    pump();
    QCursor::setPos(100, 100);
    QDialog d;
    d.resize(300, 200);
    DialogPlacement::place(&d, false);
    CHECK(closeTo(d.geometry().center(), g_b->availableGeometry().center()));
    // the splash is never the owner
    CHECK(DialogPlacement::anchorFor(&d) == nullptr);
  }
  {
    // a hidden parent owns nothing
    QMainWindow hidden;
    QDialog d(&hidden);
    d.winId();
    hidden.winId();
    d.windowHandle()->setTransientParent(hidden.windowHandle());
    DialogPlacement::place(&d, false);
    CHECK(owner(d) == nullptr);
  }
  {
    // the lock window covers MO2 while a game runs: it doesn't flash
    QDialog d;
    d.setObjectName("UILockerDialog");
    DialogPlacement::place(&d, false);
    CHECK(d.property("mo2rPlaced").toBool());
  }
}

void leftAlone()
{
  QWidget host;
  showAt(host, {100, 100, 600, 400});
  QDialog inside(&host);
  inside.setWindowFlags(Qt::Widget);
  DialogPlacement::place(&inside, false);
  CHECK(!inside.property("mo2rPlaced").toBool());

  QDialog native;
  native.setAttribute(Qt::WA_DontShowOnScreen);
  DialogPlacement::place(&native, false);
  CHECK(!native.property("mo2rPlaced").toBool());

  QDialog own;
  own.setProperty("mo2rOwnWindow", true);
  own.move(5, 5);
  DialogPlacement::place(&own, false);
  CHECK(!own.property("mo2rPlaced").toBool() && own.pos() == QPoint(5, 5));
  CHECK(owner(own) == nullptr);   // not even the window on screen

  // a place of its own, or a state that has none: owned, not moved
  QDialog placed(&host);
  placed.setProperty("mo2rOwnPosition", true);
  placed.move(7, 7);
  DialogPlacement::place(&placed, false);
  CHECK(!placed.property("mo2rPlaced").toBool() && placed.pos() == QPoint(7, 7));
  CHECK(owner(placed) == host.windowHandle());

  QDialog maximized(&host);
  maximized.setWindowState(Qt::WindowMaximized);
  DialogPlacement::place(&maximized, false);
  CHECK(!maximized.property("mo2rPlaced").toBool());

  for (Qt::WindowType type : {Qt::Popup, Qt::Tool, Qt::ToolTip, Qt::SplashScreen}) {
    QDialog d(&host, type);
    DialogPlacement::place(&d, false);
    CHECK(!d.property("mo2rPlaced").toBool());
  }
}

void anchors()
{
  QMainWindow main;
  showAt(main, {100, 100, 800, 600});
  QDialog loose;
  // the main window, when nothing else says
  CHECK(DialogPlacement::anchorFor(&loose) == &main);

  // the window in front
  QWidget front;
  front.setGeometry(300, 300, 300, 200);
  front.show();
  front.activateWindow();
  pump();
  CHECK(QApplication::activeWindow() == &front);
  CHECK(DialogPlacement::anchorFor(&loose) == &front);
  CHECK(DialogPlacement::anchorFor(&front) == &main);   // never itself
  // one that the dialog owns can't own it
  front.setParent(&loose, Qt::Window);
  front.show();
  front.activateWindow();
  pump();
  CHECK(DialogPlacement::anchorFor(&loose) == &main);
  front.setParent(nullptr);
  front.hide();

  // the dialog's own parent window
  QWidget parent;
  showAt(parent, {200, 200, 400, 300});
  auto* button = new QWidget(&parent);
  QDialog child(button);
  CHECK(DialogPlacement::anchorFor(&child) == &parent);
  // not one that is out of reach
  parent.setAttribute(Qt::WA_DontShowOnScreen);
  CHECK(DialogPlacement::anchorFor(&child) == &main);
  parent.setAttribute(Qt::WA_DontShowOnScreen, false);
  parent.showMinimized();
  pump();
  CHECK(DialogPlacement::anchorFor(&child) == &main);
  parent.showNormal();
  pump();
  for (Qt::WindowType type : {Qt::Popup, Qt::ToolTip, Qt::SplashScreen}) {
    QWidget other(nullptr, type);
    showAt(other, {10, 10, 50, 50});
    QDialog d(&other);
    CHECK(DialogPlacement::anchorFor(&d) == &main);
  }

  // the application's modal dialog is over everything
  {
    QDialog wizard(&main);
    wizard.setWindowModality(Qt::ApplicationModal);
    wizard.show();
    pump();
    CHECK(QApplication::activeModalWidget() == &wizard);
    CHECK(DialogPlacement::anchorFor(&child) == &wizard);
    CHECK(DialogPlacement::anchorFor(&loose) == &wizard);
    // a window of the wizard's own stays over that one
    QWidget page(&wizard, Qt::Window);
    showAt(page, {20, 20, 200, 100});
    QDialog onPage(&page);
    CHECK(DialogPlacement::anchorFor(&onPage) == &page);
    // the modal itself gets its owner elsewhere
    CHECK(DialogPlacement::anchorFor(&wizard) == &main);
  }
  pump();
  // a window-modal dialog blocks only its own window
  {
    QDialog sheet(&main);
    sheet.setWindowModality(Qt::WindowModal);
    sheet.show();
    pump();
    CHECK(DialogPlacement::anchorFor(&child) == &parent);
    CHECK(DialogPlacement::anchorFor(&loose) == &sheet);
  }
  pump();
  // a modal the dialog owns, through a parent or an owner, is skipped
  {
    QDialog base;
    showAt(base, {50, 50, 200, 200});
    QDialog modal(&base);
    modal.setWindowModality(Qt::ApplicationModal);
    modal.show();
    pump();
    CHECK(DialogPlacement::anchorFor(&base) != &modal);
    modal.hide();
    QDialog owned;
    owned.setWindowModality(Qt::ApplicationModal);
    owned.show();
    pump();
    QWidget between;
    between.winId();
    owned.windowHandle()->setTransientParent(between.windowHandle());
    between.windowHandle()->setTransientParent(base.windowHandle());
    CHECK(DialogPlacement::anchorFor(&base) != &owned);
    CHECK(DialogPlacement::anchorFor(&loose) == &owned);
    // owners that go round don't hang it
    base.windowHandle()->setTransientParent(owned.windowHandle());
    CHECK(DialogPlacement::anchorFor(&loose) == &owned);
  }
  pump();
}

void placing()
{
  g_grown = 0;
  QMainWindow main;
  showAt(main, {2100, 100, 800, 500});

  QDialog d(&main);
  auto* layout = new QVBoxLayout(&d);
  auto* content = new QWidget;
  content->setMinimumSize(300, 150);
  layout->addWidget(content);
  DialogPlacement::place(&d, false);
  CHECK(owner(d) == main.windowHandle());
  CHECK(d.width() >= 300 && d.height() >= 150);   // its final size
  CHECK(closeTo(d.geometry().center(), main.frameGeometry().center()));
  CHECK(g_grown == 1);
  // only the first time
  d.move(2000, 50);
  DialogPlacement::place(&d, false);
  CHECK(d.pos() == QPoint(2000, 50));
  // ...unless its window went to another screen
  d.show();
  pump();
  main.move(300, 200);
  pump();
  DialogPlacement::place(&d, false);
  CHECK(g_a->geometry().contains(d.geometry().center()));
  CHECK(closeTo(d.geometry().center(), main.frameGeometry().center()));
  d.hide();

  // an anchor off every screen: its screen still, inside the work area
  main.move(2100, 100);
  pump();
  QScreen* on = main.screen();
  main.move(main.x(), 5000);
  pump();
  QDialog lost(&main);
  lost.resize(300, 200);
  DialogPlacement::place(&lost, false);
  CHECK(main.screen() != nullptr);
  CHECK(main.screen()->availableGeometry().contains(lost.geometry()) ||
        on->availableGeometry().contains(lost.geometry()));

  // no larger than the screen, and no larger than dialogs open at
  main.setGeometry(2100, 100, 800, 500);
  pump();
  QDialog huge(&main);
  huge.setMinimumSize(1500, 900);
  huge.resize(2000, 1200);
  DialogPlacement::place(&huge, false);
  const QRect b = g_b->availableGeometry();
  CHECK(huge.width() <= b.width() && huge.height() <= b.height());
  CHECK(huge.minimumWidth() <= b.width() && huge.minimumHeight() <= b.height());
  CHECK(b.contains(huge.geometry().topLeft()));
  g_maxSize = QSize(600, 400);
  QDialog fluent(&main);
  fluent.resize(2000, 1200);
  DialogPlacement::place(&fluent, true);
  CHECK(fluent.size() == QSize(600, 400));
  g_maxSize = QSize(1240, 860);

  // kept on the screen beside a window at its edge
  main.setGeometry(3000, 600, 190, 100);
  pump();
  QDialog edge(&main);
  edge.resize(500, 400);
  DialogPlacement::place(&edge, false);
  CHECK(b.contains(edge.geometry()));

  // a message box keeps its size; a frameless window has no frame to leave room for
  main.setGeometry(2100, 100, 800, 500);
  pump();
  QMessageBox box(&main);
  box.setText("question");
  DialogPlacement::place(&box, false);
  CHECK(box.property("mo2rPlaced").toBool());
  QDialog frameless(&main, Qt::Dialog | Qt::FramelessWindowHint);
  frameless.resize(400, 300);
  DialogPlacement::place(&frameless, false);
  CHECK(closeTo(frameless.geometry().center(), main.frameGeometry().center(), 2));
  // shown before (this platform gives no frame: the usual one is assumed)
  QDialog framed(&main);
  framed.resize(400, 300);
  framed.show();
  pump();
  framed.setProperty("mo2rPlaced", false);
  DialogPlacement::place(&framed, false);
  CHECK(closeTo(framed.geometry().center(), main.frameGeometry().center()));

  // it grew for its short scroll: centred again at the new size
  g_grow = 100;
  QDialog grown(&main);
  grown.resize(400, 200);
  DialogPlacement::place(&grown, false);
  CHECK(grown.height() == 300);
  CHECK(closeTo(grown.geometry().center(), main.frameGeometry().center()));
  g_grow = 0;
  pump();
}

void reowning()
{
  QMainWindow main;
  showAt(main, {100, 100, 800, 600});

  QDialog orphan;
  showAt(orphan, {200, 200, 300, 200});
  QDialog hidden;
  hidden.winId();
  QDialog ownWindow;
  ownWindow.setProperty("mo2rOwnWindow", true);
  showAt(ownWindow, {250, 250, 100, 100});
  QWidget plain;
  showAt(plain, {260, 260, 100, 100});
  QDialog native;
  showAt(native, {270, 270, 100, 100});
  native.setAttribute(Qt::WA_DontShowOnScreen);

  DialogPlacement::reownShownDialogs();
  CHECK(owner(orphan) != nullptr);
  CHECK(owner(hidden) == nullptr);
  CHECK(owner(ownWindow) == nullptr);
  CHECK(owner(native) == nullptr);

  // an owner on screen is kept; a minimized or hidden one is replaced
  QWidget second;
  showAt(second, {400, 400, 200, 150});
  orphan.windowHandle()->setTransientParent(second.windowHandle());
  DialogPlacement::reownShownDialogs();
  CHECK(owner(orphan) == second.windowHandle());
  second.showMinimized();
  pump();
  DialogPlacement::reownShownDialogs();
  CHECK(owner(orphan) != second.windowHandle() && owner(orphan) != nullptr);
  second.hide();
  orphan.windowHandle()->setTransientParent(second.windowHandle());
  DialogPlacement::reownShownDialogs();
  CHECK(owner(orphan) != second.windowHandle());
}

// ---- screenfitter.cpp ---------------------------------------------------------------

void sizes()
{
  CHECK(ScreenFitter::wantedSize({0, 0, 1920, 1080}, {800, 600}) == QSize(1536, 864));
  CHECK(ScreenFitter::wantedSize({0, 0, 1000, 700}, {900, 650}) == QSize(900, 650));
  // never more than the screen
  CHECK(ScreenFitter::wantedSize({0, 0, 800, 600}, {900, 650}) == QSize(784, 560));
}

void fitting()
{
  const QRect a = g_a->availableGeometry(), b = g_b->availableGeometry();
  QWidget window;
  auto* fitter = new ScreenFitter(&window, QSize(600, 400));
  CHECK(fitter->parent() == &window);
  const QSize untouched = window.size();
  fitter->place(nullptr, {0, 0});
  CHECK(window.size() == untouched);

  fitter->place(g_a, a.center());
  CHECK(window.size() == QSize(1536, 864));
  CHECK(window.minimumSize() == QSize(600, 400));
  CHECK(closeTo(window.geometry().center(), a.center(), 2));
  // the same again changes nothing
  const QRect placed = window.geometry();
  fitter->place(g_a, a.center());
  CHECK(window.geometry() == placed);
  // off the edge: kept on the screen
  fitter->place(g_a, QPoint(5000, 5000));
  CHECK(a.contains(window.geometry()));
  fitter->place(g_a, a.center());
  window.show();
  pump();
  window.hide();
  window.show();   // watched once
  pump();

  // moved to another screen: that screen's size
  emit window.windowHandle()->screenChanged(g_b);
  CHECK(window.size() == ScreenFitter::wantedSize(b, {600, 400}));
  emit window.windowHandle()->screenChanged(nullptr);
  CHECK(window.size() == ScreenFitter::wantedSize(b, {600, 400}));

  // the user drags its edge (a resize from the platform): that size stays
  pump();
  window.windowHandle()->resize(700, 500);
  pump();
  CHECK(window.size() == QSize(700, 500));
  emit window.windowHandle()->screenChanged(g_a);
  pump();
  CHECK(window.size() == QSize(700, 500));
  // ...but never larger than the screen
  window.windowHandle()->resize(1700, 900);
  pump();
  CHECK(window.size() == QSize(1700, 900));
  emit window.windowHandle()->screenChanged(g_b);
  CHECK(window.size() == b.size() - QSize(16, 40));

  // a size the program gives isn't the user's
  QWidget fresh;
  auto* other = new ScreenFitter(&fresh, QSize(300, 200));
  other->place(g_a, a.center());
  fresh.show();
  pump();
  fresh.resize(900, 600);
  pump();
  QResizeEvent same(fresh.size(), fresh.size());
  QApplication::sendEvent(&fresh, &same);
  other->setUserSized(false);
  emit fresh.windowHandle()->screenChanged(g_b);
  CHECK(fresh.size() == ScreenFitter::wantedSize(b, {300, 200}));
  other->setUserSized(true);
  emit fresh.windowHandle()->screenChanged(g_a);
  CHECK(fresh.size() == ScreenFitter::wantedSize(b, {300, 200}));

  // maximized or full screen: left as it is
  fresh.showMaximized();
  pump();
  const QSize full = fresh.size();
  emit fresh.windowHandle()->screenChanged(g_b);
  CHECK(fresh.size() == full);
  fresh.showFullScreen();
  pump();
  emit fresh.windowHandle()->screenChanged(g_b);
  CHECK(fresh.isFullScreen());
  fresh.showNormal();
  pump();

  // still being dragged: refitted once the button is let go, on the screen it ends on
  other->setUserSized(false);
  fresh.setGeometry(100, 100, 400, 300);
  pump();
  QScreen* here = fresh.screen();
  const QSize before = fresh.size();
  QTest::mousePress(fresh.windowHandle(), Qt::LeftButton, {}, QPoint(10, 10));
  CHECK(QGuiApplication::mouseButtons() == Qt::LeftButton);
  emit fresh.windowHandle()->screenChanged(here);
  emit fresh.windowHandle()->screenChanged(here == g_a ? g_b : g_a);
  CHECK(fresh.size() == before);
  QTest::qWait(300);   // still held: asked again
  CHECK(fresh.size() == before);
  QTest::mouseRelease(fresh.windowHandle(), Qt::LeftButton, {}, QPoint(10, 10));
  QTest::qWait(350);
  CHECK(fresh.size() ==
        ScreenFitter::wantedSize(here->availableGeometry(), {300, 200}));
}

void remembering(const QString& dir)
{
  const QRect a = g_a->availableGeometry(), b = g_b->availableGeometry();
  Settings settings;
  settings.file = dir + "/ModOrganizer.ini";
  auto saved    = [&](const QString& key) {
    return QSettings(settings.file, QSettings::IniFormat)
        .value("Geometry/" + key + "_window")
        .toByteArray();
  };
  auto store = [&](const QString& key, const QByteArray& value) {
    QSettings(settings.file, QSettings::IniFormat)
        .setValue("Geometry/" + key + "_window", value);
  };
  // a window saved the way a closed one is
  auto leave = [&](const QString& key, const QRect& g, bool maximized = false) {
    QWidget w;
    w.setGeometry(g);
    w.show();
    pump();
    if (maximized) {
      w.showMaximized();
      pump();
    }
    store(key, w.saveGeometry());
  };

  // no instance: placed, and nothing remembered
  Settings::current = nullptr;
  {
    QWidget w;
    auto* fitter = new ScreenFitter(&w, QSize(600, 400));
    CHECK(!fitter->restore("none", g_a, a.center()));
    CHECK(w.size() == ScreenFitter::wantedSize(a, {600, 400}));
    w.show();
    w.close();
  }
  Settings::current = &settings;
  CHECK(saved("none").isEmpty());

  // the first time, and from then on
  QRect left;
  {
    QWidget w;
    auto* fitter = new ScreenFitter(&w, QSize(600, 400));
    CHECK(!fitter->restore("main", g_a, a.center()));
    w.show();
    pump();
    w.setGeometry(40, 60, 900, 500);
    pump();
    left = w.geometry();
    w.close();
  }
  CHECK(!saved("main").isEmpty());
  {
    QWidget w;
    auto* fitter = new ScreenFitter(&w, QSize(600, 400));
    CHECK(fitter->restore("main", g_b, b.center()));
    CHECK(w.geometry() == left);
    CHECK(w.minimumSize() == QSize(600, 400));
    w.show();
    pump();
    emit w.windowHandle()->screenChanged(g_a);
    CHECK(w.size() == left.size());   // the user's size
    // a minimized window says nothing
    w.showMinimized();
    pump();
    store("main", "kept");
    QCloseEvent closing;
    QApplication::sendEvent(&w, &closing);
    CHECK(saved("main") == "kept");
    w.showNormal();
    pump();
    // quitting sends a close that hides nothing
    QApplication::sendEvent(&w, &closing);
    CHECK(saved("main") != "kept");
  }
  // an unreadable value is the first time again
  store("bad", "junk");
  {
    QWidget w;
    auto* fitter = new ScreenFitter(&w, QSize(600, 400));
    CHECK(!fitter->restore("bad", g_b, b.center()));
    CHECK(w.size() == ScreenFitter::wantedSize(b, {600, 400}));
  }
  // maximized stays maximized
  leave("big", QRect(100, 100, 700, 500), true);
  {
    QWidget w;
    auto* fitter = new ScreenFitter(&w, QSize(600, 400));
    CHECK(fitter->restore("big", g_a, a.center()));
    CHECK(w.isMaximized());
  }
  // left larger than the screen it is now on
  leave("wide", QRect(1950, 20, 1500, 800));
  {
    QWidget w;
    auto* fitter = new ScreenFitter(&w, QSize(600, 400));
    CHECK(fitter->restore("wide", g_b, b.center()));
    QScreen* on = QGuiApplication::screenAt(w.geometry().center());
    CHECK(on != nullptr);
    CHECK(on != nullptr && w.width() <= on->availableGeometry().width() &&
          w.height() <= on->availableGeometry().height());
  }
  // a window that can't be smaller than far more than the screen, so its middle is off
  // every screen: onto the screen given, or the primary one
  for (QScreen* screen : {g_b, static_cast<QScreen*>(nullptr)}) {
    leave("off", QRect(2000, 100, 800, 400));
    QWidget w;
    w.setMinimumSize(3000, 500);
    auto* fitter = new ScreenFitter(&w, QSize(600, 400));
    CHECK(fitter->restore("off", screen, b.center()));
    const QRect on = (screen != nullptr ? screen : g_a)->availableGeometry();
    CHECK(w.width() <= on.width() && w.height() <= on.height());
    CHECK(on.contains(w.geometry().topLeft()));
  }
  // its title bar below the screen
  leave("low", QRect(2000, 700, 800, 400));
  {
    QWidget w;
    auto* fitter = new ScreenFitter(&w, QSize(600, 400));
    CHECK(fitter->restore("low", g_b, b.center()));
    CHECK(w.geometry().top() < b.bottom() - 40);
  }
  Settings::current = nullptr;
}
}  // namespace

int main(int argc, char** argv)
{
  kit::redirect(argc, argv);
  const QString dir = kit::scratch("windowfit");
  // two screens, described for the offscreen platform (the path has no drive letter: ':'
  // separates the platform's arguments)
  kit::write(dir + "/screens.json",
             R"({"windowFrameMargins": false, "screens": [
  {"name": "A", "x": 0, "y": 0, "width": 1920, "height": 1080, "logicalDpi": 96,
   "logicalBaseDpi": 96, "dpr": 1},
  {"name": "B", "x": 1920, "y": 0, "width": 1280, "height": 720, "logicalDpi": 96,
   "logicalBaseDpi": 96, "dpr": 1}]})");
  QDir::setCurrent(dir);
  qputenv("QT_QPA_PLATFORM", "offscreen:configfile=screens.json");
  QStandardPaths::setTestModeEnabled(true);
  QApplication app(argc, argv);
  QApplication::setQuitOnLastWindowClosed(false);
  kit::captureLog("windowfit_test");

  const auto screens = QGuiApplication::screens();
  CHECK(QGuiApplication::platformName() == "offscreen");
  CHECK(screens.size() == 2);
  if (QGuiApplication::platformName() != "offscreen" || screens.size() != 2) {
    return kit::finish("windowfit_test");
  }
  g_a = screens[0];
  g_b = screens[1];

  startup();
  leftAlone();
  anchors();
  placing();
  reowning();
  sizes();
  fitting();
  remembering(dir);

  QDir::setCurrent(QDir::tempPath());
  return kit::finish("windowfit_test");
}
