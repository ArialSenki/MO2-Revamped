// MO2 Revamped: tests for the notices (messagedialog.cpp) (not shipped): their size and place
// over a window, a dialog or the screen, stacking, the same notice again, how long they stay,
// the mouse, the quiet modes of collections, install queues and Wabbajack lists, sound only,
// waiting for the question in front, and which window they are shown over. messagedialog.cpp is
// part of this source; the sound is a stand-in, and the screen reader's alert is only counted
// (Windows plays a sound for it). Offscreen platform.
// Build and run: coverage.ps1 -Only organizer -OnlyTests messagedialog_test
#include "messagedialog.h"

#include "fluentmotion.h"
#include "testkit.h"
#include "testlog.h"

#include <QAccessible>
#include <QApplication>
#include <QElapsedTimer>
#include <QEnterEvent>
#include <QMainWindow>
#include <QMouseEvent>
#include <QPointer>
#include <QProgressDialog>
#include <QPushButton>
#include <QScreen>
#include <QTest>
#include <QTimer>

#include <algorithm>

// ---- the stand-in for the system's sound

namespace
{
int g_sounds = 0;
int g_alerts = 0;
}  // namespace

BOOL testMessageBeep(UINT)
{
  ++g_sounds;
  return TRUE;
}

#define MessageBeep testMessageBeep
#include "messagedialog.cpp"
#undef MessageBeep

namespace
{
constexpr int Margin = 12;  // the shadow around the card, and the gap to the edge

// where the keys go and what a screen reader would be told
void onAccessible(QAccessibleEvent* event)
{
  if (event->type() == QAccessible::Alert) {
    ++g_alerts;
  }
}

void settle()
{
  QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  QCoreApplication::processEvents();
}

QList<MessageDialog*> notices()
{
  settle();
  QList<MessageDialog*> out;
  for (QWidget* w : QApplication::topLevelWidgets()) {
    if (auto* n = qobject_cast<MessageDialog*>(w); n != nullptr && n->isVisible()) {
      out << n;
    }
  }
  return out;
}

MessageDialog* notice(const QString& text)
{
  for (auto* n : notices()) {
    if (n->accessibleName() == text) {
      return n;
    }
  }
  return nullptr;
}

QTimer* timerOf(MessageDialog* n)
{
  return n->findChild<QTimer*>(QString(), Qt::FindDirectChildrenOnly);
}

void clear()
{
  settle();
  for (QWidget* w : QApplication::topLevelWidgets()) {
    if (auto* n = qobject_cast<MessageDialog*>(w)) {
      delete n;
    }
  }
  settle();
  for (const char* name :
       {"mo2r.collectionQuiet", "mo2r.collectionInstall", "mo2r.installQueueQuiet",
        "mo2r.wabbajackQuiet", "mo2r.collectionQuietHidden",
        "mo2r.installQueueQuietHidden"}) {
    qApp->setProperty(name, QVariant());
  }
  GlobalSettings::s_soundOnly = false;
}

void show(QWidget& w, const QRect& geometry)
{
  w.setGeometry(geometry);
  w.show();
  QCoreApplication::processEvents();
}

void activate(QWidget& w)
{
  w.activateWindow();
  w.raise();
  QCoreApplication::processEvents();
}

// where a notice goes: centered at the bottom of an area, `above` pixels of other notices
QPoint bottomOf(const QRect& area, const MessageDialog* n, int above = 0)
{
  return {area.center().x() - n->width() / 2,
          area.bottom() - Margin - above - n->height() + Margin};
}

QPoint topOf(const QRect& area, const MessageDialog* n, int below = 0)
{
  return {area.center().x() - n->width() / 2, area.top() + Margin + below - Margin};
}

// the room one notice takes in a stack
int step(const MessageDialog* n)
{
  return n->height() - 2 * Margin + 2;
}

QRect globalRect(const QWidget& w)
{
  return QRect(w.mapToGlobal(QPoint(0, 0)), w.size());
}

void testSize()
{
  clear();
  MessageDialog plain("  short  ", nullptr);
  CHECK(plain.accessibleName() == "short");
  CHECK(plain.sizeHint().width() == 240 + 2 * Margin);
  CHECK(plain.focusPolicy() == Qt::NoFocus);
  CHECK(plain.windowFlags() & Qt::WindowStaysOnTopHint);
  CHECK(plain.windowFlags() & Qt::WindowDoesNotAcceptFocus);
  CHECK(plain.testAttribute(Qt::WA_ShowWithoutActivating));
  const int oneLine = plain.sizeHint().height();

  // long texts wrap at 360 pixels, and a path without spaces breaks too
  MessageDialog wide(QString("word ").repeated(60), nullptr);
  CHECK(wide.sizeHint().width() == 16 + 16 + 12 + 360 + 16 + 2 * Margin);
  CHECK(wide.sizeHint().height() > oneLine);
  MessageDialog path("C:/" + QString("folder").repeated(40), nullptr);
  CHECK(path.sizeHint().width() == wide.sizeHint().width());
  CHECK(path.sizeHint().height() > oneLine);
  MessageDialog lines("one\ntwo\nthree", nullptr);
  CHECK(lines.sizeHint().height() > oneLine);

  QWidget window;
  MessageDialog over("x", &window);
  CHECK(over.parentWidget() == &window);
  CHECK(!(over.windowFlags() & Qt::WindowStaysOnTopHint));
}

void testPlace()
{
  clear();
  QMainWindow main;
  show(main, {50, 50, 600, 500});
  activate(main);

  MessageDialog::showMessage("first", &main);
  MessageDialog* first = notice("first");
  CHECK(first != nullptr && first->parentWidget() == &main);
  CHECK(first->pos() == bottomOf(globalRect(main), first));

  // newer ones stack above
  MessageDialog::showMessage("second", &main);
  MessageDialog::showMessage("third", &main);
  MessageDialog* second = notice("second");
  MessageDialog* third  = notice("third");
  CHECK(second->pos() == bottomOf(globalRect(main), second, step(first)));
  CHECK(third->pos() == bottomOf(globalRect(main), third, step(first) + step(second)));

  // one that goes leaves its place to the others
  QTest::mouseClick(first, Qt::LeftButton, {}, first->rect().center());
  CHECK(notice("first") == nullptr);
  CHECK(second->pos() == bottomOf(globalRect(main), second));
  CHECK(third->pos() == bottomOf(globalRect(main), third, step(second)));

  // they follow their window
  main.move(120, 90);
  QCoreApplication::processEvents();
  CHECK(second->pos() == bottomOf(globalRect(main), second));
  main.resize(500, 400);
  QCoreApplication::processEvents();
  CHECK(third->pos() == bottomOf(globalRect(main), third, step(second)));

  // over a widget of the window, at its bottom
  clear();
  QWidget panel(&main);
  show(panel, {100, 20, 300, 200});
  activate(main);
  MessageDialog::showMessage("panel", &panel);
  // (the active window is the main window: the notice goes over it)
  CHECK(notice("panel")->pos() == bottomOf(globalRect(main), notice("panel")));
  clear();
  auto* made = new MessageDialog("direct", &panel);
  MessageDialog& direct = *made;
  direct.show();
  main.move(121, 90);
  QCoreApplication::processEvents();
  CHECK(direct.pos() == bottomOf(globalRect(panel), &direct));
  // a widget scrolled out of its window: over the window
  panel.move(2000, 2000);
  main.move(122, 90);
  QCoreApplication::processEvents();
  CHECK(direct.pos() == bottomOf(globalRect(main), &direct));
  // a window outside every screen: the notice stays on one
  main.move(5000, 5000);
  QCoreApplication::processEvents();
  const QRect screen = main.screen()->availableGeometry();
  CHECK(screen.adjusted(-Margin, -Margin, Margin, Margin).contains(direct.geometry()));
  direct.hide();

  // over a dialog, at its top: its buttons are at the bottom
  clear();
  QDialog dialog(&main);
  show(dialog, {80, 60, 400, 300});
  activate(dialog);
  MessageDialog::showMessage("top", &dialog);
  MessageDialog::showMessage("below", &dialog);
  MessageDialog* top = notice("top");
  CHECK(top->parentWidget() == &dialog);
  CHECK(top->pos() == topOf(globalRect(dialog), top));
  CHECK(notice("below")->pos() ==
        topOf(globalRect(dialog), notice("below"), step(top)));
}

void testScreen()
{
  clear();
  const QRect screen = QGuiApplication::primaryScreen()->availableGeometry();
  // a window that isn't the main one is no place for it
  QWidget bystander;
  MessageDialog::showMessage("on the screen", nullptr);
  MessageDialog* n = notice("on the screen");
  CHECK(n != nullptr && n->parentWidget() == nullptr);
  CHECK(n->pos() == bottomOf(screen, n));
  CHECK(n->windowFlags() & Qt::WindowStaysOnTopHint);

  // a hidden window is no place to be shown over
  clear();
  QWidget hidden;
  MessageDialog::showMessage("hidden", &hidden);
  CHECK(notice("hidden")->pos() == bottomOf(screen, notice("hidden")));

  // the mouse off every screen (a monitor just unplugged): the primary one (the
  // offscreen platform's mouse is the test's own to put)
  clear();
  const QPoint mouse = QCursor::pos();
  QCursor::setPos(-5000, -5000);
  CHECK(QGuiApplication::screenAt(QCursor::pos()) == nullptr);
  MessageDialog::showMessage("nowhere", nullptr);
  CHECK(notice("nowhere")->pos() == bottomOf(screen, notice("nowhere")));
  QCursor::setPos(mouse);
}

void testSame()
{
  clear();
  QMainWindow main;
  show(main, {50, 50, 600, 500});
  MessageDialog::showMessage("Installation successful", &main);
  MessageDialog* n = notice("Installation successful");
  CHECK(timerOf(n)->remainingTime() <= 3150 && timerOf(n)->remainingTime() > 2500);
  MessageDialog::showMessage("another", &main);
  MessageDialog::showMessage("  Installation successful ", &main);
  MessageDialog::showMessage("Installation successful", &main);
  CHECK(notices().size() == 2);
  CHECK(n->accessibleName() == QString::fromUtf8("Installation successful (×3)"));
  CHECK(n->height() == n->sizeHint().height());
  CHECK(timerOf(n)->isActive() && timerOf(n)->interval() == 3400);

  // longer texts stay longer, up to ten seconds
  clear();
  MessageDialog::showMessage(QString("a").repeated(60), &main);
  CHECK(timerOf(notices().first())->interval() == 5000);
  clear();
  MessageDialog::showMessage(QString("a ").repeated(300), &main);
  CHECK(timerOf(notices().first())->interval() == 10000);
}

void testAtMostFour()
{
  clear();
  QMainWindow main;
  show(main, {0, 0, 700, 700});
  for (const char* text : {"1", "2", "3", "4", "5", "6"}) {
    MessageDialog::showMessage(text, &main);
  }
  CHECK(notices().size() == 4);
  CHECK(notice("1") == nullptr && notice("2") == nullptr);
  CHECK(notice("3")->pos() == bottomOf(globalRect(main), notice("3")));

  // another window has its own
  QDialog dialog(&main);
  show(dialog, {80, 60, 400, 300});
  activate(dialog);
  MessageDialog::showMessage("7", &dialog);
  CHECK(notices().size() == 5);
}

void testTimeAndMouse()
{
  clear();
  QMainWindow main;
  show(main, {50, 50, 600, 500});
  MessageDialog::showMessage("goes", &main);
  QPointer<MessageDialog> n = notice("goes");
  timerOf(n)->start(1);
  QTest::qWait(30);
  settle();
  CHECK(n.isNull());

  MessageDialog::showMessage("read", &main);
  n = notice("read");
  const QPointF at = n->rect().center();
  QEnterEvent enter(at, at, at);
  QApplication::sendEvent(n, &enter);
  CHECK(!timerOf(n)->isActive());
  // a notice being read stays, although it is asked for again
  MessageDialog::showMessage("read", &main);
  CHECK(n->accessibleName() == QString::fromUtf8("read (×2)"));
  CHECK(!timerOf(n)->isActive());
  QEvent leave(QEvent::Leave);
  QApplication::sendEvent(n, &leave);
  CHECK(timerOf(n)->isActive() && timerOf(n)->interval() == 1500);
  // and once the mouse has left, asking again gives it its time again
  MessageDialog::showMessage("read", &main);
  CHECK(timerOf(n)->interval() > 1500);

  // only a left click dismisses
  QTest::mouseClick(n, Qt::RightButton, {}, n->rect().center());
  settle();
  CHECK(!n.isNull() && n->isVisible());
  QTest::mouseClick(n, Qt::LeftButton, {}, n->rect().center());
  settle();
  CHECK(n.isNull());
}

void testAnimated()
{
  clear();
  FluentMotion::setEnabled(true);
  QMainWindow main;
  show(main, {50, 50, 600, 500});
  MessageDialog::showMessage("fades", &main);
  QPointer<MessageDialog> n = notice("fades");
  CHECK(n->windowOpacity() < 1.0);
  QTest::qWait(600);
  CHECK(n->windowOpacity() > 0.99);

  MessageDialog::showMessage("stays", &main);
  MessageDialog* other = notice("stays");
  QTest::qWait(600);
  QTest::mouseClick(n, Qt::LeftButton, {}, n->rect().center());
  // on its way out: it has left its place, and nothing brings it back
  CHECK(!n.isNull() && !timerOf(n)->isActive());
  QEvent leave(QEvent::Leave);
  QApplication::sendEvent(n, &leave);
  CHECK(!timerOf(n)->isActive());
  QTest::mouseClick(n, Qt::LeftButton, {}, n->rect().center());
  main.move(60, 60);
  QCoreApplication::processEvents();
  CHECK(other->pos().y() == bottomOf(globalRect(main), other).y());
  // asked for again while it fades: a new one
  MessageDialog::showMessage("fades", &main);
  CHECK(notices().size() == 3);
  QTest::qWait(600);
  settle();
  CHECK(n.isNull());
  FluentMotion::setEnabled(false);
}

void testColors()
{
  clear();
  MessageDialog n("colors", nullptr);
  n.resize(n.sizeHint());
  const QPoint inCard(n.width() - Margin - 6, Margin + 6);
  QPalette light;
  light.setColor(QPalette::Window, QColor(240, 240, 240));
  light.setColor(QPalette::WindowText, Qt::black);
  n.setPalette(light);
  CHECK(n.grab().toImage().pixelColor(inCard).lightness() > 200);
  QPalette dark;
  dark.setColor(QPalette::Window, QColor(30, 30, 30));
  dark.setColor(QPalette::WindowText, Qt::white);
  n.setPalette(dark);
  CHECK(n.grab().toImage().pixelColor(inCard).lightness() < 60);
  // the theme's
  n.setProperty("cardColor", QColor(10, 200, 20));
  n.setProperty("lineColor", QColor(Qt::red));
  n.setProperty("textColor", QColor(Qt::blue));
  CHECK(n.grab().toImage().pixelColor(inCard) == QColor(10, 200, 20));
}

// outside the card, in its shadow, clicks go to what is under the notice
void testHitTest()
{
  clear();
  struct Probe : MessageDialog
  {
    using MessageDialog::MessageDialog;
    using MessageDialog::nativeEvent;
  } n("hit", nullptr);
  n.resize(n.sizeHint());
  const auto hit = [&](int x, int y, UINT message, const char* type, qintptr* result) {
    MSG msg     = {};
    msg.message = message;  // no window: the position stays as given
    msg.lParam  = MAKELPARAM(x, y);
    return n.nativeEvent(type, &msg, result);
  };
  qintptr result = 0;
  CHECK(hit(2, 2, WM_NCHITTEST, "windows_generic_MSG", &result));
  CHECK(result == HTTRANSPARENT);
  CHECK(!hit(n.width() / 2, n.height() / 2, WM_NCHITTEST, "windows_generic_MSG", &result));
  CHECK(!hit(2, 2, WM_NULL, "windows_generic_MSG", &result));
  CHECK(!hit(2, 2, WM_NCHITTEST, "something else", &result));
}

void testCollection()
{
  clear();
  QMainWindow main;
  show(main, {0, 0, 700, 700});
  qApp->setProperty("mo2r.collectionQuiet", true);
  kit::logLines().clear();
  MessageDialog::showMessage("quiet", &main);
  MessageDialog::showMessage("quiet too", &main, true);
  CHECK(notices().isEmpty());
  CHECK(qApp->property("mo2r.collectionQuietHidden").toInt() == 2);
  CHECK(kit::logHas("not shown while a collection installs: quiet too"));
  MessageDialog::showStatus("the collection is done");
  CHECK(notice("the collection is done") != nullptr);

  // what the dialog in front says the user must see
  QDialog settings(&main);
  settings.setModal(true);
  show(settings, {80, 60, 400, 300});
  MessageDialog::showMessage("restart", &settings, true);
  CHECK(notice("restart") != nullptr && notice("restart")->parentWidget() == &settings);
  MessageDialog::showMessage("only the dialog's", &settings);
  CHECK(notice("only the dialog's") == nullptr);
  // but nothing a collection's install shows
  qApp->setProperty("mo2r.collectionInstall", true);
  MessageDialog::showMessage("installed", &settings, true);
  CHECK(notice("installed") == nullptr);
  MessageDialog::showStatus("paused");
  qApp->setProperty("mo2r.collectionInstall", QVariant());
  settings.close();
  MessageDialog::showWaitingNotices();

  // the collection's own window is no dialog of the user's
  clear();
  CollectionDialog collection(&main);
  collection.setModal(true);
  show(collection, {80, 60, 400, 300});
  qApp->setProperty("mo2r.collectionQuiet", true);
  MessageDialog::showMessage("each mod", &collection, true);
  CHECK(notices().isEmpty());
}

void testQueues()
{
  clear();
  QMainWindow main;
  show(main, {0, 0, 700, 700});
  qApp->setProperty("mo2r.installQueueQuiet", true);
  MessageDialog::showMessage("installed", &main);
  CHECK(notices().isEmpty());
  CHECK(qApp->property("mo2r.installQueueQuietHidden").toInt() == 1);
  MessageDialog::showMessage("failed", &main, true);
  MessageDialog::showStatus("queue done");
  CHECK(notice("failed") != nullptr && notice("queue done") != nullptr);

  clear();
  qApp->setProperty("mo2r.wabbajackQuiet", true);
  kit::logLines().clear();
  MessageDialog::showMessage("a", &main);
  MessageDialog::showMessage("b", &main, true);
  MessageDialog::showStatus("c");
  CHECK(notices().isEmpty());
  CHECK(kit::logHas("while a Wabbajack list runs: c"));
}

void testSoundOnly()
{
  clear();
  QMainWindow main;
  show(main, {0, 0, 700, 700});
  GlobalSettings::s_soundOnly = true;
  g_sounds                    = 0;
  MessageDialog::showMessage("one", &main);
  MessageDialog::showMessage("two", &main);
  MessageDialog::showStatus("three");
  // one sound for a burst
  CHECK(notices().isEmpty() && g_sounds == 1);
  QTest::qWait(1600);
  MessageDialog::showMessage("later", &main);
  CHECK(g_sounds == 2);
  // what the user must see, and what the dialog in front says, is shown
  MessageDialog::showMessage("error", &main, true);
  CHECK(notice("error") != nullptr);
  QDialog dialog(&main);
  dialog.setModal(true);
  show(dialog, {80, 60, 400, 300});
  MessageDialog::showMessage("applies on restart", &dialog);
  CHECK(notice("applies on restart") != nullptr && g_sounds == 2);
}

void testWaiting()
{
  clear();
  QMainWindow main;
  show(main, {0, 0, 700, 700});
  QDialog question(&main);
  question.setModal(true);
  show(question, {80, 60, 400, 300});
  QDialog other(&main);
  auto* gone = new QDialog(&main);

  MessageDialog::showMessage("waits", &main);
  MessageDialog::showStatus("waits too");
  MessageDialog::showMessage("nobody's", nullptr);
  MessageDialog::showMessage("of a dialog that goes", gone);
  delete gone;
  CHECK(notices().isEmpty());
  // asked while the question is still open
  MessageDialog::showWaitingNotices();
  QTest::qWait(500);
  CHECK(notices().isEmpty());

  question.close();
  QTest::qWait(900);
  CHECK(notices().size() == 4);
  CHECK(notice("waits")->parentWidget() == &main);
  CHECK(notice("of a dialog that goes")->parentWidget() == &main);

  // an installation's progress window doesn't hold them back: they go over it
  clear();
  QProgressDialog progress(&main);
  progress.setModal(true);
  progress.setAutoClose(false);
  progress.setAutoReset(false);
  progress.setValue(1);
  show(progress, {90, 70, 300, 150});
  MessageDialog::showMessage("during", &main);
  CHECK(notice("during") != nullptr && notice("during")->parentWidget() == &progress);
  MessageDialog::showMessage("nobody asked", nullptr);
  CHECK(notice("nobody asked")->parentWidget() == &progress);
}

void testWhichWindow()
{
  clear();
  QMainWindow main;
  show(main, {0, 0, 700, 700});
  QDialog information;
  show(information, {80, 60, 400, 300});
  activate(information);
  MessageDialog::showMessage("in front", &main);
  CHECK(notice("in front")->parentWidget() == &information);
  activate(information);
  MessageDialog::showMessage("nobody's", nullptr);
  CHECK(notice("nobody's")->parentWidget() == &information);

  // not over a popup
  clear();
  QWidget popup(nullptr, Qt::Popup);
  show(popup, {10, 10, 100, 100});
  activate(popup);
  MessageDialog::showMessage("not the popup", &main);
  CHECK(notice("not the popup")->parentWidget() == &main);
  popup.close();

  // a reference of its own is kept
  clear();
  activate(information);
  QDialog mine;
  show(mine, {120, 100, 300, 200});
  activate(information);
  MessageDialog::showMessage("mine", &mine);
  CHECK(notice("mine")->parentWidget() == &mine);

  // nobody asked and no window is active: the main window
  clear();
  information.close();
  mine.close();
  main.hide();
  main.show();
  information.setAttribute(Qt::WA_DontShowOnScreen);
  show(information, {80, 60, 400, 300});
  activate(information);
  MessageDialog::showMessage("main", nullptr);
  CHECK(notice("main") != nullptr && notice("main")->parentWidget() == &main);
}
}  // namespace

int main(int argc, char** argv)
{
  kit::redirect(argc, argv);
  QApplication app(argc, argv);
  QApplication::setQuitOnLastWindowClosed(false);
  kit::captureLog("messagedialog_test");
  QAccessible::installUpdateHandler(onAccessible);
  FluentMotion::setEnabled(false);

  testSize();
  testPlace();
  testScreen();
  testSame();
  testAtMostFour();
  testTimeAndMouse();
  testAnimated();
  testColors();
  testHitTest();
  testCollection();
  testQueues();
  testSoundOnly();
  testWaiting();
  // screen readers are told of each notice
  CHECK(g_alerts > 20);
  testWhichWindow();
  clear();

  return kit::finish("messagedialog_test");
}